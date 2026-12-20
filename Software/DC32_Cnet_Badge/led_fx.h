#pragma once
#include <stdint.h>

namespace ledfx {

const int NUM_LEDS = 8;
const int LEVEL_MAX = NUM_LEDS * 256;
const int MAX_PIXEL_SUM = 255;
const float TOP_DB = -3.0f;
const float FLOOR_DB = -39.0f;
const int FALL_PX_PER_S = 25;
const uint32_t PEAK_HOLD_MS = 600;
const uint32_t PEAK_FALL_MS = 80;
const uint32_t CLASSIC_COLOR_MS = 1500;
const uint32_t SCAN_PERIOD_MS = 2000;
const uint32_t BREATHE_PERIOD_MS = 4000;
const uint32_t OVERLAY_MS = 1200;
const float BEAT_RATIO = 1.5f;
const uint16_t BEAT_MIN = 1000;
const uint32_t BEAT_GAP_MS = 150;
const uint32_t BEAT_AVG_MS = 1000;
const int COMET_SPEED_PX_PER_S = 20;
const int MAX_COMETS = 4;

struct Rgb { uint8_t r, g, b; };

struct Inputs {
  uint32_t nowMs;
  uint16_t peak;
  uint16_t bassPeak;
  bool connected;
  bool playing;
  bool muted;
  uint8_t volume;
};

// C1: runtime-tunable parameters. 255/25/600/20/15/1500 are the defaults.
struct Config {
  uint8_t brightness;      // 255 = unchanged output
  uint8_t fallPxPerS;      // replaces FALL_PX_PER_S
  uint16_t peakHoldMs;     // replaces PEAK_HOLD_MS
  uint8_t cometPxPerS;     // replaces COMET_SPEED_PX_PER_S
  uint8_t beatRatioX10;    // replaces BEAT_RATIO (ratio = beatRatioX10 / 10.0f)
  uint16_t classicColorMs; // replaces CLASSIC_COLOR_MS
};
// {255, 25, 600, 20, 15, 1500}
Config defaultConfig();

enum Mode { MODE_GRADIENT = 0, MODE_CLASSIC, MODE_RAINBOW, MODE_COMET, MODE_COUNT };
enum Event { EVENT_VOLUME = 0, EVENT_MUTE, EVENT_MODE, EVENT_BONDED };

// 0..LEVEL_MAX for a peak (R6)
uint16_t peakToLevel(uint16_t peak);
// The colour wheel of the original firmware (R7)
Rgb wheel(uint8_t pos);

class Renderer {
public:
  explicit Renderer(uint32_t seed);
  void setMode(int mode);
  Mode mode() const;
  void nextMode(uint32_t nowMs);
  void prevMode(uint32_t nowMs);
  void notify(Event event, uint32_t nowMs);
  void setConfig(const Config &c);
  Config config() const;
  void setPairing(bool open);
  void render(const Inputs &in, Rgb out[NUM_LEDS]);
private:
  struct CometState { float pos; Rgb color; bool alive; };

  bool overlayActive(uint32_t nowMs) const;

  void updateLevel(uint32_t dt, uint16_t peak);
  void updatePeakHold(uint32_t dt);
  void updateScanner(uint32_t dt);
  void updateBreathe(uint32_t dt);
  void updateClassic(uint32_t dt);
  void updateRainbow(uint32_t dt);
  void updateComet(uint32_t dt, uint16_t bassPeak);
  void updatePairing(uint32_t dt);

  void drawScanner(Rgb out[NUM_LEDS]) const;
  void drawBreathe(Rgb out[NUM_LEDS]) const;
  void drawMuted(Rgb out[NUM_LEDS]) const;
  void drawOverlay(const Inputs &in, Rgb out[NUM_LEDS]) const;
  void drawBonded(Rgb out[NUM_LEDS]) const;
  void drawPairing(Rgb out[NUM_LEDS]) const;
  void applyBrightness(Rgb out[NUM_LEDS]) const;
  void drawGradient(Rgb out[NUM_LEDS]) const;
  void drawClassic(Rgb out[NUM_LEDS]) const;
  void drawRainbow(Rgb out[NUM_LEDS]) const;
  void drawComet(Rgb out[NUM_LEDS]) const;

  uint8_t nextRandomByte();

  Mode mode_;
  Config cfg_;
  bool pairingOpen_;
  uint32_t pairingPhase_;
  uint32_t rng_;
  uint32_t lastNow_;
  bool hasLast_;
  uint32_t scanPhase_;
  uint32_t breathePhase_;
  int level_;
  int peakK_;
  int peakHoldK_;
  uint32_t peakHeld_;
  bool hasOverlay_;
  Event overlayEvent_;
  uint32_t overlayStart_;

  Rgb classicColor_;
  uint32_t classicTimer_;
  bool classicHasColor_;
  float hueBase_;
  CometState comets_[MAX_COMETS];
  float beatAvg_;
  bool hasBeat_;
  uint32_t sinceBeatMs_;
};

}  // namespace ledfx
