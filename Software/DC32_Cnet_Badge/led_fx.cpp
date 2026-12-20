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

}  // namespace

Config defaultConfig() {
  Config c;
  c.brightness = 255;
  c.fallPxPerS = 25;
  c.peakHoldMs = 600;
  c.cometPxPerS = 20;
  c.beatRatioX10 = 15;
  c.classicColorMs = 1500;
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

Renderer::Renderer(uint32_t seed)
    : mode_(MODE_GRADIENT),
      cfg_(defaultConfig()),
      pairingOpen_(false),
      pairingPhase_(0),
      rng_(seed == 0u ? 1u : seed),
      lastNow_(0),
      hasLast_(false),
      scanPhase_(0),
      breathePhase_(0),
      level_(0),
      peakK_(-1),
      peakHoldK_(-1),
      peakHeld_(0),
      hasOverlay_(false),
      overlayEvent_(EVENT_VOLUME),
      overlayStart_(0),
      classicTimer_(0),
      classicHasColor_(false),
      hueBase_(0.0f),
      beatAvg_(0.0f),
      hasBeat_(false),
      sinceBeatMs_(0) {
  classicColor_.r = 0;
  classicColor_.g = 0;
  classicColor_.b = 0;
  for (int i = 0; i < MAX_COMETS; ++i) {
    comets_[i].pos = 0.0f;
    comets_[i].color = classicColor_;
    comets_[i].alive = false;
  }
}

void Renderer::setMode(int mode) {
  if (mode < 0 || mode >= MODE_COUNT) mode_ = MODE_GRADIENT;
  else mode_ = (Mode)mode;
}

Mode Renderer::mode() const { return mode_; }

// B5: the struct is stored verbatim; zero-as-1 applies where values are used.
void Renderer::setConfig(const Config &c) { cfg_ = c; }
Config Renderer::config() const { return cfg_; }

// C3: pairing is a plain flag, no time involved.
void Renderer::setPairing(bool open) { pairingOpen_ = open; }

void Renderer::nextMode(uint32_t nowMs) {
  mode_ = (Mode)(((int)mode_ + 1) % MODE_COUNT);
  notify(EVENT_MODE, nowMs);
}

void Renderer::prevMode(uint32_t nowMs) {
  mode_ = (Mode)(((int)mode_ + MODE_COUNT - 1) % MODE_COUNT);
  notify(EVENT_MODE, nowMs);
}

void Renderer::notify(Event event, uint32_t nowMs) {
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

void Renderer::updateScanner(uint32_t dt) {
  scanPhase_ = (scanPhase_ + dt) % SCAN_PERIOD_MS;
}

void Renderer::updateBreathe(uint32_t dt) {
  breathePhase_ = (breathePhase_ + dt) % BREATHE_PERIOD_MS;
}

// A3: the colour timer accumulates dt; picks happen in every state.
void Renderer::updateClassic(uint32_t dt) {
  if (!classicHasColor_) {
    classicColor_ = wheel(nextRandomByte());
    classicHasColor_ = true;
    classicTimer_ = 0;
    return;
  }
  classicTimer_ += dt;
  int32_t period = effClassicMs(cfg_);
  if (classicTimer_ >= (uint32_t)period) {
    // B6: at most one pick per render.
    classicTimer_ %= (uint32_t)period;
    classicColor_ = wheel(nextRandomByte());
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
    comets_[slot].color = wheel(nextRandomByte());
  }
}

void Renderer::drawScanner(Rgb out[NUM_LEDS]) const {
  fillOff(out);
  float x = (float)scanPhase_ / 1000.0f;
  float pos = x < 1.0f ? x * 7.0f : (2.0f - x) * 7.0f;
  int head = (int)(pos + 0.5f);
  Rgb bright = { 0, 0, 120 };
  Rgb dim = { 0, 0, 20 };
  if (head >= 0 && head < NUM_LEDS) out[head] = bright;
  if (head - 1 >= 0 && head - 1 < NUM_LEDS) out[head - 1] = dim;
  if (head + 1 >= 0 && head + 1 < NUM_LEDS) out[head + 1] = dim;
}

// A9: integer breathe.
void Renderer::drawBreathe(Rgb out[NUM_LEDS]) const {
  int32_t phase = (int32_t)breathePhase_;
  int32_t d = phase <= 2000 ? phase : 4000 - phase;
  int32_t k = (d * 60 + 1000) / 2000;
  if (k < 0) k = 0;
  if (k > 255) k = 255;
  Rgb c = { 0, (uint8_t)k, (uint8_t)k };
  for (int i = 0; i < NUM_LEDS; ++i) out[i] = c;
}

void Renderer::drawMuted(Rgb out[NUM_LEDS]) const {
  fillOff(out);
  Rgb c = { 40, 0, 0 };
  out[0] = c;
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
  for (int i = 0; i < NUM_LEDS; ++i) {
    if (i < n) {
      int r = i * 255 / 7;
      Rgb c = { (uint8_t)r, (uint8_t)(255 - r), 0 };
      out[i] = c;
    } else if (i == n && n < NUM_LEDS) {
      int r = i * 255 / 7;
      Rgb c = { (uint8_t)r, (uint8_t)(255 - r), 0 };
      out[i] = scaleRgb(c, f);
    }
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
  for (int i = 0; i < n && i < NUM_LEDS; ++i) out[i] = classicColor_;
}

void Renderer::drawRainbow(Rgb out[NUM_LEDS]) const {
  int32_t b = (int32_t)level_ * 255 / (int32_t)LEVEL_MAX;
  int hb = (int)hueBase_;
  for (int i = 0; i < NUM_LEDS; ++i) {
    Rgb c = wheel((uint8_t)((hb + i * 32) & 255));
    out[i] = scaleRgb(c, (int)b);
  }
}

void Renderer::drawComet(Rgb out[NUM_LEDS]) const {
  fillOff(out);
  for (int ci = 0; ci < MAX_COMETS; ++ci) {
    if (!comets_[ci].alive) continue;
    int base = (int)floorf(comets_[ci].pos);
    for (int k = 0; k < 4; ++k) {
      int idx = base - k;
      if (idx < 0 || idx >= NUM_LEDS) continue;
      Rgb s = scaleRgb(comets_[ci].color, 256 >> k);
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

  updateLevel(dt, in.peak);
  updatePeakHold(dt);
  updateScanner(dt);
  updateBreathe(dt);
  updateClassic(dt);
  updateRainbow(dt);
  updateComet(dt, in.bassPeak);
  updatePairing(dt);

  // A12/B9: once an expired overlay has been observed, clear it.
  if (hasOverlay_ && (uint32_t)(in.nowMs - overlayStart_) >= OVERLAY_MS) {
    hasOverlay_ = false;
  }

  const bool overlay = overlayActive(in.nowMs);
  if (overlay && overlayEvent_ == EVENT_BONDED) {
    drawBonded(out);
  } else if (pairingOpen_) {
    drawPairing(out);
  } else if (!in.connected) {
    drawScanner(out);
  } else if (overlay) {
    drawOverlay(in, out);
  } else if (in.muted) {
    drawMuted(out);
  } else if (!in.playing) {
    drawBreathe(out);
  } else {
    switch (mode_) {
      case MODE_GRADIENT: drawGradient(out); break;
      case MODE_CLASSIC: drawClassic(out); break;
      case MODE_RAINBOW: drawRainbow(out); break;
      default: drawComet(out); break;
    }
  }
  applyBrightness(out);
}

}  // namespace ledfx
