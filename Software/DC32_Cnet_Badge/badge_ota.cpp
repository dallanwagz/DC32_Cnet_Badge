#include "badge_ota.h"
#include <string.h>

namespace ota {

// ---------------------------------------------------------------------------------------------------------------
// SHA-256 (FIPS 180-4)
// ---------------------------------------------------------------------------------------------------------------

namespace {

const uint32_t K[64] = {
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

inline uint32_t getU32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

inline void putU32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

}  // namespace

Sha256::Sha256() { reset(); }

void Sha256::reset() {
  static const uint32_t H0[8] = {
    0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
  };
  memcpy(h_, H0, sizeof(h_));
  bufLen_ = 0;
  total_ = 0;
}

void Sha256::block(const uint8_t *p) {
  uint32_t w[64];
  for (int i = 0; i < 16; ++i) {
    w[i] = ((uint32_t)p[4 * i] << 24) | ((uint32_t)p[4 * i + 1] << 16) | ((uint32_t)p[4 * i + 2] << 8) |
           (uint32_t)p[4 * i + 3];
  }
  for (int i = 16; i < 64; ++i) {
    uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
  for (int i = 0; i < 64; ++i) {
    uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
    uint32_t ch = (e & f) ^ (~e & g);
    uint32_t t1 = h + S1 + ch + K[i] + w[i];
    uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t t2 = S0 + maj;
    h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
}

void Sha256::update(const uint8_t *data, size_t len) {
  total_ += len;
  while (len > 0) {
    size_t take = 64 - bufLen_;
    if (take > len) take = len;
    memcpy(buf_ + bufLen_, data, take);
    bufLen_ += take;
    data += take;
    len -= take;
    if (bufLen_ == 64) {
      block(buf_);
      bufLen_ = 0;
    }
  }
}

void Sha256::finish(uint8_t out[32]) {
  uint64_t bits = total_ * 8u;
  uint8_t pad = 0x80;
  update(&pad, 1);
  uint8_t zero = 0;
  while (bufLen_ != 56) update(&zero, 1);
  uint8_t len[8];
  for (int i = 0; i < 8; ++i) len[i] = (uint8_t)(bits >> (56 - 8 * i));
  update(len, 8);
  for (int i = 0; i < 8; ++i) {
    out[4 * i] = (uint8_t)(h_[i] >> 24);
    out[4 * i + 1] = (uint8_t)(h_[i] >> 16);
    out[4 * i + 2] = (uint8_t)(h_[i] >> 8);
    out[4 * i + 3] = (uint8_t)h_[i];
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Encoders
// ---------------------------------------------------------------------------------------------------------------

void encodeStatus(const Status &s, uint8_t out[STATUS_LEN]) {
  out[0] = s.state;
  out[1] = s.error;
  putU32(out + 2, s.received);
}

void encodeInfo(uint8_t protoVersion, uint32_t build, uint8_t slot, uint8_t imageState, uint8_t otaState,
                const char *version, uint8_t out[INFO_LEN]) {
  memset(out, 0, INFO_LEN);
  out[0] = protoVersion;
  putU32(out + 1, build);
  out[5] = slot;
  out[6] = imageState;
  out[7] = otaState;
  if (version) {
    size_t n = strlen(version);
    if (n > INFO_LEN - 8) n = INFO_LEN - 8;
    memcpy(out + 8, version, n);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Updater
// ---------------------------------------------------------------------------------------------------------------

Updater::Updater(OtaFlash &flash)
    : flash_(flash), state_(IDLE), error_(E_NONE), size_(0), received_(0), handleLive_(false), hasOwner_(false),
      lastTraffic_(0), doneAt_(0), confirmed_(false), notify_(false), chunksSinceNotify_(0),
      hasRejection_(false), rejectedError_(E_NONE) {
  memset(expect_, 0, sizeof(expect_));
  owner_.connId = 0;
  owner_.generation = 0;
  owner_.encrypted = false;
  rejectedLink_ = owner_;
}

bool Updater::sameLink(const Link &a, const Link &b) const {
  return a.connId == b.connId && a.generation == b.generation;
}

bool Updater::owner(const Link &link) const { return hasOwner_ && sameLink(owner_, link); }

bool Updater::active() const { return state_ == PREPARING || state_ == RECEIVING || state_ == VERIFYING; }

Status Updater::status() const {
  Status s;
  s.state = (uint8_t)state_;
  s.error = (uint8_t)error_;
  s.received = received_;
  return s;
}

bool Updater::restartDue(uint32_t nowMs) const {
  return state_ == DONE && (uint32_t)(nowMs - doneAt_) >= RESTART_DELAY_MS;
}

bool Updater::confirmed() const { return confirmed_; }

uint32_t Updater::size() const { return size_; }

bool Updater::takeNotify() {
  bool n = notify_;
  notify_ = false;
  return n;
}

bool Updater::takeRejection(Link &who, Error &error) {
  if (!hasRejection_) return false;
  hasRejection_ = false;
  who = rejectedLink_;
  error = rejectedError_;
  return true;
}

// An uncommitted transfer ends in ERROR (G3..G6).
void Updater::fail(Error e) {
  if (handleLive_) flash_.abort();
  handleLive_ = false;
  hasOwner_ = false;
  state_ = ERROR;
  error_ = e;
  notify_ = true;
}

// Owner ABORT or disconnect before the commit (G5).
void Updater::cancel() {
  if (handleLive_) flash_.abort();
  handleLive_ = false;
  hasOwner_ = false;
  state_ = IDLE;
  error_ = E_NONE;
  received_ = 0;
  notify_ = true;
}

void Updater::control(const Link &link, const uint8_t *data, size_t len, bool playing, uint32_t nowMs) {
  uint8_t cmd = (data != NULL && len > 0) ? data[0] : 0;

  // G8: CONFIRM is accepted from any encrypted link, in any state.
  if (cmd == CMD_CONFIRM && len == 1) {
    if (link.encrypted) confirmed_ = true;
    return;
  }

  // G5: after the commit nothing changes until the restart.
  if (state_ == DONE) {
    error_ = E_STATE;
    notify_ = true;
    return;
  }

  // G4: while a transfer is active only its owner may act.
  if (active() && !owner(link)) {
    hasRejection_ = true;
    rejectedLink_ = link;
    rejectedError_ = E_BUSY;
    return;
  }

  if (active()) {
    // The owner.
    if (cmd == CMD_ABORT && len == 1) {
      cancel();
    } else if (cmd == CMD_END && len == 1) {
      if (state_ != RECEIVING) fail(E_STATE);
      else if (received_ != size_) fail(E_SIZE);
      else {
        state_ = VERIFYING;
        notify_ = true;
      }
    } else {
      // A second BEGIN, an unknown command or a wrong length: state unchanged (T2).
      hasRejection_ = true;
      rejectedLink_ = link;
      rejectedError_ = cmd == CMD_BEGIN && len == 41 ? E_STATE : E_BAD_COMMAND;
    }
    return;
  }

  // No active transfer (IDLE or ERROR).
  if (cmd == CMD_ABORT && len == 1) {
    // A no-op in IDLE; clears ERROR (G3).
    state_ = IDLE;
    error_ = E_NONE;
    received_ = 0;
    notify_ = true;
    return;
  }
  Error refuse = E_NONE;
  if (cmd == CMD_END && len == 1) {
    refuse = E_STATE;
  } else if (cmd != CMD_BEGIN || len != 41) {
    refuse = E_BAD_COMMAND;
  } else if (!link.encrypted) {
    refuse = E_NOT_ENCRYPTED;
  } else if (playing) {
    refuse = E_PLAYING;
  } else {
    uint32_t size = getU32(data + 1);
    if (size == 0 || size > SLOT_SIZE) refuse = E_SIZE;
    else if (!flash_.runningImageValid()) refuse = E_NOT_READY;
  }
  if (refuse != E_NONE) {
    // G3: ERROR keeps its code until ABORT or an admitted BEGIN; only a refused BEGIN replaces it.
    if (state_ == ERROR && cmd != CMD_BEGIN) return;
    state_ = ERROR;
    error_ = refuse;
    notify_ = true;
    return;
  }

  // Admitted (G3): the OTA task erases in tick().
  size_ = getU32(data + 1);
  memcpy(expect_, data + 5, 32);
  received_ = 0;
  sha_.reset();
  hasOwner_ = true;
  owner_ = link;
  lastTraffic_ = nowMs;
  chunksSinceNotify_ = 0;
  state_ = PREPARING;
  error_ = E_NONE;
  notify_ = true;
}

void Updater::data(const Link &link, const uint8_t *data, size_t len, uint32_t nowMs) {
  if (state_ == DONE) {
    error_ = E_STATE;
    notify_ = true;
    return;
  }
  if (active() && !owner(link)) {
    hasRejection_ = true;
    rejectedLink_ = link;
    rejectedError_ = E_BUSY;
    return;
  }
  if (!active()) {
    if (state_ == ERROR) return;   // G3: keep the code
    state_ = ERROR;
    error_ = E_STATE;
    notify_ = true;
    return;
  }
  if (state_ != RECEIVING) {
    fail(E_STATE);
    return;
  }
  if (data == NULL || len < 5 || len - 4 > MAX_PAYLOAD) {
    fail(E_SIZE);
    return;
  }
  uint32_t offset = getU32(data);
  size_t payload = len - 4;
  if (offset != received_) {
    fail(E_OFFSET);
    return;
  }
  if (payload > (size_t)(size_ - received_)) {
    fail(E_SIZE);
    return;
  }
  if (flash_.write(data + 4, payload) != 0) {
    fail(E_FLASH);
    return;
  }
  sha_.update(data + 4, payload);
  received_ += (uint32_t)payload;
  lastTraffic_ = nowMs;
  // Notify every NOTIFY_EVERY_CHUNKS chunks, and always when the last byte has arrived, so the client is never
  // left waiting on a partial group at the end of the image.
  if (++chunksSinceNotify_ >= NOTIFY_EVERY_CHUNKS || received_ == size_) {
    chunksSinceNotify_ = 0;
    notify_ = true;
  }
}

void Updater::overflow(const Link &link) {
  if (active() && owner(link)) fail(E_OVERFLOW);
}

void Updater::linkDropped(const Link &link) {
  if (active() && owner(link)) cancel();
}

void Updater::tick(bool playing, uint32_t nowMs, bool calling) {
  if (!active()) return;
  if (playing) {
    fail(E_PLAYING);
    return;
  }
  if (state_ == PREPARING) {
    if (calling && (uint32_t)(nowMs - lastTraffic_) < HOLD_LIMIT_MS) return;  // lastTraffic_: the BEGIN
    if (flash_.begin(size_) != 0) {
      fail(E_FLASH);
      return;
    }
    handleLive_ = true;
    state_ = RECEIVING;
    lastTraffic_ = nowMs;
    notify_ = true;
    return;
  }
  if (state_ == RECEIVING) {
    if ((uint32_t)(nowMs - lastTraffic_) >= RECEIVE_TIMEOUT_MS) fail(E_TIMEOUT);
    return;
  }
  // VERIFYING (G5): transfer hash, image validation, read-back hash, then the commit.
  uint8_t got[32];
  sha_.finish(got);
  sha_.reset();
  if (memcmp(got, expect_, 32) != 0) {
    fail(E_HASH);
    return;
  }
  int r = flash_.end();
  handleLive_ = false;   // esp_ota_end consumes the handle even on failure
  if (r == 1) {
    fail(E_IMAGE);
    return;
  }
  if (r != 0) {
    fail(E_FLASH);
    return;
  }
  Sha256 back;
  uint8_t buf[1024];
  for (uint32_t off = 0; off < size_;) {
    uint32_t n = size_ - off < sizeof(buf) ? size_ - off : (uint32_t)sizeof(buf);
    if (flash_.readBack(off, buf, n) != 0) {
      fail(E_FLASH);
      return;
    }
    back.update(buf, n);
    off += n;
  }
  back.finish(got);
  if (memcmp(got, expect_, 32) != 0) {
    fail(E_HASH);
    return;
  }
  if (flash_.setBootPartition() != 0) {
    fail(E_FLASH);
    return;
  }
  state_ = DONE;
  hasOwner_ = false;
  doneAt_ = nowMs;
  notify_ = true;
}

const char *trialName(Trial t) {
  static const char *const NAMES[NUM_TRIALS] = { "plain", "still lights", "no modem sleep", "no advertising", "slow",
    "early parameters", "+9 dBm", "no request", "settled", "erase waits", "erased ahead",
    "always collide" };
  return t >= PLAIN && t < NUM_TRIALS ? NAMES[t] : "?";
}

bool linkIsReady(uint16_t interval, uint16_t latency, uint16_t timeout) {
  return interval >= LINK_MIN_INTERVAL && interval <= LINK_MAX_INTERVAL && latency == 0 && timeout == LINK_TIMEOUT;
}

bool waitsForLink(bool ready, uint32_t readyAtMs, uint32_t begunAtMs, uint32_t nowMs) {
  if ((uint32_t)(nowMs - begunAtMs) >= SETTLE_LIMIT_MS) return false;
  return !ready || (uint32_t)(nowMs - readyAtMs) < SETTLE_MS;
}

bool cutsTrial(uint32_t limitMs, uint32_t receivingSinceMs, uint32_t lastChunkMs, uint32_t nowMs) {
  if (limitMs == 0 || (uint32_t)(nowMs - receivingSinceMs) < limitMs) return false;
  const int32_t quiet = (int32_t)(nowMs - lastChunkMs);   // below 0: it came after the caller read the clock
  return quiet < (int32_t)FLOWING_MS;
}

Trial trialFor(uint32_t mask, uint32_t n) {
  Trial changed[NUM_TRIALS];
  uint32_t count = 0;
  for (int t = PLAIN; t < NUM_TRIALS; ++t) {
    if (mask & (1u << t)) changed[count++] = (Trial)t;
  }
  if (count == 0) return PLAIN;
  return changed[(n + n / count) % count];
}

uint32_t collidePauseMs(uint32_t n) {
  static const uint8_t PAUSES[4] = { 0, 5, 10, 20 };
  return PAUSES[n % 4];
}

int32_t sectorErasedBy(uint32_t offset, size_t len) {
  if (offset % FLASH_SECTOR == 0) return (int32_t)(offset / FLASH_SECTOR);
  const uint32_t after = (uint32_t)(offset + len) / FLASH_SECTOR;
  return after != offset / FLASH_SECTOR ? (int32_t)after : -1;
}

void SendWait::look(uint16_t freeInController, uint16_t freeInHost) {
  if (freeInController > mostController_) mostController_ = freeInController;
  if (freeInHost > mostHost_) mostHost_ = freeInHost;
  unsent_ = (uint32_t)(mostController_ - freeInController) + (uint32_t)(mostHost_ - freeInHost);
  if (unsent_ < lost_) lost_ = unsent_;
}

SendWait::Answer SendWait::answer(uint32_t waitedMs) {
  if (unsent_ <= lost_) return GO;
  if (waitedMs < SEND_WAIT_MS) return WAIT;
  lost_ = unsent_;
  return GIVE_UP;
}

void QuietWatch::begin(uint32_t nowMs) {
  lastMs_ = nowMs;
  steps_ = 0;
  longestMs_ = 0;
}

bool QuietWatch::look(uint32_t dataMs, uint32_t nowMs) {
  // A chunk that came after begin(), and after the last one seen
  if ((int32_t)(dataMs - lastMs_) > 0) {
    const uint32_t gap = dataMs - lastMs_;
    if (gap > longestMs_) longestMs_ = gap;
    lastMs_ = dataMs;
    steps_ = 0;
  }
  if ((int32_t)(nowMs - lastMs_) <= 0) return false;  // it arrived after the caller looked at the clock
  const uint32_t quiet = nowMs - lastMs_;
  if (quiet > longestMs_) longestMs_ = quiet;
  if (quiet / QUIET_STEP_MS <= steps_) return false;
  steps_ = quiet / QUIET_STEP_MS;
  return true;
}

}  // namespace ota
