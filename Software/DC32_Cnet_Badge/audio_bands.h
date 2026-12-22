#pragma once
// Eight-band spectrum analysis of the decoded audio (SPEC.md, rules F1..F12, Y1..Y18).
// Pure C++11: no Arduino, no allocation, no float. The A2DP data callback only fills a BlockQueue; the analysis runs
// in loop() (Y14).
#include <atomic>
#include <stdint.h>

namespace bands {

const int NUM_BANDS = 8;
const uint32_t STALE_MS = 100;   // F10

struct Block {
  static const int FRAMES = 256;
  uint32_t generation;                 // of the stream it belongs to (Y11)
  uint32_t rate;
  int16_t mono[FRAMES];
};

// Hands audio from the Bluetooth task to loop() without a lock (Y14). One task pushes, one other task reads.
class BlockQueue {
public:
  static const int SLOTS = 16;         // one is always being filled, so SLOTS - 1 can wait
  BlockQueue();
  // The producer. Never waits: a full block with nowhere to go is dropped.
  void push(const int16_t *stereo, uint32_t frames, uint32_t generation, uint32_t rate);
  // The consumer. The block stays valid until pop(); front() is null when none is waiting.
  const Block *front() const;
  void pop();
  int waiting() const;
  uint32_t dropped() const;            // blocks lost since the start

private:
  Block slot_[SLOTS];
  std::atomic<uint32_t> head_;         // slot being filled; written by the producer only
  std::atomic<uint32_t> tail_;         // oldest full slot; written by the consumer only
  std::atomic<uint32_t> dropped_;
  int fill_;                           // frames in the slot being filled
};

class Analyzer {
public:
  Analyzer();                          // same as reset(44100)
  void reset(uint32_t sampleRate);     // forget all audio and levels; 0 means 44100
  // Call before analyse(): resets if the generation or the rate differs from the last sync (Y11). Returns whether
  // it did.
  bool sync(uint32_t generation, uint32_t sampleRate);
  uint32_t sampleRate() const;
  // Feeds the next Block::FRAMES mono frames. Returns whether they completed a tick (F5); only then is out written.
  bool analyse(const int16_t *mono, uint8_t out[NUM_BANDS]);
  int32_t reference() const;           // R (F8)
  uint16_t edgeBin(int i) const;       // K[i] (F4), i = 0..NUM_BANDS

private:
  static const int N = Block::FRAMES;  // real points per transform
  static const int M = N / 2;          // complex points
  static const int LOW_BANDS = 5;      // bands 0..4 use the decimated path

  void transform(const int16_t *ring, int start);
  uint64_t bandPower(int band) const;
  void tick(uint8_t level[NUM_BANDS]);

  bool synced_;
  uint32_t generation_;
  uint32_t rate_;
  int decim_;                          // D (F2)
  int cicShift_;                       // 3 * log2 D (F3)
  int highShift_;                      // log2(D / 2)
  uint16_t binLo_[NUM_BANDS], binHi_[NUM_BANDS];  // band i sums bins binLo_[i] .. binHi_[i] - 1

  uint32_t integ_[3], comb_[3];        // CIC state, modular
  int16_t low_[N];                     // ring of decimated samples
  int lowPos_;
  int lowNew_;                         // decimated samples since the last tick
  uint64_t highPower_[NUM_BANDS];      // summed over the HIGH blocks since the last tick

  int32_t ref_;
  uint32_t refAcc_;

  int16_t sin_[N];                     // Q15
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
