#pragma once
// Eight-band spectrum analysis of the decoded audio (SPEC.md, rules F1..F12, Y1..Y12).
// Pure C++11: no Arduino, no allocation, no float. Runs in the A2DP data callback.
#include <stdint.h>

namespace bands {

const int NUM_BANDS = 8;
const uint32_t STALE_MS = 100;   // F10

class Analyzer {
public:
  Analyzer();                          // same as reset(44100)
  void reset(uint32_t sampleRate);     // forget all audio and levels; 0 means 44100
  // Call before process(): resets if the generation or the rate differs from the last sync (Y11). Returns whether
  // it did.
  bool sync(uint32_t generation, uint32_t sampleRate);
  uint32_t sampleRate() const;
  // Feeds interleaved stereo. Returns the number of ticks completed (F5). If > 0, out[i] is the highest level
  // of band i over those ticks; if 0, out is not written.
  int process(const int16_t *stereo, uint32_t frames, uint8_t out[NUM_BANDS]);
  int32_t reference() const;           // R (F8)
  uint16_t edgeBin(int i) const;       // K[i] (F4), i = 0..NUM_BANDS

private:
  static const int N = 256;            // real points per transform
  static const int M = N / 2;          // complex points
  static const int LOW_BANDS = 5;      // bands 0..4 use the decimated path

  void transform(const int16_t *ring, int start);
  uint64_t binPower(int k) const;
  uint64_t bandPower(int band) const;
  void highBlock();
  void tick(uint8_t level[NUM_BANDS]);

  bool synced_;
  uint32_t generation_;
  uint32_t rate_;
  int decim_;                          // D (F2)
  int cicShift_;                       // 3 * log2 D (F3)
  int highShift_;                      // log2(D / 2)
  uint16_t binLo_[NUM_BANDS], binHi_[NUM_BANDS];  // band i sums bins binLo_[i] .. binHi_[i] - 1

  uint32_t integ_[3], comb_[3];        // CIC state, modular
  int decimCount_;
  int16_t high_[N];
  int highPos_;
  int16_t low_[N];                     // ring of decimated samples
  int lowPos_;
  int lowNew_;                         // decimated samples since the last tick
  uint64_t highPower_[NUM_BANDS];      // summed over the HIGH blocks since the last tick

  int32_t ref_;
  uint32_t refAcc_;

  int16_t sin_[N];
  uint8_t rev_[M];                     // bit-reversed order
  int32_t re_[M], im_[M];              // work space
};

// The loop() side: turns "a new result, sometimes" into a value for every LED frame (F10). `tag` is the generation
// the result was made in and `generation` the current one: a change forgets the held value, and a result with
// another tag is ignored (Y11).
class Hold {
public:
  Hold();
  void update(bool fresh, uint32_t tag, uint32_t generation, const uint8_t in[NUM_BANDS], uint32_t nowMs,
              uint8_t out[NUM_BANDS]);
private:
  bool valid_;
  uint32_t generation_;
  uint32_t at_;
  uint8_t last_[NUM_BANDS];
};

}  // namespace bands
