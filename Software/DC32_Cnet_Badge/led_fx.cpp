#include "led_fx.h"
#include <math.h>

namespace ledfx {

namespace {

inline void fillOff(Rgb out[NUM_LEDS]) {
  Rgb z = { 0, 0, 0 };
  for (int i = 0; i < NUM_LEDS; ++i) out[i] = z;
}

inline Rgb scaleRgb(Rgb c, int f) {
  Rgb o;
  o.r = (uint8_t)((int)c.r * f / 256);
  o.g = (uint8_t)((int)c.g * f / 256);
  o.b = (uint8_t)((int)c.b * f / 256);
  return o;
}

inline int32_t maxInt(int32_t a, int32_t b) { return a > b ? a : b; }

// C1: zero is treated as 1 in these four fields, so nothing stalls or
// divides by zero.
inline int32_t effFall(const Config &c) {
  return c.fallPxPerS == 0 ? 1 : (int32_t)c.fallPxPerS;
}
inline int32_t effComet(const Config &c) {
  return c.cometPxPerS == 0 ? 1 : (int32_t)c.cometPxPerS;
}
inline float effBeatRatio(const Config &c) {
  int32_t x = c.beatRatioX10 == 0 ? 1 : (int32_t)c.beatRatioX10;
  return (float)x / 10.0f;
}
inline int32_t effClassicMs(const Config &c) {
  return c.classicColorMs == 0 ? 1 : (int32_t)c.classicColorMs;
}
// SPEC-IDLE D2
inline int effIdle(const Config &c) {
  return c.idleAnim > IDLE_CYCLE ? IDLE_CYCLE : (int)c.idleAnim;
}
inline uint32_t effIdleSpeed(const Config &c) {
  return c.idleSpeedX10 == 0 ? 1u : (uint32_t)c.idleSpeedX10;
}
inline uint64_t effCycleMs(const Config &c) {
  return (uint64_t)(c.idleCycleMin == 0 ? 1 : c.idleCycleMin) * 60000u;
}

// A5: pixels over the limit are scaled down with integers.
inline void limitPixels(Rgb out[NUM_LEDS]) {
  for (int i = 0; i < NUM_LEDS; ++i) {
    int32_t sum = (int32_t)out[i].r + out[i].g + out[i].b;
    if (sum > MAX_PIXEL_SUM) {
      out[i].r = (uint8_t)((int32_t)out[i].r * 255 / sum);
      out[i].g = (uint8_t)((int32_t)out[i].g * 255 / sum);
      out[i].b = (uint8_t)((int32_t)out[i].b * 255 / sum);
    }
  }
}

// E3: scale a colour by a/b, per channel, floor.
inline Rgb scaleFrac(Rgb c, uint32_t a, uint32_t b) {
  Rgb o;
  o.r = (uint8_t)((uint32_t)c.r * a / b);
  o.g = (uint8_t)((uint32_t)c.g * a / b);
  o.b = (uint8_t)((uint32_t)c.b * a / b);
  return o;
}

// SPEC-V3 H1
inline int effStops(const Config &c) {
  return c.paletteStops > MAX_STOPS ? MAX_STOPS : (int)c.paletteStops;
}

// (a * (whole - f) + b * f) / whole per channel, then A5's limit for one pixel (SPEC-V3 H2)
Rgb blendLimited(Rgb a, Rgb b, int32_t f, int32_t whole) {
  int32_t r = ((int32_t)a.r * (whole - f) + (int32_t)b.r * f) / whole;
  int32_t g = ((int32_t)a.g * (whole - f) + (int32_t)b.g * f) / whole;
  int32_t bl = ((int32_t)a.b * (whole - f) + (int32_t)b.b * f) / whole;
  int32_t sum = r + g + bl;
  if (sum > MAX_PIXEL_SUM) {
    r = r * 255 / sum;
    g = g * 255 / sum;
    bl = bl * 255 / sum;
  }
  Rgb o = { (uint8_t)r, (uint8_t)g, (uint8_t)bl };
  return o;
}

}  // namespace

Config defaultConfig() {
  Config c;
  c.brightness = 255;
  c.fallPxPerS = 25;
  c.peakHoldMs = 600;
  c.cometPxPerS = 20;
  c.beatRatioX10 = 15;
  c.classicColorMs = 1500;
  c.idleAnim = IDLE_CYCLE;
  c.idleSpeedX10 = 10;
  c.idleCycleMin = 2;
  c.idleBrightness = 255;
  c.paletteStops = 0;
  const Rgb sunset[MAX_STOPS] = { { 0x3A, 0x1F, 0xFF }, { 0xC8, 0x1F, 0xE0 }, { 0xFF, 0x2E, 0x88 }, { 0xFF, 0x9A, 0x2E } };
  for (int i = 0; i < MAX_STOPS; ++i) c.palette[i] = sunset[i];
  c.beatFlash = 0;
  c.dimAfterMin = 0;
  c.dimLevel = 32;
  return c;
}

uint16_t peakToLevel(uint16_t peak) {
  if (peak == 0) return 0;
  float db = 20.0f * log10f((float)peak / 32767.0f);
  float lvl = (db - FLOOR_DB) / (TOP_DB - FLOOR_DB) * (float)LEVEL_MAX;
  if (lvl < 0.0f) lvl = 0.0f;
  if (lvl > (float)LEVEL_MAX) lvl = (float)LEVEL_MAX;
  return (uint16_t)(int)(lvl + 0.5f);
}

Rgb wheel(uint8_t pos) {
  Rgb c;
  int p = 255 - (int)pos;
  int t;
  if (p < 85) {
    t = p * 3;
    c.r = (uint8_t)(255 - t);
    c.g = 0;
    c.b = (uint8_t)t;
  } else if (p < 170) {
    p -= 85;
    t = p * 3;
    c.r = 0;
    c.g = (uint8_t)t;
    c.b = (uint8_t)(255 - t);
  } else {
    p -= 170;
    t = p * 3;
    c.r = (uint8_t)t;
    c.g = (uint8_t)(255 - t);
    c.b = 0;
  }
  return c;
}

Rgb paletteLine(const Rgb *palette, int stops, uint8_t pos) {
  int32_t x = (int32_t)pos * (stops - 1);
  int k = (int)(x / 255);
  int32_t f = x % 255;
  return blendLimited(palette[k], palette[f == 0 ? k : k + 1], f, 255);
}

Rgb paletteLoop(const Rgb *palette, int stops, uint8_t pos) {
  int32_t x = (int32_t)pos * stops;
  int k = (int)(x / 256);
  return blendLimited(palette[k], palette[(k + 1) % stops], x % 256, 256);
}

bool modeUsesBands(int mode) {
  return mode == MODE_SPECTRUM || mode == MODE_PULSE || mode == MODE_MIRROR;
}

Renderer::Renderer(uint32_t seed)
    : mode_(MODE_GRADIENT),
      cfg_(defaultConfig()),
      pairingOpen_(false),
      forget_(FORGET_OFF),
      forgetStart_(0),
      pairingPhase_(0),
      rng_(seed == 0u ? 1u : seed),
      lastNow_(0),
      hasLast_(false),
      idleRng_(seed == 0u ? 1u : seed),
      idleMs_(0),
      idleRem_(0),
      cycleMs_(0),
      shownIdle_(IDLE_RAINBOW),
      hasConnected_(false),
      lastConnected_(false),
      hasLink_(false),
      linkEvent_(EVENT_LINK_UP),
      linkStart_(0),
      level_(0),
      peakK_(-1),
      peakHoldK_(-1),
      peakHeld_(0),
      hasOverlay_(false),
      overlayEvent_(EVENT_VOLUME),
      overlayStart_(0),
      classicHue_(0),
      classicTimer_(0),
      classicHasColor_(false),
      hueBase_(0.0f),
      beatAvg_(0.0f),
      hasBeat_(false),
      sinceBeatMs_(0),
      beatNow_(false),
      pulse_(0),
      hueStep_(0),
      driftMs_(0),
      flashMs_(0),
      quietMs_(0) {
  for (int i = 0; i < MAX_COMETS; ++i) {
    comets_[i].pos = 0.0f;
    comets_[i].hue = 0;
    comets_[i].alive = false;
    idleComets_[i].alive = false;
    idleComets_[i].born = 0;
    idleComets_[i].hue = 0;
  }
  for (int i = 0; i < NUM_LEDS; ++i) {
    twinkles_[i].active = false;
    twinkles_[i].start = 0;
    twinkles_[i].hue = 0;
    heat_[i] = 64;   // E7
    bandLevel_[i] = 0;
  }
}

void Renderer::setMode(int mode) {
  if (mode < 0 || mode >= MODE_COUNT) mode_ = MODE_GRADIENT;
  else mode_ = (Mode)mode;
}

Mode Renderer::mode() const { return mode_; }

// B5: the struct is stored verbatim; zero-as-1 applies where values are used.
// E10: turning cycling on (from a fixed animation) restarts the rotation.
void Renderer::setConfig(const Config &c) {
  if (effIdle(cfg_) != IDLE_CYCLE && effIdle(c) == IDLE_CYCLE) cycleMs_ = 0;
  cfg_ = c;
}

int Renderer::idleAnim() const { return shownIdle_; }
void Renderer::wake() { quietMs_ = 0; }
Config Renderer::config() const { return cfg_; }

// C3: pairing is a plain flag, no time involved.
void Renderer::setPairing(bool open) { pairingOpen_ = open; }

void Renderer::showForget(ForgetPicture picture, uint32_t nowMs) {
  forget_ = picture;
  forgetStart_ = nowMs;
}

void Renderer::nextMode(uint32_t nowMs) {
  mode_ = (Mode)(((int)mode_ + 1) % MODE_COUNT);
  notify(EVENT_MODE, nowMs);
}

void Renderer::prevMode(uint32_t nowMs) {
  mode_ = (Mode)(((int)mode_ + MODE_COUNT - 1) % MODE_COUNT);
  notify(EVENT_MODE, nowMs);
}

void Renderer::notify(Event event, uint32_t nowMs) {
  // E11: the link flash is raised by the renderer itself only.
  if (event == EVENT_LINK_UP || event == EVENT_LINK_DOWN) return;
  hasOverlay_ = true;
  overlayEvent_ = event;
  overlayStart_ = nowMs;
}

bool Renderer::overlayActive(uint32_t nowMs) const {
  return hasOverlay_ && (uint32_t)(nowMs - overlayStart_) < OVERLAY_MS;
}

uint8_t Renderer::nextRandomByte() {
  // xorshift32 (R3)
  uint32_t x = rng_;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rng_ = x;
  return (uint8_t)(x & 0xFFu);
}

// E1: the idle generator, same xorshift32 as R3, separate state.
uint8_t Renderer::nextIdleByte() {
  uint32_t x = idleRng_;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  idleRng_ = x;
  return (uint8_t)(x & 0xFFu);
}

// E6
void Renderer::idleEventTwinkle(uint64_t at) {
  uint8_t px = nextIdleByte();
  uint8_t col = nextIdleByte();
  Twinkle &t = twinkles_[px % NUM_LEDS];
  t.active = true;
  t.start = at;
  t.hue = col;
}

// E7
void Renderer::idleEventFire() {
  for (int i = 0; i < NUM_LEDS; ++i) {
    uint32_t target = 64u + (uint32_t)(nextIdleByte() % 192u);
    heat_[i] = (uint8_t)(((uint32_t)heat_[i] + target) / 2u);
  }
}

// E9
void Renderer::idleEventComets(uint64_t at) {
  for (int i = 0; i < MAX_COMETS; ++i) {
    if (idleComets_[i].alive && at - idleComets_[i].born >= 1100u) idleComets_[i].alive = false;
  }
  int slot = -1;
  for (int i = 0; i < MAX_COMETS; ++i) {
    if (!idleComets_[i].alive) { slot = i; break; }
  }
  if (slot < 0) {
    slot = 0;
    for (int i = 1; i < MAX_COMETS; ++i) {
      if (idleComets_[i].born < idleComets_[slot].born) slot = i;
    }
  }
  idleComets_[slot].alive = true;
  idleComets_[slot].born = at;
  idleComets_[slot].hue = nextIdleByte();
}

// E2: the speed-scaled idle clock, and every idle event in (old, new] in time order
// (ties: TWINKLE, FIRE, COMETS). Runs on every render, shown or not.
void Renderer::updateIdle(uint32_t dt) {
  uint64_t u = (uint64_t)idleRem_ + (uint64_t)dt * effIdleSpeed(cfg_);
  uint64_t from = idleMs_;
  uint64_t to = from + u / 10u;
  idleRem_ = (uint32_t)(u % 10u);
  uint64_t nt = (from / 120u + 1u) * 120u;
  uint64_t nf = (from / 60u + 1u) * 60u;
  uint64_t nc = (from / 700u + 1u) * 700u;
  for (;;) {
    uint64_t next = nt;
    if (nf < next) next = nf;
    if (nc < next) next = nc;
    if (next > to) break;
    if (nt == next) { idleEventTwinkle(nt); nt += 120u; }
    if (nf == next) { idleEventFire(); nf += 60u; }
    if (nc == next) { idleEventComets(nc); nc += 700u; }
  }
  idleMs_ = to;
}

void Renderer::updateLevel(uint32_t dt, uint16_t peak) {
  int32_t t = (int32_t)peakToLevel(peak);
  if (t >= level_) {
    level_ = (int)t;
  } else {
    int32_t fall = effFall(cfg_) * 256 * (int32_t)dt / 1000;
    int32_t nl = (int32_t)level_ - fall;
    level_ = (int)(nl < t ? t : nl);
  }
}

// A2: peak hold timing from accumulated dt.
void Renderer::updatePeakHold(uint32_t dt) {
  int top = level_ > 0 ? (level_ - 1) / 256 : -1;
  if (top >= peakK_) {
    peakK_ = top;
    peakHoldK_ = top;
    peakHeld_ = 0;
    return;
  }
  peakHeld_ += dt;
  int32_t holdMs = (int32_t)cfg_.peakHoldMs;
  if (peakHeld_ >= (uint32_t)holdMs) {
    int k = peakHoldK_ - 1 - (int)((int32_t)(peakHeld_ - (uint32_t)holdMs) / (int32_t)PEAK_FALL_MS);
    if (k < -1) k = -1;
    // B7: K never rises except when a new top is >= K.
    if (k > peakK_) k = peakK_;
    peakK_ = k;
  }
}

// A3: the colour timer accumulates dt; picks happen in every state.
void Renderer::updateClassic(uint32_t dt) {
  if (!classicHasColor_) {
    classicHue_ = nextRandomByte();
    classicHasColor_ = true;
    classicTimer_ = 0;
    return;
  }
  classicTimer_ += dt;
  int32_t period = effClassicMs(cfg_);
  if (classicTimer_ >= (uint32_t)period) {
    // B6: at most one pick per render.
    classicTimer_ %= (uint32_t)period;
    classicHue_ = nextRandomByte();
  }
}

// C4: the PAIRING phase advances on every render (R5).
void Renderer::updatePairing(uint32_t dt) {
  pairingPhase_ = (pairingPhase_ + dt) % 1000u;
}

// A4: advance hueBase after L has been updated.
void Renderer::updateRainbow(uint32_t dt) {
  float rate = 64.0f + 192.0f * (float)level_ / (float)LEVEL_MAX;
  hueBase_ += rate * (float)dt / 1000.0f;
  while (hueBase_ >= 256.0f) hueBase_ -= 256.0f;
  while (hueBase_ < 0.0f) hueBase_ += 256.0f;
}

// R16 beat detector and comets.
void Renderer::updateComet(uint32_t dt, uint16_t bassPeak) {
  // A6: time since the last beat is accumulated dt, saturating.
  uint32_t ns = sinceBeatMs_;
  if (dt > 0xFFFFFFFFu - ns) ns = 0xFFFFFFFFu;
  else ns += dt;
  sinceBeatMs_ = ns;

  bool beat = (bassPeak >= BEAT_MIN) &&
              ((float)bassPeak > beatAvg_ * effBeatRatio(cfg_)) &&
              (!hasBeat_ || sinceBeatMs_ >= BEAT_GAP_MS);
  beatNow_ = beat;

  float a = (float)dt / (float)BEAT_AVG_MS;
  if (a > 1.0f) a = 1.0f;
  beatAvg_ += ((float)bassPeak - beatAvg_) * a;

  float adv = (float)(effComet(cfg_) * (int32_t)dt) / 1000.0f;
  for (int i = 0; i < MAX_COMETS; ++i) {
    if (!comets_[i].alive) continue;
    comets_[i].pos += adv;
    if (comets_[i].pos - 3.0f > (float)(NUM_LEDS - 1)) comets_[i].alive = false;
  }

  if (beat) {
    hasBeat_ = true;
    sinceBeatMs_ = 0;
    int slot = -1;
    for (int i = 0; i < MAX_COMETS; ++i) {
      if (!comets_[i].alive) { slot = i; break; }
    }
    if (slot < 0) {
      slot = 0;
      for (int i = 1; i < MAX_COMETS; ++i) {
        if (comets_[i].pos > comets_[slot].pos) slot = i;
      }
    }
    comets_[slot].alive = true;
    comets_[slot].pos = 0.0f;
    comets_[slot].hue = nextRandomByte();
  }
}

// M2: each band rises at once and falls like the level (R12).
void Renderer::updateBands(uint32_t dt, const uint8_t bands[NUM_LEDS]) {
  int32_t fall = effFall(cfg_) * 256 * (int32_t)dt / 1000;
  for (int i = 0; i < NUM_LEDS; ++i) {
    int32_t t = (int32_t)bands[i] * LEVEL_MAX / 255;
    int32_t nl = (int32_t)bandLevel_[i] - fall;
    bandLevel_[i] = (int)(nl < t ? t : nl);
  }
}

// M4 (after updateComet, which finds the beat) and the drift of M6.
void Renderer::updatePulse(uint32_t dt) {
  if (beatNow_) {
    pulse_ = LEVEL_MAX;
    hueStep_ = (uint8_t)(hueStep_ + 43);
  } else {
    int32_t p = (int32_t)pulse_ - (int32_t)LEVEL_MAX * (int32_t)dt / (int32_t)PULSE_MS;
    pulse_ = p < 0 ? 0 : (int)p;
  }
  driftMs_ = (driftMs_ + dt) % 12800u;
}

// SPEC-V3 H9 (after updateComet, which finds the beat)
void Renderer::updateFlash(uint32_t dt) {
  if (beatNow_) flashMs_ = BEAT_FLASH_MS;
  else flashMs_ = flashMs_ > dt ? flashMs_ - dt : 0;
}

// SPEC-V3 Z1: time without music, saturating
void Renderer::updateQuiet(uint32_t dt, bool idle) {
  if (!idle) quietMs_ = 0;
  else quietMs_ = dt > 0xFFFFFFFFu - quietMs_ ? 0xFFFFFFFFu : quietMs_ + dt;
}

// SPEC-V3 Z2
uint8_t Renderer::dimScale() const {
  const uint32_t after = (uint32_t)cfg_.dimAfterMin * 60000u;
  if (after == 0 || quietMs_ <= after) return 255;
  uint32_t u = quietMs_ - after;
  if (u > DIM_FADE_MS) u = DIM_FADE_MS;
  return (uint8_t)(255u - (255u - cfg_.dimLevel) * u / DIM_FADE_MS);
}

// SPEC-V3 H4: every wheel() of the pictures that take a palette goes through here.
Rgb Renderer::hueColor(uint8_t pos) const {
  const int n = effStops(cfg_);
  return n == 0 ? wheel(pos) : paletteLoop(cfg_.palette, n, pos);
}

// E4's C(k), or the stops in turn; a single colour alternates with black.
Rgb Renderer::wipeColor(uint64_t k) const {
  const int n = effStops(cfg_);
  if (n == 0) return wheel((uint8_t)((85u * (uint32_t)(k % 256u) + 21u) % 256u));
  Rgb black = { 0, 0, 0 };
  if (n == 1 && k % 2u == 1u) return black;
  Rgb c = cfg_.palette[k % (uint32_t)n];
  return blendLimited(c, c, 0, 1);
}

// SPEC-IDLE D8 with E3..E9: t = idleMs.
void Renderer::drawIdle(int anim, Rgb out[NUM_LEDS]) const {
  const uint64_t t = idleMs_;
  fillOff(out);
  switch (anim) {
    case IDLE_RAINBOW:
      for (int i = 0; i < NUM_LEDS; ++i) out[i] = hueColor((uint8_t)((t / 16u + (uint64_t)i * 32u) & 255u));
      break;
    case IDLE_THEATER: {
      int step = (int)((t / 150u) % 3u);
      Rgb c = hueColor((uint8_t)((t / 64u) & 255u));
      for (int i = 0; i < NUM_LEDS; ++i) if ((i + step) % 3 == 0) out[i] = c;
      break;
    }
    case IDLE_WIPE: {  // E4
      uint64_t q = t / 150u;
      uint64_t k = q / 8u;
      int n = (int)(q % 8u) + 1;
      Rgb cur = wipeColor(k);
      for (int i = 0; i < NUM_LEDS; ++i) {
        if (i < n) out[i] = cur;
        else if (k > 0) out[i] = wipeColor(k - 1u);
      }
      break;
    }
    case IDLE_LARSON: {  // E5
      uint32_t p = (uint32_t)(t % 1600u);
      uint32_t d = p < 1600u - p ? p : 1600u - p;
      int head = (int)((7u * d + 400u) / 800u);
      int dir = p <= 800u ? 1 : -1;
      Rgb c = hueColor((uint8_t)((t / 40u) & 255u));
      out[head] = c;
      int a = head - dir, b = head - 2 * dir;
      if (a >= 0 && a < NUM_LEDS) out[a] = scaleFrac(c, 1, 4);
      if (b >= 0 && b < NUM_LEDS) out[b] = scaleFrac(c, 1, 16);
      break;
    }
    case IDLE_TWINKLE:  // E6
      for (int i = 0; i < NUM_LEDS; ++i) {
        if (!twinkles_[i].active) continue;
        uint64_t age = t - twinkles_[i].start;
        if (age < 300u) out[i] = scaleFrac(hueColor(twinkles_[i].hue), (uint32_t)age, 300);
        else if (age < 900u) out[i] = scaleFrac(hueColor(twinkles_[i].hue), (uint32_t)(900u - age), 600);
      }
      break;
    case IDLE_FIRE:  // E7
      for (int i = 0; i < NUM_LEDS; ++i) {
        uint32_t h = heat_[i];
        Rgb c = { (uint8_t)h, (uint8_t)(h * h / 512u), 0 };
        const int n = effStops(cfg_);
        if (n > 0) c = scaleFrac(paletteLine(cfg_.palette, n, (uint8_t)((h - 64u) * 255u / 191u)), h, 255);
        out[i] = c;
      }
      limitPixels(out);
      break;
    case IDLE_BREATHE: {  // E8
      uint32_t p = (uint32_t)(t % 3000u);
      uint32_t d = p < 3000u - p ? p : 3000u - p;
      uint32_t k = 16u + (239u * d + 750u) / 1500u;
      Rgb c = hueColor((uint8_t)((t / 64u) & 255u));
      for (int i = 0; i < NUM_LEDS; ++i) out[i] = scaleFrac(c, k, 255);
      break;
    }
    default:  // IDLE_COMETS, E9
      for (int ci = 0; ci < MAX_COMETS; ++ci) {
        if (!idleComets_[ci].alive) continue;
        uint64_t age = t - idleComets_[ci].born;
        int64_t head = (int64_t)(age / 100u);
        for (int j = 0; j < 4; ++j) {
          int64_t idx = head - j;
          if (idx < 0 || idx >= NUM_LEDS) continue;
          Rgb sc = scaleFrac(hueColor(idleComets_[ci].hue), 1, 1u << j);
          Rgb &o = out[idx];
          if (sc.r > o.r) o.r = sc.r;
          if (sc.g > o.g) o.g = sc.g;
          if (sc.b > o.b) o.b = sc.b;
        }
      }
      limitPixels(out);
      break;
  }
  // D9: the idle brightness, before C2's global brightness
  uint32_t ib = cfg_.idleBrightness;
  if (ib != 255u) {
    for (int i = 0; i < NUM_LEDS; ++i) out[i] = scaleFrac(out[i], ib, 255);
  }
  // SPEC-V3 Z3
  const uint32_t dim = dimScale();
  if (dim != 255u) {
    for (int i = 0; i < NUM_LEDS; ++i) out[i] = scaleFrac(out[i], dim, 255);
  }
}

// D5.3: the link flash
void Renderer::drawLink(Rgb out[NUM_LEDS]) const {
  Rgb up = { 0, 90, 90 };
  Rgb down = { 0, 0, 120 };
  for (int i = 0; i < NUM_LEDS; ++i) out[i] = linkEvent_ == EVENT_LINK_UP ? up : down;
}

void Renderer::drawMuted(Rgb out[NUM_LEDS]) const {
  fillOff(out);
  Rgb c = { 40, 0, 0 };
  out[0] = c;
}

// SPEC-PADS PF8
void Renderer::drawForget(uint32_t nowMs, Rgb out[NUM_LEDS]) const {
  const Rgb red = { 160, 0, 0 }, dim = { 40, 40, 40 }, white = { 85, 85, 85 }, amber = { 120, 60, 0 };
  const uint32_t e = nowMs - forgetStart_;
  int n = NUM_LEDS;
  if (forget_ == FORGET_HOLDING) {
    n = e < FORGET_HOLD_MS ? NUM_LEDS - (int)(NUM_LEDS * e / FORGET_HOLD_MS) : 1;
  } else if ((forget_ == FORGET_DONE || forget_ == FORGET_REFUSED) && e % 400u >= 200u) {
    n = 0;
  }
  const Rgb c = forget_ == FORGET_RUNNING ? dim : forget_ == FORGET_DONE ? white : forget_ == FORGET_CANCELLED ? amber : red;
  fillOff(out);
  for (int i = 0; i < n; ++i) out[i] = c;
}

// C4 step 0a: the bonded overlay.
void Renderer::drawBonded(Rgb out[NUM_LEDS]) const {
  Rgb c = { 0, 120, 0 };
  for (int i = 0; i < NUM_LEDS; ++i) out[i] = c;
}

// C4 step 0b: the pairing picture.
void Renderer::drawPairing(Rgb out[NUM_LEDS]) const {
  int32_t phase = (int32_t)pairingPhase_;
  int32_t d = phase <= 500 ? phase : 1000 - phase;
  int32_t k = 10 + (d * 110 + 250) / 500;
  if (k < 0) k = 0;
  if (k > 255) k = 255;
  Rgb c = { 0, 0, (uint8_t)k };
  for (int i = 0; i < NUM_LEDS; ++i) out[i] = c;
}

// C2: brightness is applied to the finished frame.
void Renderer::applyBrightness(Rgb out[NUM_LEDS]) const {
  int32_t b = (int32_t)cfg_.brightness;
  if (b == 255) return;
  if (b < 0) b = 0;
  for (int i = 0; i < NUM_LEDS; ++i) {
    out[i].r = (uint8_t)((int32_t)out[i].r * b / 255);
    out[i].g = (uint8_t)((int32_t)out[i].g * b / 255);
    out[i].b = (uint8_t)((int32_t)out[i].b * b / 255);
  }
}

void Renderer::drawOverlay(const Inputs &in, Rgb out[NUM_LEDS]) const {
  if (overlayEvent_ == EVENT_MODE) {
    fillOff(out);
    Rgb c = { 120, 0, 120 };
    int last = (int)mode_;
    for (int i = 0; i <= last && i < NUM_LEDS; ++i) out[i] = c;
    return;
  }
  if (overlayEvent_ == EVENT_SLEEP_ON || overlayEvent_ == EVENT_SLEEP_OFF) {
    fillOff(out);
    const int gone = (int)(8u * (uint32_t)(in.nowMs - overlayStart_) / OVERLAY_MS);  // 0..7 while it shows
    const int n = overlayEvent_ == EVENT_SLEEP_ON ? NUM_LEDS - gone : 1 + gone;
    Rgb c = { 120, 60, 0 };
    for (int i = 0; i < n && i < NUM_LEDS; ++i) out[i] = c;
    return;
  }
  // EVENT_VOLUME and EVENT_MUTE
  fillOff(out);
  if (in.muted) {
    Rgb c = { 120, 0, 0 };
    out[0] = c;
    return;
  }
  // A11: volume above 127 is treated as 127.
  int32_t vol = (int32_t)in.volume;
  if (vol > 127) vol = 127;
  int32_t v = vol * (int32_t)LEVEL_MAX / 127;
  int n = (int)(v / 256);
  int f = (int)(v % 256);
  Rgb bar = { 70, 70, 70 };
  for (int i = 0; i < n && i < NUM_LEDS; ++i) out[i] = bar;
  if (n < NUM_LEDS) out[n] = scaleRgb(bar, f);
}

void Renderer::drawGradient(Rgb out[NUM_LEDS]) const {
  fillOff(out);
  int n = level_ / 256;
  int f = level_ % 256;
  const int stops = effStops(cfg_);
  for (int i = 0; i < NUM_LEDS && i <= n; ++i) {
    int r = i * 255 / 7;
    Rgb c = { (uint8_t)r, (uint8_t)(255 - r), 0 };
    if (stops > 0) c = paletteLine(cfg_.palette, stops, (uint8_t)r);
    out[i] = i < n ? c : scaleRgb(c, f);
  }
  int top = level_ > 0 ? (level_ - 1) / 256 : -1;
  if (peakK_ > top && peakK_ >= 0 && peakK_ < NUM_LEDS) {
    Rgb c = { 85, 85, 85 };
    out[peakK_] = c;
  }
}

void Renderer::drawClassic(Rgb out[NUM_LEDS]) const {
  fillOff(out);
  int n = (level_ + 128) / 256;
  const Rgb c = hueColor(classicHue_);
  for (int i = 0; i < n && i < NUM_LEDS; ++i) out[i] = c;
}

void Renderer::drawRainbow(Rgb out[NUM_LEDS]) const {
  int32_t b = (int32_t)level_ * 255 / (int32_t)LEVEL_MAX;
  int hb = (int)hueBase_;
  for (int i = 0; i < NUM_LEDS; ++i) {
    Rgb c = hueColor((uint8_t)((hb + i * 32) & 255));
    out[i] = scaleRgb(c, (int)b);
  }
}

void Renderer::drawComet(Rgb out[NUM_LEDS]) const {
  fillOff(out);
  for (int ci = 0; ci < MAX_COMETS; ++ci) {
    if (!comets_[ci].alive) continue;
    int base = (int)floorf(comets_[ci].pos);
    const Rgb c = hueColor(comets_[ci].hue);
    for (int k = 0; k < 4; ++k) {
      int idx = base - k;
      if (idx < 0 || idx >= NUM_LEDS) continue;
      Rgb s = scaleRgb(c, 256 >> k);
      if (s.r > out[idx].r) out[idx].r = s.r;
      if (s.g > out[idx].g) out[idx].g = s.g;
      if (s.b > out[idx].b) out[idx].b = s.b;
    }
  }
  // A5: scale down pixels over the limit with integers.
  for (int i = 0; i < NUM_LEDS; ++i) {
    int32_t sum = (int32_t)out[i].r + out[i].g + out[i].b;
    if (sum > MAX_PIXEL_SUM) {
      out[i].r = (uint8_t)((int32_t)out[i].r * 255 / sum);
      out[i].g = (uint8_t)((int32_t)out[i].g * 255 / sum);
      out[i].b = (uint8_t)((int32_t)out[i].b * 255 / sum);
    }
  }
}

// M3
void Renderer::drawSpectrum(Rgb out[NUM_LEDS]) const {
  const int stops = effStops(cfg_);
  for (int i = 0; i < NUM_LEDS; ++i) {
    int32_t f = bandLevel_[i] / 8;
    int32_t w = f > 192 ? f - 192 : 0;
    Rgb c = stops > 0 ? paletteLine(cfg_.palette, stops, (uint8_t)(i * 255 / 7)) : wheel((uint8_t)(24 * i));
    c.r = (uint8_t)(((int32_t)c.r * (128 - w) + 85 * w) / 128);
    c.g = (uint8_t)(((int32_t)c.g * (128 - w) + 85 * w) / 128);
    c.b = (uint8_t)(((int32_t)c.b * (128 - w) + 85 * w) / 128);
    out[i] = scaleRgb(c, (int)(f * f / 256));
  }
}

// M5
void Renderer::drawPulse(Rgb out[NUM_LEDS]) const {
  int32_t e = maxInt(pulse_, maxInt(bandLevel_[0], bandLevel_[1]) / 2);
  int32_t treble = maxInt(bandLevel_[5], maxInt(bandLevel_[6], bandLevel_[7]));
  int32_t k = 12 + 244 * (e * e / LEVEL_MAX) / LEVEL_MAX;
  Rgb c = scaleRgb(hueColor((uint8_t)((hueStep_ + treble * 32 / LEVEL_MAX) & 255)), (int)k);
  for (int i = 0; i < NUM_LEDS; ++i) out[i] = c;
}

// M6
void Renderer::drawMirror(Rgb out[NUM_LEDS]) const {
  int32_t h = maxInt(bandLevel_[0], maxInt(bandLevel_[1], bandLevel_[2])) / 2;
  int32_t tint = maxInt(bandLevel_[3], bandLevel_[4]) * 40 / LEVEL_MAX;
  int32_t s = maxInt(bandLevel_[6], bandLevel_[7]);
  int32_t drift = (int32_t)(driftMs_ / 50u);
  for (int j = 0; j < NUM_LEDS / 2; ++j) {
    int32_t cover = h - 256 * j;
    if (cover > 256) cover = 256;
    Rgb c;
    if (cover > 0) {
      c = scaleRgb(hueColor((uint8_t)((drift + j * 20 + tint) & 255)), (int)cover);
    } else {
      c.r = (uint8_t)(32 * s / LEVEL_MAX);
      c.g = (uint8_t)(32 * s / LEVEL_MAX);
      c.b = (uint8_t)(48 * s / LEVEL_MAX);
    }
    out[NUM_LEDS / 2 - 1 - j] = c;
    out[NUM_LEDS / 2 + j] = c;
  }
}

// SPEC-V3 H9, H10: white on the beat, fading into the mode's own picture.
void Renderer::drawFlash(Rgb out[NUM_LEDS]) const {
  if (cfg_.beatFlash == 0 || flashMs_ == 0 || mode_ == MODE_COMET || mode_ == MODE_PULSE) return;
  const uint32_t keep = BEAT_FLASH_MS - flashMs_;
  for (int i = mode_ == MODE_MIRROR ? 0 : NUM_LEDS - 1; i < NUM_LEDS; i += NUM_LEDS - 1) {
    out[i].r = (uint8_t)((out[i].r * keep + 85u * flashMs_) / BEAT_FLASH_MS);
    out[i].g = (uint8_t)((out[i].g * keep + 85u * flashMs_) / BEAT_FLASH_MS);
    out[i].b = (uint8_t)((out[i].b * keep + 85u * flashMs_) / BEAT_FLASH_MS);
  }
}

void Renderer::render(const Inputs &in, Rgb out[NUM_LEDS]) {
  uint32_t dt;
  if (!hasLast_) {
    dt = 0;
    hasLast_ = true;
  } else {
    dt = in.nowMs - lastNow_;
  }
  lastNow_ = in.nowMs;
  if (dt > 1000u) dt = 1000u;

  // E11: the first render only records the link; each later change starts a flash.
  if (!hasConnected_) {
    hasConnected_ = true;
  } else if (in.connected != lastConnected_) {
    hasLink_ = true;
    linkEvent_ = in.connected ? EVENT_LINK_UP : EVENT_LINK_DOWN;
    linkStart_ = in.nowMs;
  }
  lastConnected_ = in.connected;

  updateLevel(dt, in.peak);
  updatePeakHold(dt);
  updateClassic(dt);
  updateRainbow(dt);
  updateComet(dt, in.bassPeak);
  updateBands(dt, in.bands);
  updatePulse(dt);
  updatePairing(dt);
  updateIdle(dt);
  updateFlash(dt);
  const bool idle = !in.connected || !in.playing;
  updateQuiet(dt, idle);

  // A12/B9: once an expired overlay has been observed, clear it.
  if (hasOverlay_ && (uint32_t)(in.nowMs - overlayStart_) >= OVERLAY_MS) {
    hasOverlay_ = false;
  }
  // E11: the same for the link flash, shown or not.
  if (hasLink_ && (uint32_t)(in.nowMs - linkStart_) >= LINK_FLASH_MS) {
    hasLink_ = false;
  }

  if (forget_ > FORGET_RUNNING && (uint32_t)(in.nowMs - forgetStart_) >= FORGET_SHOW_MS) forget_ = FORGET_OFF;

  // D5 precedence (replaces R8/C4)
  const bool overlay = overlayActive(in.nowMs);
  enum { B_FORGET, B_BONDED, B_PAIRING, B_LINK, B_OVERLAY, B_MUTED, B_IDLE, B_MUSIC } branch;
  if (forgetShown()) branch = B_FORGET;
  else if (overlay && overlayEvent_ == EVENT_BONDED) branch = B_BONDED;
  else if (pairingOpen_) branch = B_PAIRING;
  else if (hasLink_) branch = B_LINK;
  else if (overlay) branch = B_OVERLAY;
  else if (in.connected && in.muted) branch = B_MUTED;
  else if (idle) branch = B_IDLE;
  else branch = B_MUSIC;

  // E10: cycling time counts only while the idle picture is shown.
  const int sel = effIdle(cfg_);
  if (sel == IDLE_CYCLE) {
    if (branch == B_IDLE) cycleMs_ += dt;
    shownIdle_ = (int)((cycleMs_ / effCycleMs(cfg_)) % (uint64_t)IDLE_COUNT);
  } else {
    shownIdle_ = sel;
  }

  switch (branch) {
    case B_FORGET: drawForget(in.nowMs, out); break;
    case B_BONDED: drawBonded(out); break;
    case B_PAIRING: drawPairing(out); break;
    case B_LINK: drawLink(out); break;
    case B_OVERLAY: drawOverlay(in, out); break;
    case B_MUTED: drawMuted(out); break;
    case B_IDLE: drawIdle(shownIdle_, out); break;
    default:
      switch (mode_) {
        case MODE_GRADIENT: drawGradient(out); break;
        case MODE_CLASSIC: drawClassic(out); break;
        case MODE_RAINBOW: drawRainbow(out); break;
        case MODE_COMET: drawComet(out); break;
        case MODE_SPECTRUM: drawSpectrum(out); break;
        case MODE_PULSE: drawPulse(out); break;
        default: drawMirror(out); break;
      }
      drawFlash(out);
  }
  applyBrightness(out);
}

}  // namespace ledfx
