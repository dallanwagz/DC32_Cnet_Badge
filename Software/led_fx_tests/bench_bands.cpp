// Cost of the band analysis on the host, against the Goertzel alternatives (SPEC.md F2). Not a test. For the cost on the
// ESP32 use esp32_cost.sh.
//   clang++ -std=c++11 -O2 -I../DC32_Cnet_Badge bench_bands.cpp ../DC32_Cnet_Badge/audio_bands.cpp -o /tmp/bench && /tmp/bench
#include "audio_bands.h"
#include <chrono>
#include <stdio.h>
#include <vector>

typedef std::chrono::steady_clock Clock;
static volatile int64_t sink;

static double nsPerFrame(Clock::time_point t0, uint32_t frames) {
  return std::chrono::duration<double, std::nano>(Clock::now() - t0).count() / frames;
}

// One fixed-point Goertzel resonator per bin, over the same audio
static double goertzel(const std::vector<int16_t> &p, int bins) {
  const uint32_t frames = (uint32_t)(p.size() / 2);
  std::vector<int32_t> s1(bins, 0), s2(bins, 0), c(bins);
  for (int k = 0; k < bins; ++k) c[k] = 32000 - k * 90;
  Clock::time_point t0 = Clock::now();
  for (uint32_t i = 0; i < frames; ++i) {
    int32_t x = (p[2 * i] + p[2 * i + 1]) >> 1;
    for (int k = 0; k < bins; ++k) {
      int32_t s = x + (int32_t)(((int64_t)s1[k] * c[k]) >> 14) - s2[k];
      s2[k] = s1[k];
      s1[k] = s;
    }
    if ((i & 1023) == 1023) for (int k = 0; k < bins; ++k) { sink = sink + s1[k]; s1[k] = s2[k] = 0; }
  }
  return nsPerFrame(t0, frames);
}

int main() {
  const uint32_t frames = 1024 * 2000;
  std::vector<int16_t> p(2 * frames);
  uint32_t rng = 1;
  for (size_t i = 0; i < p.size(); ++i) {
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    p[i] = (int16_t)(rng & 0x3FFF);
  }
  bands::Analyzer a;
  uint8_t out[8] = { 0 };
  Clock::time_point t0 = Clock::now();
  int16_t mono[bands::Block::FRAMES];
  for (uint32_t at = 0; at < frames; at += bands::Block::FRAMES) {
    for (int i = 0; i < bands::Block::FRAMES; ++i) mono[i] = (int16_t)((p[2 * (at + i)] + p[2 * (at + i) + 1]) >> 1);
    sink = sink + a.analyse(mono, out) + out[0];
  }
  printf("dual-rate FFT (this module)      %7.1f ns/frame  covers 60 Hz - 12 kHz, %u bytes\n", nsPerFrame(t0, frames),
         (unsigned)sizeof(a));
  printf("Goertzel, 8 bins (1 per band)    %7.1f ns/frame  hears only 8 x 43 Hz\n", goertzel(p, 8));
  printf("Goertzel, 277 bins (every bin)   %7.1f ns/frame  covers 60 Hz - 12 kHz\n", goertzel(p, 277));
  return 0;
}
