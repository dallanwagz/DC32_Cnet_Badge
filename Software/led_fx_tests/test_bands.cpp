// Host tests for the band analysis (SPEC.md F1..F12, Y1..Y18).
#include "audio_bands.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <thread>
#include <vector>

using namespace bands;

static int gPass = 0, gFail = 0;
static const char *gTest = "";
#define CHECK(c, msg) \
  do { if (c) ++gPass; else { ++gFail; printf("FAIL %s line %d: %s\n", gTest, __LINE__, msg); } } while (0)

typedef std::vector<int16_t> Pcm;   // interleaved stereo
static const double EDGE[9] = { 60, 116, 226, 438, 849, 1645, 3191, 6188, 12000 };
static const int TILT[8] = { 0, 64, 256, 512, 832, 1024, 1280, 1600 };

static int decimOf(int fs) { return fs >= 40000 ? 8 : fs >= 24000 ? 4 : 2; }
static int tickFrames(int fs) { return 128 * decimOf(fs); }

static void addSine(Pcm &p, double f, double fs, double amp) {
  for (size_t i = 0; i < p.size() / 2; ++i) {
    int16_t s = (int16_t)lrint(amp * sin(2 * M_PI * f * (double)i / fs));
    p[2 * i] = (int16_t)(p[2 * i] + s);
    p[2 * i + 1] = (int16_t)(p[2 * i + 1] + s);
  }
}

// The analyser behind its queue, as in the sketch, but fed any number of frames and drained at once. Returns the ticks
// completed; if any, out[i] is the highest level of band i over them.
class Stream : public Analyzer {
public:
  Stream() : gen_(0) {}
  void reset(uint32_t rate) { ++gen_; Analyzer::reset(rate); }
  int process(const int16_t *stereo, uint32_t frames, uint8_t out[NUM_BANDS]) {
    int ticks = 0;
    while (frames > 0) {
      uint32_t n = frames < 1000 ? frames : 1000;
      q_.push(stereo, n, gen_, sampleRate());
      stereo += 2 * n;
      frames -= n;
      while (const Block *b = q_.front()) {
        uint8_t v[NUM_BANDS];
        if (analyse(b->mono, v)) {
          for (int i = 0; i < NUM_BANDS; ++i) if (ticks == 0 || v[i] > out[i]) out[i] = v[i];
          ++ticks;
        }
        q_.pop();
      }
    }
    return ticks;
  }
private:
  BlockQueue q_;
  uint32_t gen_;
};

static int argmax(const uint8_t *v) {
  int b = 0;
  for (int i = 1; i < NUM_BANDS; ++i) if (v[i] > v[b]) b = i;
  return b;
}

// An independent model of F1..F8 in double precision with a plain DFT; one level set per tick.
struct Tick { int level[8]; };
static std::vector<Tick> model(const Pcm &p, int fs) {
  const int D = decimOf(fs), frames = (int)(p.size() / 2);
  std::vector<double> m(frames), low;
  for (int i = 0; i < frames; ++i) m[i] = floor((p[2 * i] + p[2 * i + 1]) / 2.0);
  // A third-order CIC is three moving sums of length D
  std::vector<double> x = m;
  for (int k = 0; k < 3; ++k) {
    std::vector<double> y(frames);
    double run = 0;
    for (int i = 0; i < frames; ++i) { run += x[i] - (i >= D ? x[i - D] : 0); y[i] = run; }
    x = y;
  }
  for (int i = D - 1; i < frames; i += D) low.push_back(floor(x[i] / (D * D * D) + 0.5));
  double w[256];
  for (int n = 0; n < 256; ++n) w[n] = (1 - cos(2 * M_PI * n / 256)) / 2;
  std::vector<double> co(256), si(256);
  for (int n = 0; n < 256; ++n) { co[n] = cos(2 * M_PI * n / 256); si[n] = sin(2 * M_PI * n / 256); }
  std::vector<Tick> out;
  double R = 8960, fallPerTick = 128.0 * D * 256 / fs;
  for (int t = 0; (t + 1) * 128 * D <= frames; ++t) {
    double v[8];
    for (int b = 0; b < 8; ++b) {
      const bool isLow = b < 5;
      int lo = (int)floor(EDGE[b] * 256 * (isLow ? D : 1) / fs + 0.5);
      int hi = (int)floor(EDGE[b + 1] * 256 * (isLow ? D : 1) / fs + 0.5);
      if (lo > 128) lo = 128;
      if (hi > 128) hi = 128;
      double e = 0;
      const int blocks = isLow ? 1 : D / 2;
      for (int q = 0; q < blocks; ++q) {
        for (int k = lo; k < hi; ++k) {
          double re = 0, im = 0;
          for (int n = 0; n < 256; ++n) {
            int at = isLow ? (t + 1) * 128 - 256 + n : t * 128 * D + q * 256 + n;
            double s = isLow ? (at < 0 ? 0 : low[at]) : m[at];
            re += s * w[n] * co[(n * k) & 255];
            im -= s * w[n] * si[(n * k) & 255];
          }
          e += (re * re + im * im) * 256;   // 4 extra fraction bits
        }
      }
      e /= blocks;
      if (e < 1) { v[b] = 0; continue; }
      double n = floor(log2(e));
      v[b] = 256 * n + 256 * (e / pow(2, n) - 1) + TILT[b];
    }
    R -= fallPerTick;
    if (R < 8960) R = 8960;
    for (int b = 0; b < 8; ++b) if (v[b] > R) R = v[b];
    Tick k;
    for (int b = 0; b < 8; ++b) {
      double l = (v[b] - (R - 2560)) * 255 / 2560;
      k.level[b] = l < 0 ? 0 : (int)l;
    }
    out.push_back(k);
  }
  return out;
}

static void testEdges() {
  gTest = "F4 bins";
  const int want[4][10] = { { 44100, 3, 5, 10, 20, 39, 10, 19, 36, 70 },
                            { 48000, 3, 5, 10, 19, 36, 9, 17, 33, 64 },
                            { 32000, 2, 4, 7, 14, 27, 13, 26, 50, 96 },
                            { 16000, 2, 4, 7, 14, 27, 26, 51, 99, 128 } };
  Stream a;
  CHECK(a.sampleRate() == 44100, "starts at 44100");
  for (int r = 0; r < 4; ++r) {
    a.reset((uint32_t)want[r][0]);
    for (int i = 0; i <= 8; ++i) CHECK(a.edgeBin(i) == want[r][i + 1], "edge bin");
  }
  a.reset(0);
  CHECK(a.sampleRate() == 44100, "rate 0 means 44100");
}

static void testCentres() {
  gTest = "F12 centre tones";
  const int rates[2] = { 44100, 48000 };
  const double amps[3] = { 32767, 8000, 1000 };
  for (int r = 0; r < 2; ++r) for (int b = 0; b < 8; ++b) for (int k = 0; k < 3; ++k) {
    Pcm p(2 * 8 * 1024);
    addSine(p, sqrt(EDGE[b] * EDGE[b + 1]), rates[r], amps[k]);
    Stream a;
    a.reset((uint32_t)rates[r]);
    bool ok = true;
    for (int t = 0; t < 8; ++t) {
      uint8_t v[8];
      if (a.process(&p[2 * 1024 * t], 1024, v) != 1) ok = false;
      if (t < 1) continue;
      if (v[b] != 255) ok = false;
      for (int i = 0; i < 8; ++i) if (i != b && v[i] >= 255) ok = false;
    }
    CHECK(ok, "centre tone gives 255 in its band only");
  }
}

static void testSweep() {
  gTest = "sweep";
  const int rates[2] = { 44100, 48000 };
  for (int r = 0; r < 2; ++r) {
    const double fs = rates[r], secs = 6;
    const int n = (int)(fs * secs);
    Pcm p(2 * n);
    double ph = 0;
    for (int i = 0; i < n; ++i) {
      p[2 * i] = p[2 * i + 1] = (int16_t)lrint(12000 * sin(ph));
      ph += 2 * M_PI * 70 * pow(11000.0 / 70, i / (double)n) / fs;
    }
    Stream a;
    a.reset((uint32_t)rates[r]);
    int last = 0, seen = 0;
    bool ordered = true, near = true;
    for (int t = 0; (t + 1) * 1024 <= n; ++t) {
      uint8_t v[8];
      a.process(&p[2 * 1024 * t], 1024, v);
      if (t < 2) continue;
      int b = argmax(v);
      if (b < last) ordered = false;
      last = b;
      seen |= 1 << b;
      double f = 70 * pow(11000.0 / 70, t * 1024.0 / n);
      if (f < EDGE[b] * 0.8 || f > EDGE[b + 1] * 1.25) near = false;
    }
    CHECK(ordered, "a rising sweep moves up the bands, never back");
    CHECK(seen == 0xFF, "a sweep lights every band");
    CHECK(near, "the strongest band holds the sweep's frequency");
  }
}

static void testModel() {
  gTest = "F1-F8 against the double model";
  const int rates[4] = { 44100, 48000, 32000, 16000 };
  uint32_t rng = 12345;
  for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) {
    const int fs = rates[r], tf = tickFrames(fs), ticks = 6;
    Pcm p(2 * tf * ticks);
    if (c == 3) {   // noise, different in each channel, with a loud first half
      for (size_t i = 0; i < p.size(); ++i) {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        p[i] = (int16_t)((int32_t)(rng & 0xFFFF) - 32768);
        if (i > p.size() / 2) p[i] = (int16_t)(p[i] / 16);
      }
    } else {
      addSine(p, 73 + 40 * c, fs, 9000);
      addSine(p, 700 + 333 * c, fs, 5000);
      addSine(p, 3900 + 911 * c, fs, 1500);
    }
    std::vector<Tick> want = model(p, fs);
    Stream a;
    a.reset((uint32_t)fs);
    int worst = 0;
    for (int t = 0; t < ticks; ++t) {
      uint8_t v[8];
      if (a.process(&p[2 * tf * t], (uint32_t)tf, v) != 1) worst = 999;
      for (int b = 0; b < 8; ++b) {
        int d = abs((int)v[b] - want[t].level[b]);
        if (d > worst) worst = d;
      }
    }
    if (worst > 2) printf("  rate %d case %d: worst difference %d\n", fs, c, worst);
    CHECK(worst <= 2, "levels within 2 of the model");
  }
}

static void testChunks() {
  gTest = "F1 chunking";
  Pcm p(2 * 1024 * 12);
  addSine(p, 90, 44100, 9000);
  addSine(p, 5000, 44100, 3000);
  Stream a, b;
  uint8_t va[12][8], vb[12][8];
  for (int t = 0; t < 12; ++t) CHECK(a.process(&p[2 * 1024 * t], 1024, va[t]) == 1, "one tick per 1024 frames");
  const uint32_t sizes[5] = { 1, 127, 700, 33, 256 };
  uint32_t at = 0;
  int got = 0;
  for (int i = 0; at < 1024 * 12; ++i) {
    uint32_t n = sizes[i % 5];
    if (n > 1024 * 12 - at) n = 1024 * 12 - at;
    uint8_t v[8];
    memset(v, 0xA5, 8);
    int k = b.process(&p[2 * at], n, v);
    if (k == 1) memcpy(vb[got++], v, 8);
    else for (int j = 0; j < 8; ++j) if (v[j] != 0xA5) CHECK(false, "out written without a tick");
    at += n;
  }
  CHECK(got == 12 && memcmp(va, vb, sizeof(va)) == 0, "the same ticks however the stream is cut");

  Stream c;
  uint8_t all[8], want[8] = { 0 };
  CHECK(c.process(&p[0], 1024 * 12, all) == 12, "12 ticks in one call");
  for (int t = 0; t < 12; ++t) for (int j = 0; j < 8; ++j) if (va[t][j] > want[j]) want[j] = va[t][j];
  CHECK(memcmp(all, want, 8) == 0, "several ticks merge by maximum");
}

static void testReference() {
  gTest = "F8 reference";
  Pcm loud(2 * 1024 * 4), quiet(2 * 1024 * 4), none(2 * 1024 * 44);
  addSine(loud, 1182, 44100, 32767);
  addSine(quiet, 1182, 44100, 32767 / 4.0);   // -12 dB
  Stream a;
  uint8_t v[8];
  CHECK(a.reference() == 8960, "R starts at REF_MIN");
  a.process(&none[0], 1024 * 4, v);
  for (int i = 0; i < 8; ++i) CHECK(v[i] == 0, "silence is 0");
  CHECK(a.reference() == 8960, "R never falls below REF_MIN");
  a.process(&loud[0], 1024 * 4, v);
  const int32_t r0 = a.reference();
  CHECK(r0 > 13500 && r0 < 13800, "full-scale tone: 12950 + 832 less the filter droop");
  a.process(&none[0], 1024 * 43, v);          // 43 ticks = 0.9985 s
  CHECK(r0 - a.reference() >= 254 && r0 - a.reference() <= 256, "R falls 256 a second");
  a.reset(44100);
  a.process(&loud[0], 1024 * 4, v);
  uint8_t q[8];
  a.process(&quiet[0], 1024, q);              // half the window is still loud
  a.process(&quiet[2 * 1024], 1024, q);
  // -12.04 dB is 1024 units; R fell about 12 in two ticks: (2560 - 1012) * 255 / 2560 = 154
  CHECK(q[4] >= 150 && q[4] <= 158, "a tone 12 dB down shows at 60 %");
  Pcm hiss(2 * 1024 * 4);
  for (size_t i = 0; i < hiss.size(); ++i) hiss[i] = (int16_t)((i / 2) % 3 == 0);
  a.reset(44100);
  a.process(&hiss[0], 1024 * 4, v);
  for (int i = 0; i < 5; ++i) CHECK(v[i] == 0, "one-step noise stays dark in the low bands");
}

static void testExtremes() {
  gTest = "extremes";
  // Full-scale square waves and DC of both signs: the sanitizers watch for overflow
  const int rates[4] = { 44100, 48000, 32000, 16000 };
  for (int r = 0; r < 4; ++r) for (int half = 1; half <= 512; half *= 2) {
    Pcm p(2 * 4096);
    for (size_t i = 0; i < p.size(); ++i) p[i] = (i / 2 / (size_t)half) % 2 ? 32767 : -32768;
    Stream a;
    a.reset((uint32_t)rates[r]);
    uint8_t v[8];
    CHECK(a.process(&p[0], 4096, v) == 4096 / tickFrames(rates[r]), "square wave");
  }
  // Steady DC: nothing at -8000; at full scale only the arithmetic's own noise in the treble (Y9)
  const int16_t dcs[2] = { -8000, -32768 };
  for (int d = 0; d < 2; ++d) {
    Pcm dc(2 * 8192, dcs[d]);
    Stream a;
    uint8_t v[8];
    CHECK(a.process(&dc[0], 8192, v) == 8, "DC");
    for (int k = 0; k < 60; ++k) a.process(&dc[0], 8192, v);   // the switch-on click has faded
    for (int i = 0; i < 7; ++i) CHECK(v[i] == 0, "steady DC shows nothing");
    CHECK(v[7] <= (d == 0 ? 0 : 40), "treble noise floor under DC");
  }
}

static void testReset() {
  gTest = "reset";
  Pcm loud(2 * 4096), tone(2 * 4096);
  addSine(loud, 83, 48000, 32000);
  addSine(tone, 2291, 48000, 1200);
  Stream used, fresh;
  uint8_t a[8], b[8];
  used.process(&loud[0], 3777, a);
  used.reset(48000);
  fresh.reset(48000);
  used.process(&tone[0], 4096, a);
  fresh.process(&tone[0], 4096, b);
  CHECK(memcmp(a, b, 8) == 0 && used.reference() == fresh.reference(), "nothing survives a reset");
}

static void testHold() {
  gTest = "F10 hold";
  const uint8_t in[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, zero[8] = { 0 };
  uint8_t out[8];
  Hold h;
  const uint32_t t0 = 0xFFFFFFF0u;
  h.update(false, 0, 0, in, t0, out);
  CHECK(memcmp(out, zero, 8) == 0, "0 before the first result");
  h.update(true, 0, 0, in, t0, out);
  CHECK(memcmp(out, in, 8) == 0, "fresh result");
  h.update(false, 0, 0, zero, t0 + 99, out);
  CHECK(memcmp(out, in, 8) == 0, "held for 99 ms, across the wrap");
  h.update(false, 0, 0, zero, t0 + 100, out);
  CHECK(memcmp(out, zero, 8) == 0, "stale at 100 ms");
  h.update(false, 0, 0, zero, t0 + 5, out);
  CHECK(memcmp(out, zero, 8) == 0, "stale stays stale");
}

// Y11: a stream that stops and restarts at the same rate, unseen by loop(), must start afresh
static void testRestart() {
  gTest = "Y11 restart";
  Pcm loud(2 * 4096), quiet(2 * 4096);
  addSine(loud, 83, 44100, 32000);
  addSine(quiet, 2291, 44100, 200);      // about 44 dB quieter, another band
  Stream a, fresh, kept;
  uint8_t v[8], want[8], stale[8], out[8];
  CHECK(a.sync(7, 44100), "the first sync resets");
  CHECK(!a.sync(7, 44100), "same generation and rate: no reset");
  a.process(&loud[0], 4096, v);
  kept.sync(7, 44100);
  kept.process(&loud[0], 4096, stale);

  Hold h;
  h.update(true, 7, 7, v, 1000, out);
  CHECK(out[0] == 255, "the old stream is showing");
  h.update(true, 7, 8, v, 1001, out);    // restarted; a result of the old stream was still waiting
  for (int i = 0; i < 8; ++i) CHECK(out[i] == 0, "held and pending results of the old stream are dropped");

  CHECK(a.sync(8, 44100), "a new generation resets");
  fresh.reset(44100);
  a.process(&quiet[0], 2048, v);
  fresh.process(&quiet[0], 2048, want);
  CHECK(memcmp(v, want, 8) == 0 && a.reference() == fresh.reference(), "as if the analyser were new");
  CHECK(v[5] > 0 && v[0] == 0, "the quiet restart shows its own band");
  kept.sync(7, 44100);
  kept.process(&quiet[0], 2048, stale);
  CHECK(stale[0] > 0 && stale[5] == 0, "without the new generation it would not (the bug this rule fixes)");
  h.update(true, 8, 8, v, 1020, out);
  CHECK(memcmp(out, v, 8) == 0, "results of the new stream are shown");

  CHECK(a.sync(8, 48000) && a.sampleRate() == 48000, "a new rate resets");
  CHECK(a.sync(8, 0) && !a.sync(8, 44100), "rate 0 is 44100");
}

static void testQueue() {
  gTest = "Y14 queue";
  static BlockQueue q;
  Pcm p(2 * 256 * 20);
  for (size_t i = 0; i < p.size() / 2; ++i) { p[2 * i] = (int16_t)i; p[2 * i + 1] = (int16_t)(i + 3); }   // mono i + 1
  CHECK(q.front() == nullptr && q.waiting() == 0, "starts empty");
  q.pop();
  CHECK(q.waiting() == 0, "pop on empty does nothing");
  q.push(&p[0], 255, 1, 44100);
  CHECK(q.front() == nullptr, "a part block is not shown");
  q.push(&p[2 * 255], 2, 1, 44100);
  const Block *b = q.front();
  CHECK(b && b->generation == 1 && b->rate == 44100 && b->mono[0] == 1 && b->mono[255] == 256, "a full block");
  q.push(&p[0], 200, 2, 44100);          // discards the one frame of generation 1
  q.push(&p[2 * 200], 56, 2, 44100);
  CHECK(q.waiting() == 2, "a restart keeps full blocks");
  q.pop();
  b = q.front();
  CHECK(b && b->generation == 2 && b->mono[0] == 1 && b->mono[255] == 256, "a new generation starts a new block");
  q.pop();
  q.push(&p[0], 100, 2, 44100);
  q.push(&p[0], 256, 2, 48000);
  b = q.front();
  CHECK(b && b->rate == 48000 && b->mono[0] == 1, "so does a new rate");
  q.pop();
  CHECK(q.dropped() == 0, "nothing dropped so far");
  for (int round = 0; round < 3; ++round) {
    const uint32_t before = q.dropped();
    q.push(&p[0], 256 * 18, 3, 48000);
    CHECK(q.waiting() == BlockQueue::SLOTS - 1 && q.dropped() - before == 3, "the newest blocks are dropped");
    bool order = true;
    for (int i = 0; i < BlockQueue::SLOTS - 1; ++i) {
      b = q.front();
      if (!b || b->mono[0] != 256 * i + 1 || b->mono[255] != 256 * i + 256) order = false;
      q.pop();
    }
    CHECK(order && q.front() == nullptr, "waiting blocks are untouched and in order");
  }
  const int16_t hard[4] = { -32768, -32768, 32767, 32767 };
  Pcm e(2 * 256);
  for (size_t i = 0; i < e.size(); ++i) e[i] = hard[i % 4];
  q.push(&e[0], 256, 3, 48000);
  CHECK(q.front()->mono[0] == -32768 && q.front()->mono[1] == 32767, "extremes do not wrap");
}

// Two real threads: every block that arrives is whole, and none is lost uncounted
static void testQueueThreads() {
  gTest = "Y14 threads";
  static BlockQueue q;
  const uint32_t blocks = 40000;
  std::atomic<bool> done(false);
  std::thread producer([&] {
    int16_t s[2 * 100];
    uint32_t at = 0;
    while (at < blocks * 256) {
      uint32_t n = blocks * 256 - at < 100 ? blocks * 256 - at : 100;
      for (uint32_t i = 0; i < n; ++i) s[2 * i] = s[2 * i + 1] = (int16_t)((at + i) / 256 % 30011);
      q.push(s, n, 1, 44100);
      at += n;
      if (at % 6400 == 0) std::this_thread::yield();
    }
    done = true;
  });
  uint32_t got = 0;
  bool whole = true;
  for (;;) {
    const bool last = done;
    const Block *b = q.front();
    if (!b) { if (last) break; continue; }
    for (int i = 1; i < 256; ++i) if (b->mono[i] != b->mono[0]) whole = false;
    q.pop();
    ++got;
  }
  producer.join();
  CHECK(whole, "no block is torn");
  CHECK(got > 0 && got + q.dropped() == blocks, "arrived + dropped = pushed");
}

int main() {
  testQueue();
  testQueueThreads();
  testEdges();
  testCentres();
  testSweep();
  testModel();
  testChunks();
  testReference();
  testExtremes();
  testReset();
  testHold();
  testRestart();
  printf("%d passed, %d failed\n", gPass, gFail);
  return gFail ? 1 : 0;
}
