#pragma once
// Firmware update over BLE: the transfer state machine and SHA-256 (SPEC-OTA.md T, G).
// Pure C++11 (no Arduino or ESP-IDF includes), so it is tested on a computer; the sketch supplies the flash
// calls through OtaFlash and runs every Updater call from one OTA task (G2).
#include <stdint.h>
#include <stddef.h>

namespace ota {

const uint32_t SLOT_SIZE = 0x1E0000;     // min_spiffs app slot (F1)
const size_t MAX_PAYLOAD = 508;          // T3/G9
const size_t STATUS_LEN = 6;             // T4
const size_t INFO_LEN = 40;              // T1
const uint32_t RECEIVE_TIMEOUT_MS = 60000;  // G3
const uint32_t RESTART_DELAY_MS = 1500;     // G5
const uint32_t HOLD_LIMIT_MS = 16000;       // G16: longer than any call
const uint32_t NOTIFY_EVERY_CHUNKS = 4;     // G2
const uint32_t QUIET_STEP_MS = 1000;        // G19

enum State { IDLE = 0, RECEIVING = 1, VERIFYING = 2, DONE = 3, ERROR = 4, PREPARING = 5 };
enum Error {
  E_NONE = 0, E_BUSY = 1, E_PLAYING = 2, E_SIZE = 3, E_BAD_COMMAND = 4, E_OFFSET = 5, E_FLASH = 6, E_HASH = 7,
  E_IMAGE = 8, E_NOT_ENCRYPTED = 9, E_NOT_READY = 10, E_STATE = 11, E_TIMEOUT = 12, E_NOT_BONDED = 13,
  E_OVERFLOW = 14
};
enum Command { CMD_BEGIN = 0x10, CMD_END = 0x11, CMD_ABORT = 0x12, CMD_CONFIRM = 0x13 };

// What a trial build changes during one transfer (G21); the bit of variant v in the mask is 1 << v.
enum Trial { PLAIN = 0, STILL_LIGHTS = 1, NO_SLEEP = 2, NO_ADVERTISING = 3, SLOW = 4, EARLY_PARAMETERS = 5,
  STRONG = 6, NO_REQUEST = 7, SETTLED = 8, ERASE_WAITS = 9, ERASED_AHEAD = 10, COLLIDE = 11, NUM_TRIALS = 12 };
inline bool asksEarly(Trial t) { return t == EARLY_PARAMETERS || t == SETTLED; }
const uint32_t SLOW_CHUNK_MS = 75;
// The connection parameters a transfer wants (G15): 15 to 30 ms (units of 1.25 ms), no latency, 6 s (units of 10 ms)
const uint16_t LINK_MIN_INTERVAL = 12;
const uint16_t LINK_MAX_INTERVAL = 24;
const uint16_t LINK_TIMEOUT = 600;
bool linkIsReady(uint16_t interval, uint16_t latency, uint16_t timeout);
// EARLY_PARAMETERS: the badge keeps the client waiting after BEGIN until this long after the parameters took effect,
// but never longer than the limit.
const uint32_t SETTLE_MS = 500;
const uint32_t SETTLE_LIMIT_MS = 5000;
bool waitsForLink(bool ready, uint32_t readyAtMs, uint32_t begunAtMs, uint32_t nowMs);
// SETTLED: the data starts when the link is this old (H16: every early loss began before)
const uint32_t SETTLED_MS = 10000;
inline bool isYoung(uint32_t upAtMs, uint32_t nowMs) { return (uint32_t)(nowMs - upAtMs) < SETTLED_MS; }
// ERASED_AHEAD: what is erased before the data starts, and the pause between two sectors
const uint32_t FLASH_SECTOR = 4096;
const uint32_t AHEAD_BYTES = 48 * FLASH_SECTOR;
const uint32_t AHEAD_PAUSE_MS = 10;
// COLLIDE: the pause between the extra status and the n-th erase
uint32_t collidePauseMs(uint32_t n);
// A short trial is over: it had its time and chunks still arrive. A silence goes on until it ends by itself.
const uint32_t FLOWING_MS = 1000;
bool cutsTrial(uint32_t limitMs, uint32_t receivingSinceMs, uint32_t lastChunkMs, uint32_t nowMs);
const char *trialName(Trial t);
// The variant of the n-th transfer since the start. The variants of the mask take turns; every round begins one later, so that none always follows the same other one.
Trial trialFor(uint32_t mask, uint32_t n);

// The sector that esp_ota_write (OTA_WITH_SEQUENTIAL_WRITES) erases for this chunk, or -1. A chunk is shorter than a sector.
int32_t sectorErasedBy(uint32_t offset, size_t len);

// Before an erase: are packets of the badge still under way? (G22, proposed)
const uint32_t SEND_WAIT_MS = 300;
class SendWait {
public:
  enum Answer { WAIT, GO, GIVE_UP };
  SendWait() : mostController_(0), mostHost_(0), unsent_(0), lost_(0) {}
  // A new transfer. The host's number starts over: Bluedroid never gives back the place of a notification whose link went away.
  void begin() { lost_ = 0; mostHost_ = 0; }
  void look(uint16_t freeInController, uint16_t freeInHost);     // the most seen free is all there is
  Answer answer(uint32_t waitedMs);
  uint32_t unsent() const { return unsent_; }
private:
  uint16_t mostController_;
  uint16_t mostHost_;
  uint32_t unsent_;
  uint32_t lost_;      // given up: they do not hold back an erase again
};

// FIPS 180-4 SHA-256.
class Sha256 {
public:
  Sha256();
  void update(const uint8_t *data, size_t len);
  void finish(uint8_t out[32]);   // the object must be reset() before reuse
  void reset();
private:
  void block(const uint8_t *p);
  uint32_t h_[8];
  uint8_t buf_[64];
  size_t bufLen_;
  uint64_t total_;
};

// The flash side. Return values: 0 = ok; end() returns 1 for an image that failed validation
// (ESP_ERR_OTA_VALIDATE_FAILED) and 2 for any other failure; the others return non-zero on failure.
class OtaFlash {
public:
  virtual ~OtaFlash() {}
  virtual bool runningImageValid() = 0;          // G7: esp_ota_get_state_partition(running) == VALID
  virtual int begin(uint32_t size) = 0;          // esp_ota_begin on the inactive slot (erases)
  virtual int write(const uint8_t *data, size_t len) = 0;
  virtual int end() = 0;                         // esp_ota_end (consumes the handle)
  virtual int readBack(uint32_t offset, uint8_t *buf, size_t len) = 0;  // reads the written slot
  virtual int setBootPartition() = 0;            // the commit (G5)
  virtual void abort() = 0;                      // esp_ota_abort on a live handle
};

// A BLE link as the OTA task sees it.
struct Link {
  uint16_t connId;
  uint32_t generation;   // increments for every new connection, so a reused conn_id is a different link
  bool encrypted;
};

struct Status {
  uint8_t state;      // State
  uint8_t error;      // Error
  uint32_t received;  // bytes written and hashed so far (the client's "acked")
};

// [0] state, [1] error, [2..5] received (uint32 LE)
void encodeStatus(const Status &s, uint8_t out[STATUS_LEN]);

// INFO (T1): [0] protoVersion, [1..4] build LE, [5] slot, [6] image state, [7] OTA state, [8..39] version NUL-padded
void encodeInfo(uint8_t protoVersion, uint32_t build, uint8_t slot, uint8_t imageState, uint8_t otaState,
                const char *version, uint8_t out[INFO_LEN]);

class Updater {
public:
  explicit Updater(OtaFlash &flash);

  // OTA_CONTROL write (T2/G3..G5). `playing` = A2DP stream started or AVRCP playing.
  void control(const Link &link, const uint8_t *data, size_t len, bool playing, uint32_t nowMs);
  // OTA_DATA write: offset (u32 LE) + payload (T3/G4).
  void data(const Link &link, const uint8_t *data, size_t len, uint32_t nowMs);
  // The bounded request queue overflowed for this link (G2).
  void overflow(const Link &link);
  // A link disconnected (G5: cancels an uncommitted transfer it owns).
  void linkDropped(const Link &link);
  // Runs the slow steps (PREPARING: flash.begin; VERIFYING: end, read-back hash, set boot) and the timeouts;
  // `playing` aborts an uncommitted transfer (G6); `calling` keeps it in PREPARING for a while (G16).
  void tick(bool playing, uint32_t nowMs, bool calling = false);

  Status status() const;
  bool active() const;                       // PREPARING, RECEIVING or VERIFYING
  bool restartDue(uint32_t nowMs) const;     // DONE and RESTART_DELAY_MS have passed
  bool confirmed() const;                    // a CONFIRM arrived from an encrypted link (G8)
  bool takeNotify();                         // true once after a change worth notifying (G2/G3)
  // A request from a link that is not the owner while a transfer is active is refused with E_BUSY without
  // touching status(); this returns true once per such refusal (G4). Refusals with no active transfer (IDLE or
  // ERROR) set status() to ERROR with the code instead.
  bool takeRejection(Link &who, Error &error);
  bool owner(const Link &link) const;
  uint32_t size() const;                     // the image size from the admitted BEGIN

private:
  void fail(Error e);
  void cancel();
  bool sameLink(const Link &a, const Link &b) const;

  OtaFlash &flash_;
  Sha256 sha_;
  uint8_t expect_[32];
  State state_;
  Error error_;
  uint32_t size_;
  uint32_t received_;
  bool handleLive_;
  bool hasOwner_;
  Link owner_;
  uint32_t lastTraffic_;
  uint32_t doneAt_;
  bool confirmed_;
  bool notify_;
  uint32_t chunksSinceNotify_;
  bool hasRejection_;
  Link rejectedLink_;
  Error rejectedError_;
};

// When a transfer has gone quiet and what to do about it (G19).
class QuietWatch {
public:
  QuietWatch() : lastMs_(0), steps_(0), longestMs_(0) {}
  void begin(uint32_t nowMs);            // RECEIVING starts
  // `dataMs`: when the last chunk arrived. True once at 1 s of quiet and at every further second.
  bool look(uint32_t dataMs, uint32_t nowMs);
  uint32_t lastMs() const { return lastMs_; }    // the last chunk seen, or begin()
  uint32_t longestMs() const { return longestMs_; }
private:
  uint32_t lastMs_;
  uint32_t steps_;
  uint32_t longestMs_;
};

}  // namespace ota
