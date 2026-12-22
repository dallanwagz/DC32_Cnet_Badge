// What the band analysis costs on the ESP32 (SPEC.md Y13, Y16..Y18). Built and run by esp32_cost.sh in a simulator.
#include "audio_bands.h"
#include <math.h>
#include <new>

extern "C" {
#ifdef __XTENSA__
uint32_t __stack_chk_guard = 1;
void __stack_chk_fail() { for (;;) {} }
#endif

static int16_t pcm[2048];               // one 4096-byte callback
alignas(8) static char queueAt[sizeof(bands::BlockQueue)], analyzerAt[sizeof(bands::Analyzer)];
static bands::BlockQueue *queue;
static bands::Analyzer *analyzer;
static uint8_t levels[bands::NUM_BANDS];

int prepare() {
  uint32_t r = 1;
  for (int i = 0; i < 2048; ++i) {
    r ^= r << 13; r ^= r >> 17; r ^= r << 5;
    pcm[i] = (int16_t)((r & 0x3FFF) - 0x1000);
  }
  queue = new (queueAt) bands::BlockQueue;
  analyzer = new (analyzerAt) bands::Analyzer;
  return pcm[7];
}

// The peak and bass loop of audioLevelReader(), copied: it runs in every mode
int levelLoop() {
  static float lp = 0.0f;
  int32_t peak = 0, bassPeak = 0;
  for (uint32_t i = 0; i + 1 < 2048; i += 2) {
    float mono = (pcm[i] + pcm[i + 1]) * 0.5f;
    lp += (mono - lp) / 32.0f;
    int32_t bass = (int32_t)fabsf(lp);
    int32_t l = pcm[i], r = pcm[i + 1];
    if (l < 0) l = -l;
    if (r < 0) r = -r;
    if (l > peak) peak = l;
    if (r > peak) peak = r;
    if (bass > bassPeak) bassPeak = bass;
  }
  return peak + bassPeak;
}

// What the analysis adds to a 4096-byte callback
int push4096() {
  queue->push(pcm, 1024, 1, 44100);
  return queue->waiting();
}

// One pass of loop(); at 44.1 kHz three blocks of four have one transform, the fourth has two and the tick
int analyseBlock() {
  bool tick = analyzer->analyse(queue->front()->mono, levels);
  queue->pop();
  uint32_t h = tick;
  if (tick) for (int i = 0; i < bands::NUM_BANDS; ++i) h = h * 31 + levels[i];
  return (int)(h & 0xFFFFFF);
}
}

#ifdef __XTENSA__
int main() { return 0; }
#else
#include <stdio.h>
int main() {
  printf("%d", prepare());
  printf(" %d", levelLoop());
  for (int k = 0; k < 2; ++k) {
    printf(" %d", push4096());
    for (int i = 0; i < 4; ++i) printf(" %d", analyseBlock());
  }
  printf("\n");
}
#endif
