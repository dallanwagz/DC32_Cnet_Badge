#include "audio_bands.h"
#include <string.h>

namespace bands {

namespace {

// round(32767 * sin(2 pi i / 256)), the first quarter wave (F6)
const int16_t kQuarterSine[65] = {
      0,   804,  1608,  2410,  3212,  4011,  4808,  5602,  6393,  7179,  7962,  8739,  9512,
  10278, 11039, 11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868,
  19519, 20159, 20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319,
  26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571, 30852, 31113,
  31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767
};

const uint32_t kEdgeHz[NUM_BANDS + 1] = { 60, 116, 226, 438, 849, 1645, 3191, 6188, 12000 };  // F4
const int32_t kTilt[NUM_BANDS] = { 0, 64, 256, 512, 832, 1024, 1280, 1600 };                   // F8
const int32_t REF_MIN = 8960;
const int32_t RANGE = 2560;
const uint32_t REF_FALL_PER_S = 256;

// Y2: a * c + b * s in Q15, rounded once
inline int32_t mulSum(int32_t a, int32_t c, int32_t b, int32_t s) {
  return (int32_t)(((int64_t)a * c + (int64_t)b * s + 16384) >> 15);
}

// F7: log2 in 1/256 steps, linear between powers of two
inline int32_t lg(uint64_t e) {
  if (e == 0) return 0;
  int n = 63 - __builtin_clzll(e);
  uint32_t frac = (uint32_t)(n >= 8 ? e >> (n - 8) : e << (8 - n)) & 255u;
  return n * 256 + (int32_t)frac;
}

inline int bitReverse7(int v) {
  int r = 0;
  for (int i = 0; i < 7; ++i) { r = (r << 1) | (v & 1); v >>= 1; }
  return r;
}

}  // namespace

Analyzer::Analyzer() : synced_(false), generation_(0) {
  for (int i = 0; i <= 64; ++i) {
    int16_t s = kQuarterSine[i];
    sin_[i] = s;
    sin_[128 - i] = s;
    sin_[128 + i] = (int16_t)-s;
    sin_[(256 - i) & 255] = (int16_t)-s;
  }
  for (int i = 0; i < M; ++i) rev_[i] = (uint8_t)bitReverse7(i);
  reset(44100);
}

void Analyzer::reset(uint32_t sampleRate) {
  rate_ = sampleRate == 0 ? 44100u : sampleRate;
  int log2d = rate_ >= 40000u ? 3 : rate_ >= 24000u ? 2 : 1;
  decim_ = 1 << log2d;
  cicShift_ = 3 * log2d;
  highShift_ = log2d - 1;
  for (int i = 0; i < NUM_BANDS; ++i) {
    uint64_t scale = (uint64_t)N * (i < LOW_BANDS ? (uint32_t)decim_ : 1u);
    uint64_t lo = (kEdgeHz[i] * scale + rate_ / 2) / rate_;
    uint64_t hi = (kEdgeHz[i + 1] * scale + rate_ / 2) / rate_;
    binLo_[i] = (uint16_t)(lo > (uint64_t)M ? M : lo);
    binHi_[i] = (uint16_t)(hi > (uint64_t)M ? M : hi);
  }
  memset(integ_, 0, sizeof(integ_));
  memset(comb_, 0, sizeof(comb_));
  memset(high_, 0, sizeof(high_));
  memset(low_, 0, sizeof(low_));
  memset(highPower_, 0, sizeof(highPower_));
  decimCount_ = 0;
  highPos_ = 0;
  lowPos_ = 0;
  lowNew_ = 0;
  ref_ = REF_MIN;
  refAcc_ = 0;
}

bool Analyzer::sync(uint32_t generation, uint32_t sampleRate) {
  if (sampleRate == 0) sampleRate = 44100u;
  if (synced_ && generation == generation_ && sampleRate == rate_) return false;
  synced_ = true;
  generation_ = generation;
  reset(sampleRate);
  return true;
}

uint32_t Analyzer::sampleRate() const { return rate_; }
int32_t Analyzer::reference() const { return ref_; }

uint16_t Analyzer::edgeBin(int i) const {
  if (i < 0) i = 0;
  return i >= NUM_BANDS ? binHi_[NUM_BANDS - 1] : binLo_[i];
}

// F6: the windowed 256 real points as a 128-point complex FFT (decimation in time), left in re_/im_
void Analyzer::transform(const int16_t *ring, int start) {
  for (int i = 0; i < M; ++i) {
    int j = rev_[i];
    int n0 = 2 * i, n1 = 2 * i + 1;
    int32_t w0 = (32767 - (int32_t)sin_[(n0 + 64) & 255]) >> 1;
    int32_t w1 = (32767 - (int32_t)sin_[(n1 + 64) & 255]) >> 1;
    re_[j] = ((int32_t)ring[(start + n0) & (N - 1)] * w0) >> 11;
    im_[j] = ((int32_t)ring[(start + n1) & (N - 1)] * w1) >> 11;
  }
  // The first stage has only the twiddle 1
  for (int a = 0; a < M; a += 2) {
    int32_t tr = re_[a + 1], ti = im_[a + 1];
    re_[a + 1] = re_[a] - tr;
    im_[a + 1] = im_[a] - ti;
    re_[a] += tr;
    im_[a] += ti;
  }
  for (int half = 2; half < M; half <<= 1) {
    int step = N / (2 * half);
    for (int k = 0; k < half; ++k) {
      int32_t c = sin_[(k * step + 64) & 255];
      int32_t s = sin_[k * step];      // W = c - i s
      for (int a = k; a < M; a += 2 * half) {
        int b = a + half;
        int32_t tr = mulSum(re_[b], c, im_[b], s);
        int32_t ti = mulSum(im_[b], c, re_[b], -s);
        re_[b] = re_[a] - tr;
        im_[b] = im_[a] - ti;
        re_[a] += tr;
        im_[a] += ti;
      }
    }
  }
}

// |X[k]|^2 of the real signal, 1 <= k < 128
uint64_t Analyzer::binPower(int k) const {
  int m = M - k;
  int32_t er = (re_[k] + re_[m]) >> 1, ei = (im_[k] - im_[m]) >> 1;
  int32_t odr = (im_[k] + im_[m]) >> 1, odi = (re_[m] - re_[k]) >> 1;
  int32_t c = sin_[(k + 64) & 255], s = sin_[k];
  int64_t xr = (int64_t)er + mulSum(odr, c, odi, s);
  int64_t xi = (int64_t)ei + mulSum(odi, c, odr, -s);
  return (uint64_t)(xr * xr) + (uint64_t)(xi * xi);
}

uint64_t Analyzer::bandPower(int band) const {
  uint64_t e = 0;
  for (int k = binLo_[band]; k < binHi_[band]; ++k) e += binPower(k);
  return e;
}

void Analyzer::highBlock() {
  transform(high_, 0);
  for (int i = LOW_BANDS; i < NUM_BANDS; ++i) highPower_[i] += bandPower(i);
}

// F8
void Analyzer::tick(uint8_t level[NUM_BANDS]) {
  transform(low_, lowPos_);            // lowPos_ is the oldest sample
  int32_t v[NUM_BANDS];
  for (int i = 0; i < NUM_BANDS; ++i) {
    uint64_t e = i < LOW_BANDS ? bandPower(i) : highPower_[i] >> highShift_;
    highPower_[i] = 0;
    v[i] = e == 0 ? 0 : lg(e) + kTilt[i];
  }
  refAcc_ += (uint32_t)(M * decim_) * REF_FALL_PER_S;
  ref_ -= (int32_t)(refAcc_ / rate_);
  refAcc_ %= rate_;
  if (ref_ < REF_MIN) ref_ = REF_MIN;
  for (int i = 0; i < NUM_BANDS; ++i) if (v[i] > ref_) ref_ = v[i];
  for (int i = 0; i < NUM_BANDS; ++i) {
    int32_t d = v[i] - (ref_ - RANGE);
    level[i] = d <= 0 ? 0 : (uint8_t)(d * 255 / RANGE);   // v <= R, so at most 255
  }
}

int Analyzer::process(const int16_t *stereo, uint32_t frames, uint8_t out[NUM_BANDS]) {
  int ticks = 0;
  for (uint32_t f = 0; f < frames; ++f) {
    int32_t mono = ((int32_t)stereo[2 * f] + stereo[2 * f + 1]) >> 1;
    high_[highPos_++] = (int16_t)mono;
    integ_[0] += (uint32_t)mono;
    integ_[1] += integ_[0];
    integ_[2] += integ_[1];
    if (highPos_ == N) {
      highPos_ = 0;
      highBlock();
    }
    if (++decimCount_ < decim_) continue;
    decimCount_ = 0;
    uint32_t y = integ_[2];
    for (int i = 0; i < 3; ++i) {
      uint32_t d = y - comb_[i];
      comb_[i] = y;
      y = d;
    }
    int32_t s = ((int32_t)y + (1 << (cicShift_ - 1))) >> cicShift_;
    low_[lowPos_] = (int16_t)s;
    lowPos_ = (lowPos_ + 1) & (N - 1);
    if (++lowNew_ < M) continue;
    lowNew_ = 0;
    uint8_t level[NUM_BANDS];
    tick(level);
    for (int i = 0; i < NUM_BANDS; ++i) {
      if (ticks == 0 || level[i] > out[i]) out[i] = level[i];
    }
    ++ticks;
  }
  return ticks;
}

Hold::Hold() : valid_(false), generation_(0), at_(0) { memset(last_, 0, sizeof(last_)); }

void Hold::update(bool fresh, uint32_t tag, uint32_t generation, const uint8_t in[NUM_BANDS], uint32_t nowMs,
                  uint8_t out[NUM_BANDS]) {
  if (generation != generation_) {
    generation_ = generation;
    valid_ = false;
  }
  if (fresh && tag == generation) {
    valid_ = true;
    at_ = nowMs;
    memcpy(last_, in, NUM_BANDS);
  } else if (valid_ && (uint32_t)(nowMs - at_) >= STALE_MS) {
    valid_ = false;
  }
  if (valid_) memcpy(out, last_, NUM_BANDS);
  else memset(out, 0, NUM_BANDS);
}

}  // namespace bands
