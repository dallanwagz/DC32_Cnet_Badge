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
const uint32_t PULSE_MS = 350;         // SPEC M4
const uint32_t LINK_FLASH_MS = 1000;   // SPEC-IDLE D4
const int MAX_STOPS = 4;               // SPEC-V3 H1
const uint32_t BEAT_FLASH_MS = 150;    // SPEC-V3 H9
const uint32_t DIM_FADE_MS = 3000;     // SPEC-V3 Z2

const uint32_t FORGET_HOLD_MS = 10000; // SPEC-PADS PF8: as pads::FORGET_HOLD_MS
const uint32_t FORGET_SHOW_MS = 1200;

struct Rgb { uint8_t r, g, b; };

struct Inputs {
  uint32_t nowMs;
  uint16_t peak;
  uint16_t bassPeak;
  bool connected;
  bool playing;
  bool muted;
  uint8_t volume;
  uint8_t bands[NUM_LEDS] = { 0, 0, 0, 0, 0, 0, 0, 0 };  // 0..255 per band, 0 = bass (SPEC M1)
};

// C1: runtime-tunable parameters. 255/25/600/20/15/1500 are the defaults.
struct Config {
  uint8_t brightness;      // 255 = unchanged output
  uint8_t fallPxPerS;      // replaces FALL_PX_PER_S
  uint16_t peakHoldMs;     // replaces PEAK_HOLD_MS
  uint8_t cometPxPerS;     // replaces COMET_SPEED_PX_PER_S
  uint8_t beatRatioX10;    // replaces BEAT_RATIO (ratio = beatRatioX10 / 10.0f)
  uint16_t classicColorMs; // replaces CLASSIC_COLOR_MS
  uint8_t idleAnim;        // SPEC-IDLE D2: 0..7 one animation, 8 = cycle
  uint8_t idleSpeedX10;    // idle speed x10
  uint8_t idleCycleMin;    // minutes per animation while cycling
  uint8_t idleBrightness;  // extra scale for idle frames, 255 = none
  uint8_t paletteStops;    // SPEC-V3 H1: 0 = built-in colours, else how many stops are in use
  Rgb palette[MAX_STOPS];
  uint8_t beatFlash;       // not 0: flash on the beat
  uint8_t dimAfterMin;     // minutes until the idle picture dims, 0 = never
  uint8_t dimLevel;        // scale of the dimmed idle picture, 0 = off
};
// {255, 25, 600, 20, 15, 1500, 8, 10, 2, 255, 0, {sunset}, 0, 0, 32}
Config defaultConfig();

enum Mode { MODE_GRADIENT = 0, MODE_CLASSIC, MODE_RAINBOW, MODE_COMET,
            MODE_SPECTRUM, MODE_PULSE, MODE_MIRROR, MODE_COUNT };
enum Event { EVENT_VOLUME = 0, EVENT_MUTE, EVENT_MODE, EVENT_BONDED, EVENT_LINK_UP, EVENT_LINK_DOWN,
             EVENT_SLEEP_ON, EVENT_SLEEP_OFF };  // a pad started or cancelled the sleep timer (SPEC-PADS PM10)
// SPEC-IDLE D1: what runs while no music plays
enum IdleAnim { IDLE_RAINBOW = 0, IDLE_THEATER, IDLE_WIPE, IDLE_LARSON, IDLE_TWINKLE, IDLE_FIRE, IDLE_BREATHE,
                IDLE_COMETS, IDLE_COUNT };
const int IDLE_CYCLE = IDLE_COUNT;

// SPEC-PADS PF8
enum ForgetPicture { FORGET_OFF = 0, FORGET_HOLDING, FORGET_RUNNING, FORGET_DONE, FORGET_CANCELLED, FORGET_REFUSED };

// 0..LEVEL_MAX for a peak (R6)
uint16_t peakToLevel(uint16_t peak);
// The colour wheel of the original firmware (R7)
Rgb wheel(uint8_t pos);
// Palette lookups (SPEC-V3 H2), stops 1..MAX_STOPS. Line: first stop at 0, last at 255. Loop: the last blends into the first.
Rgb paletteLine(const Rgb *palette, int stops, uint8_t pos);
Rgb paletteLoop(const Rgb *palette, int stops, uint8_t pos);
// True for the modes that draw Inputs::bands (M1); the others need no band analysis
bool modeUsesBands(int mode);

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
  // SPEC-PADS PF8: above every other picture. HOLDING and RUNNING stay until the next call.
  void showForget(ForgetPicture picture, uint32_t nowMs);
  bool forgetShown() const { return forget_ != FORGET_OFF; }  // in the most recent render
  // SPEC-IDLE D3/E10: the idle animation chosen by the most recent render (0..7)
  int idleAnim() const;
  // SPEC-V3 Z1: somebody is here, so the idle picture is bright again
  void wake();
  // SPEC-V3 VA12: the idle picture is dimmed all the way to off
  bool dimmedOff() const { return dimScale() == 0; }
  void render(const Inputs &in, Rgb out[NUM_LEDS]);
private:
  // Random colours are kept as their wheel position and looked up when drawn (SPEC-V3 H6)
  struct CometState { float pos; uint8_t hue; bool alive; };
  struct Twinkle { bool active; uint64_t start; uint8_t hue; };
  struct IdleComet { bool alive; uint64_t born; uint8_t hue; };

  Rgb hueColor(uint8_t pos) const;               // the wheel, or the palette as a loop
  Rgb wipeColor(uint64_t k) const;
  uint8_t dimScale() const;

  bool overlayActive(uint32_t nowMs) const;

  void updateLevel(uint32_t dt, uint16_t peak);
  void updatePeakHold(uint32_t dt);
  void updateIdle(uint32_t dt);
  void idleEventTwinkle(uint64_t at);
  void idleEventFire();
  void idleEventComets(uint64_t at);
  void updateClassic(uint32_t dt);
  void updateRainbow(uint32_t dt);
  void updateComet(uint32_t dt, uint16_t bassPeak);
  void updateBands(uint32_t dt, const uint8_t bands[NUM_LEDS]);
  void updatePulse(uint32_t dt);
  void updatePairing(uint32_t dt);
  void updateFlash(uint32_t dt);
  void updateQuiet(uint32_t dt, bool idle);

  void drawIdle(int anim, Rgb out[NUM_LEDS]) const;
  void drawLink(Rgb out[NUM_LEDS]) const;
  void drawMuted(Rgb out[NUM_LEDS]) const;
  void drawOverlay(const Inputs &in, Rgb out[NUM_LEDS]) const;
  void drawForget(uint32_t nowMs, Rgb out[NUM_LEDS]) const;
  void drawBonded(Rgb out[NUM_LEDS]) const;
  void drawPairing(Rgb out[NUM_LEDS]) const;
  void applyBrightness(Rgb out[NUM_LEDS]) const;
  void drawGradient(Rgb out[NUM_LEDS]) const;
  void drawClassic(Rgb out[NUM_LEDS]) const;
  void drawRainbow(Rgb out[NUM_LEDS]) const;
  void drawComet(Rgb out[NUM_LEDS]) const;
  void drawSpectrum(Rgb out[NUM_LEDS]) const;
  void drawPulse(Rgb out[NUM_LEDS]) const;
  void drawMirror(Rgb out[NUM_LEDS]) const;
  void drawFlash(Rgb out[NUM_LEDS]) const;

  uint8_t nextRandomByte();
  uint8_t nextIdleByte();

  Mode mode_;
  Config cfg_;
  bool pairingOpen_;
  ForgetPicture forget_;
  uint32_t forgetStart_;
  uint32_t pairingPhase_;
  uint32_t rng_;
  uint32_t lastNow_;
  bool hasLast_;
  // SPEC-IDLE: idle clocks, state and the separate idle RNG (E1, E2)
  uint32_t idleRng_;
  uint64_t idleMs_;
  uint32_t idleRem_;
  uint64_t cycleMs_;
  int shownIdle_;
  Twinkle twinkles_[NUM_LEDS];
  uint8_t heat_[NUM_LEDS];
  IdleComet idleComets_[MAX_COMETS];
  // SPEC-IDLE D4/E11: the link flash, raised by the renderer itself
  bool hasConnected_;
  bool lastConnected_;
  bool hasLink_;
  Event linkEvent_;
  uint32_t linkStart_;
  int level_;
  int peakK_;
  int peakHoldK_;
  uint32_t peakHeld_;
  bool hasOverlay_;
  Event overlayEvent_;
  uint32_t overlayStart_;

  uint8_t classicHue_;
  uint32_t classicTimer_;
  bool classicHasColor_;
  float hueBase_;
  CometState comets_[MAX_COMETS];
  float beatAvg_;
  bool hasBeat_;
  uint32_t sinceBeatMs_;
  // SPEC M2, M4, M6
  bool beatNow_;
  int bandLevel_[NUM_LEDS];
  int pulse_;
  uint8_t hueStep_;
  uint32_t driftMs_;
  // SPEC-V3 H9, Z1
  uint32_t flashMs_;
  uint32_t quietMs_;
};

}  // namespace ledfx
