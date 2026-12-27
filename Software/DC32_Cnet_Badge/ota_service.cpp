// Firmware updates over BLE: ESP-IDF glue around badge_ota (SPEC-OTA.md, amendments G1..G12).
#include "ota_service.h"

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLE2902.h>
#include <atomic>
#include <string.h>
#include "esp_bt.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "esp_partition.h"
#include "esp_gap_ble_api.h"
#include "esp_gatt_common_api.h"
#include "bt_task.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "badge_ota.h"
#include "badge_settings.h"
#include "fw_version.h"

// G21: a build for experiments, never for a release. The mask of variants, for example 0x1F for all of them.
#ifndef OTA_TRIALS
#define OTA_TRIALS 0
#endif
// With OTA_TRIALS: the badge ends a transfer after this many seconds by closing the link; 0: transfers run to the end.
#ifndef OTA_TRIAL_SECONDS
#define OTA_TRIAL_SECONDS 0
#endif

// SPEC-OTA F3/G7: Arduino must not mark a new image valid by itself; otasvc::healthLoop() decides.
// (Overrides the weak definition in the core's esp32-hal-misc.c.)
extern "C" bool verifyRollbackLater() { return true; }

// The security flags of a phone (stack/btm_api.h); transport 2 is LE, and bit 0x04 then means encrypted. Only for
// Bluedroid's own task.
extern "C" uint8_t BTM_GetSecurityFlagsByTransport(uint8_t bda[6], uint8_t *flags, uint8_t transport);

namespace otasvc {

namespace {

const char *INFO_UUID = "3be38365-8c57-4f88-8836-1d8f82cade6e";
const char *CONTROL_UUID = "3be38366-8c57-4f88-8836-1d8f82cade6e";
const char *DATA_UUID = "3be38367-8c57-4f88-8836-1d8f82cade6e";

const uint32_t READY_LOOP_MS = 30000;        // G8: loop ran this long after advertising started
const uint32_t READY_DEADLINE_MS = 90000;    // G8: no local readiness by then -> roll back
const uint32_t CONFIRM_DEADLINE_MS = 600000; // G8: no CONFIRM by then -> roll back
const int QUEUE_DEPTH = 16;                  // G2
const int MAX_CONN = 8;                      // conn_id slots for the generation table

// What a trial build does before and after an erase (G21, G22); defined below
void beforeErase(uint32_t sector, bool ahead);
void afterErase();
bool erasesAhead();

// ESP-IDF flash calls behind badge_ota's interface. Only the OTA task uses it.
class EspOtaFlash : public ota::OtaFlash {
public:
  bool runningImageValid() override {
    esp_ota_img_states_t st;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK &&
           st == ESP_OTA_IMG_VALID;
  }
  int begin(uint32_t size) override {
    target_ = esp_ota_get_next_update_partition(NULL);
    if (target_ == NULL || target_ == esp_ota_get_running_partition() || size > target_->size) return 1;
    written_ = ahead_ = 0;
    if (erasesAhead()) return beginErased(size);
    // Erase each sector just before it is written instead of the whole image up front: a multi-second erase
    // starves Bluetooth and the phone drops the link (G14, found on the badge).
    return esp_ota_begin(target_, OTA_WITH_SEQUENTIAL_WRITES, &handle_) == ESP_OK ? 0 : 1;
  }
  int write(const uint8_t *data, size_t len) override {
    if (!OTA_TRIALS) return esp_ota_write(handle_, data, len) == ESP_OK ? 0 : 1;
    const int32_t sector = ota::sectorErasedBy(written_, len);
    const uint32_t at = (uint32_t)sector * ota::FLASH_SECTOR;
    const bool erases = sector >= 0 && at >= ahead_;
    if (erases) {
      beforeErase((uint32_t)sector, false);
      // After beginErased() esp_ota_write erases nothing by itself
      if (ahead_ && at < target_->size && esp_partition_erase_range(target_, at, ota::FLASH_SECTOR) != ESP_OK) return 1;
    }
    const esp_err_t r = esp_ota_write(handle_, data, len);
    if (erases) afterErase();
    if (r != ESP_OK) return 1;
    written_ += len;
    return 0;
  }
  int end() override {
    esp_err_t r = esp_ota_end(handle_);
    if (r == ESP_OK) return 0;
    return r == ESP_ERR_OTA_VALIDATE_FAILED ? 1 : 2;
  }
  int readBack(uint32_t offset, uint8_t *buf, size_t len) override {
    return esp_partition_read(target_, offset, buf, len) == ESP_OK ? 0 : 1;
  }
  int setBootPartition() override {
    if (OTA_TRIALS) return 1;  // G21: a trial build never installs, so that the next transfer can follow
    return esp_ota_set_boot_partition(target_) == ESP_OK ? 0 : 1;
  }
  void abort() override { esp_ota_abort(handle_); }
private:
  // ERASED_AHEAD (G21): with a size, esp_ota_begin erases it at once and esp_ota_write never does. So one sector here,
  // and the others one by one, or Bluetooth starves (G14).
  int beginErased(uint32_t size) {
    const uint32_t end = size < ota::AHEAD_BYTES ? size : ota::AHEAD_BYTES;
    for (uint32_t at = 0; at < end; at += ota::FLASH_SECTOR) {
      beforeErase(at / ota::FLASH_SECTOR, true);
      const esp_err_t r = at == 0 ? esp_ota_begin(target_, ota::FLASH_SECTOR, &handle_) :
        esp_partition_erase_range(target_, at, ota::FLASH_SECTOR);
      afterErase();
      if (r != ESP_OK) {
        if (at) esp_ota_abort(handle_);
        return 1;
      }
      ahead_ = at + ota::FLASH_SECTOR;
      vTaskDelay(pdMS_TO_TICKS(ota::AHEAD_PAUSE_MS));
    }
    return 0;
  }
  uint32_t written_ = 0;
  uint32_t ahead_ = 0;       // bytes erased before the data started
  const esp_partition_t *target_ = NULL;
  esp_ota_handle_t handle_ = 0;
};

enum ReqKind : uint8_t { REQ_CONTROL, REQ_DATA, REQ_DROPPED };
struct Req {
  uint8_t kind;
  uint16_t connId;
  uint32_t generation;
  uint16_t len;
  uint8_t buf[4 + ota::MAX_PAYLOAD];
};

EspOtaFlash flash;
ota::Updater updater(flash);
QueueHandle_t queue = NULL;
BLECharacteristic *infoChar = NULL;
BLECharacteristic *controlChar = NULL;

// Shared with the Bluetooth task and loop()
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
uint32_t generations[MAX_CONN] = {};         // guarded by mux
uint8_t addrs[MAX_CONN][6] = {};             // guarded by mux
std::atomic<bool> playing(false);
std::atomic<bool> calling(false);            // G16
std::atomic<bool> updating(false);           // false -> true only with `gate` held (SPEC-PAIR K32)
SemaphoreHandle_t gate = NULL;               // a mutex, so that loop() inherits the OTA task's priority
std::atomic<bool> overflowPending(false);
std::atomic<uint16_t> overflowConn(0);
std::atomic<uint32_t> overflowGen(0);
std::atomic<uint8_t> otaStateNow(ota::IDLE);
std::atomic<uint32_t> receivedNow(0);
std::atomic<uint32_t> sizeNow(0);
std::atomic<uint32_t> stateSince(0);
uint8_t statusBytes[ota::STATUS_LEN] = {};   // guarded by mux (OTA task writes, read callback reads)

// What the link does during a transfer (G19): written where it happens, printed by watchLoop()
const int8_t NO_RSSI = 127;
const uint32_t RSSI_EVERY_MS = 5000;
const uint32_t STACK_EVERY_MS = 500;
std::atomic<uint32_t> dataAt(0);        // the last chunk arrived (Bluetooth task)
std::atomic<uint32_t> readCount(0);     // the phone read OTA_CONTROL
std::atomic<uint32_t> flashWorstMs(0);  // the longest chunk write, erase included
std::atomic<uint32_t> queueMost(0);
std::atomic<uint32_t> probes(0);
std::atomic<bool> probeWanted(false);
std::atomic<int> rssiNow(NO_RSSI);
std::atomic<uint32_t> rssiAt(0);
std::atomic<uint32_t> stackAt(0);       // the stack's own task answered: the two values below
std::atomic<uint32_t> stackUnsent(0);
std::atomic<int> stackEncrypted(-1);    // -1: not known
std::atomic<bool> stackAsked(false);
std::atomic<uint32_t> ownerConn(0);
std::atomic<uint32_t> droppedAt(0);     // the owner's link went down in a transfer (Bluetooth task)
std::atomic<bool> droppedInTransfer(false);

// The running transfer's variant and its number (G21): set by the OTA task before `updating`
std::atomic<int> trialNow(ota::PLAIN);
std::atomic<uint32_t> trialCount(0);
enum Parameters { ASKED_NOW, ALREADY_SET, ASKED_EARLY, NEVER_ASKED };
std::atomic<int> trialParameters(ASKED_NOW);
std::atomic<uint32_t> longestQuiet(0);       // of the running transfer (loop() only)
std::atomic<uint16_t> handles[MAX_CONN];     // the HCI handle of each link
std::atomic<bool> linkReady[MAX_CONN];       // the link has the parameters a transfer wants, and since when
std::atomic<uint32_t> linkReadyAt[MAX_CONN];
std::atomic<bool> askedEarly[MAX_CONN];
bool linkIsUp[MAX_CONN] = {};                 // guarded by mux

std::atomic<uint32_t> linkUpAt[MAX_CONN];
std::atomic<int> downReason(0);               // of the owner's link, in a transfer
BLE2902 *statusCccd = NULL;

// The life of a link (G21): written down where it happens, printed by loop()
enum Happened : uint8_t { UP, ENCRYPTED, ASKED, PARAMETERS, BEGUN, FLOWS, DOWN };
struct Moment { Happened what; uint8_t link; uint32_t at; int32_t v[4]; };
const uint32_t MAX_MOMENTS = 32;
Moment moments[MAX_MOMENTS];                   // guarded by mux, like the two counters
uint32_t momentsIn = 0, momentsOut = 0;

void note(Happened what, uint16_t connId, int32_t a = 0, int32_t b = 0, int32_t c = 0, int32_t d = 0) {
  if (!OTA_TRIALS) return;
  const uint8_t link = connId % MAX_CONN;
  const Moment m = { what, link, (uint32_t)(millis() - linkUpAt[link]), { a, b, c, d } };
  portENTER_CRITICAL(&mux);
  moments[momentsIn++ % MAX_MOMENTS] = m;
  portEXIT_CRITICAL(&mux);
}

void printMoments() {
  for (;;) {
    Moment m;
    portENTER_CRITICAL(&mux);
    const uint32_t waiting = momentsIn - momentsOut;
    const uint32_t lost = waiting > MAX_MOMENTS ? waiting - MAX_MOMENTS : 0;
    momentsOut += lost;
    if (waiting) m = moments[momentsOut++ % MAX_MOMENTS];
    portEXIT_CRITICAL(&mux);
    if (lost) Serial.printf("[link] %u lines lost\n", (unsigned)lost);
    if (!waiting) return;
    char s[96] = "";
    const int a = m.v[0], b = m.v[1], c = m.v[2], d = m.v[3];
    switch (m.what) {
      case UP: snprintf(s, sizeof(s), "up, interval %d latency %d timeout %d", a, b, c); break;
      case ENCRYPTED: snprintf(s, sizeof(s), "encrypted"); break;
      case ASKED: snprintf(s, sizeof(s), "the badge asked for parameters: %d", a); break;
      case PARAMETERS: snprintf(s, sizeof(s), "parameters: status %d interval %d latency %d timeout %d", a, b, c, d); break;
      case BEGUN: snprintf(s, sizeof(s), "BEGIN, %s", ota::trialName((ota::Trial)a)); break;
      case FLOWS: snprintf(s, sizeof(s), "data may flow"); break;
      case DOWN:
        if (b < 0) snprintf(s, sizeof(s), "down, reason 0x%02x", (unsigned)a);
        else snprintf(s, sizeof(s), "down, reason 0x%02x, last chunk %d ms before", (unsigned)a, b);
        break;
    }
    Serial.printf("[link] %u +%u ms: %s\n", (unsigned)m.link, (unsigned)m.at, s);
  }
}

// The last events around the erases (G21), printed by loop() in a silence
enum BeatKind : uint8_t { CHUNK, STATUS, ERASE, ERASE_DONE };
struct Beat { uint32_t us; BeatKind kind; uint8_t unsent; uint16_t sector; };
const uint32_t MAX_BEATS = 40;
Beat beats[MAX_BEATS];                         // guarded by mux, like the counter
uint32_t beatsIn = 0;
std::atomic<uint16_t> mostFree(0);

// The badge's LE packets that the phone has not acknowledged. One aligned 16-bit read, so any task may ask; packets that the
// host still holds are not in it.
uint32_t unsentNow() {
  const uint16_t free = esp_ble_get_sendable_packets_num();
  uint16_t most = mostFree.load();
  while (free > most && !mostFree.compare_exchange_weak(most, free)) {}  // two tasks ask
  return free < most ? most - free : 0;
}

void beat(BeatKind kind, uint32_t sector = 0) {
  if (!OTA_TRIALS) return;
  const Beat b = { (uint32_t)esp_timer_get_time(), kind, (uint8_t)unsentNow(), (uint16_t)sector };
  portENTER_CRITICAL(&mux);
  beats[beatsIn++ % MAX_BEATS] = b;
  portEXIT_CRITICAL(&mux);
}

void printBeats() {
  static Beat copy[MAX_BEATS];
  portENTER_CRITICAL(&mux);
  const uint32_t n = beatsIn < MAX_BEATS ? beatsIn : MAX_BEATS;
  for (uint32_t i = 0; i < n; ++i) copy[i] = beats[(beatsIn - n + i) % MAX_BEATS];
  portEXIT_CRITICAL(&mux);
  uint32_t zero = n ? copy[n - 1].us : 0;
  for (uint32_t i = 0; i < n; ++i) if (copy[i].kind == CHUNK) zero = copy[i].us;
  static const char *const NAMES[] = { "chunk", "status", "erase", "done" };
  char line[240];
  int at = 0;
  for (uint32_t i = 0; i < n; ++i) {
    const Beat &b = copy[i];
    if (at == 0) at = snprintf(line, sizeof(line), "[beat]");
    at += snprintf(line + at, sizeof(line) - at, " %s", NAMES[b.kind]);
    if (b.kind == ERASE) at += snprintf(line + at, sizeof(line) - at, " %u", (unsigned)b.sector);
    at += snprintf(line + at, sizeof(line) - at, " %.1f/%u;", (int32_t)(b.us - zero) / 1000.0, (unsigned)b.unsent);
    if (i % 8 == 7 || i + 1 == n) {
      Serial.printf("%s\n", line);
      at = 0;
    }
  }
}

// G22 (proposed). In Bluedroid's own task, which owns both numbers
std::atomic<uint16_t> freeInController(0);
std::atomic<uint16_t> freeInHost(0);
std::atomic<uint32_t> sendLooks(0);
void lookAtSends(void *) {
  const uint16_t conn = ownerConn;
  portENTER_CRITICAL(&mux);
  const bool up = linkIsUp[conn % MAX_CONN];
  portEXIT_CRITICAL(&mux);
  freeInController = esp_ble_get_sendable_packets_num();
  if (up) freeInHost = esp_ble_get_cur_sendable_packets_num(conn);  // it counts what waits in the host's queues
  sendLooks++;
}

ota::SendWait sendWait;                        // OTA task only
uint32_t pausedMs = 0;                         // OTA task only: how long the last chunk was held back on purpose

bool lookForSends() {
  const uint32_t before = sendLooks;
  if (!runInBluetooth(lookAtSends)) return false;
  for (int i = 0; sendLooks == before; ++i) {
    if (i == 20) return false;
    vTaskDelay(1);
  }
  sendWait.look(freeInController, freeInHost);
  return true;
}

ota::SendWait::Answer waitForSends() {
  const uint32_t since = millis();
  for (;;) {
    const bool known = lookForSends();
    const uint32_t waited = millis() - since;
    if (droppedInTransfer) return ota::SendWait::GO;
    if (known || waited >= ota::SEND_WAIT_MS) {
      const ota::SendWait::Answer a = sendWait.answer(waited);
      if (a != ota::SendWait::WAIT) return a;
    }
    vTaskDelay(1);
  }
}

// Of the running transfer, for the line at its end (G21)
std::atomic<uint32_t> erases(0), erasesUnsent(0), waitTotalMs(0), waitMostMs(0), waitsGivenUp(0);

bool erasesAhead() { return OTA_TRIALS && trialNow == ota::ERASED_AHEAD; }

void publishStatus(bool notify);

void beforeErase(uint32_t sector, bool ahead) {
  if (!OTA_TRIALS) return;
  const uint32_t since = millis();
  if (ahead || trialNow == ota::ERASE_WAITS) {
    const bool gaveUp = waitForSends() == ota::SendWait::GIVE_UP;
    const uint32_t waited = millis() - since;
    waitTotalMs += waited;
    if (waited > waitMostMs) waitMostMs = waited;
    if (gaveUp) waitsGivenUp++;
  } else if (trialNow == ota::COLLIDE) {
    const uint32_t before = unsentNow();
    publishStatus(true);
    for (int i = 0; i < 20 && unsentNow() <= before; ++i) vTaskDelay(1);
    vTaskDelay(pdMS_TO_TICKS(ota::collidePauseMs(sector + trialCount)));
  }
  pausedMs = millis() - since;
  if (!ahead) {
    erases++;
    if (unsentNow()) erasesUnsent++;
  }
  beat(ERASE, sector);
}

void afterErase() { beat(ERASE_DONE); }

esp_err_t askForParameters(uint16_t connId, const uint8_t bda[6]) {
  esp_ble_conn_update_params_t p;
  memcpy(p.bda, bda, 6);
  p.min_int = ota::LINK_MIN_INTERVAL;
  p.max_int = ota::LINK_MAX_INTERVAL;
  p.latency = 0;
  p.timeout = ota::LINK_TIMEOUT;
  const esp_err_t r = esp_ble_gap_update_conn_params(&p);
  note(ASKED, connId, r);
  return r;
}

// Health check (loop() only)
std::atomic<bool> advOk(false);
std::atomic<uint32_t> advAt(0);
uint8_t imgState = 2;     // INFO image state: 0 valid, 1 pending verify, 2 other (G12)
bool pendingVerify = false;
bool usbInstall = false;  // otadata from boot_app0.bin (G7)
bool decided = false;

uint32_t generationOf(uint16_t connId) {
  portENTER_CRITICAL(&mux);
  uint32_t g = generations[connId % MAX_CONN];
  portEXIT_CRITICAL(&mux);
  return g;
}

void refreshInfo() {
  if (infoChar == NULL) return;
  const esp_partition_t *run = esp_ota_get_running_partition();
  uint8_t slot = (run != NULL && run->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) ? 1 : 0;
  uint8_t info[ota::INFO_LEN];
  ota::encodeInfo(badge::STATUS_VERSION, FW_BUILD, slot, imgState, otaStateNow.load(), FW_VERSION, info);
  infoChar->setValue(info, ota::INFO_LEN);
}

void publishStatus(bool notify) {
  ota::Status s = updater.status();
  uint8_t buf[ota::STATUS_LEN];
  ota::encodeStatus(s, buf);
  portENTER_CRITICAL(&mux);
  memcpy(statusBytes, buf, ota::STATUS_LEN);
  portEXIT_CRITICAL(&mux);
  if (s.state != otaStateNow.load()) {
    stateSince = millis();
    if (s.state == ota::RECEIVING) note(FLOWS, ownerConn);
    Serial.printf("[ota] state %d error %d received %u/%u\n", s.state, s.error, s.received, updater.size());
  } else if (s.received / 16384 != receivedNow.load() / 16384) {
    Serial.printf("[ota] received %u/%u\n", s.received, updater.size());
  }
  otaStateNow = s.state;
  receivedNow = s.received;
  sizeNow = updater.size();
  refreshInfo();
  if (notify && controlChar != NULL) {
    controlChar->setValue(buf, ota::STATUS_LEN);
    controlChar->notify();
    beat(STATUS);
  }
}

// G2: every flash call happens here, in order.
void otaTask(void *) {
  Req req;
  uint32_t begunAt = 0;  // G21
  for (;;) {
    if (xQueueReceive(queue, &req, pdMS_TO_TICKS(50)) == pdTRUE) {
      ota::Link link = { req.connId, req.generation, true };  // OTA attributes need an encrypted link (T1)
      uint32_t now = millis();
      if (req.kind == REQ_CONTROL) {
        Serial.printf("[ota] control cmd 0x%02x len %u conn %u gen %u playing %d\n", req.len ? req.buf[0] : 0,
          req.len, req.connId, req.generation, (int)playing.load());
        bool wasActive = updater.active();
        xSemaphoreTake(gate, portMAX_DELAY);
        updater.control(link, req.buf, req.len, playing.load(), now);
        if (updater.active()) {
          if (!wasActive) ownerConn = req.connId;
          if (OTA_TRIALS && !wasActive) {
            const int link = req.connId % MAX_CONN;
            trialNow = ota::trialFor(OTA_TRIALS, trialCount);
            trialParameters = ota::asksEarly((ota::Trial)trialNow.load()) && askedEarly[link] ? ASKED_EARLY :
              linkReady[link] ? ALREADY_SET : trialNow == ota::NO_REQUEST ? NEVER_ASKED : ASKED_NOW;
            note(BEGUN, req.connId, trialNow);
            downReason = 0;
            begunAt = now;
            trialCount++;
            erases = erasesUnsent = waitTotalMs = waitMostMs = waitsGivenUp = 0;
            portENTER_CRITICAL(&mux);
            beatsIn = 0;
            portEXIT_CRITICAL(&mux);
          }
          updating = true;
        }
        xSemaphoreGive(gate);
        if (!wasActive && updater.active() && calling) Serial.println("[ota] waits for the end of a call");
        if (!wasActive && updater.active()) {
          if (OTA_TRIALS) {  // G22; may take 20 ms, so not inside the gate
            sendWait.begin();
            lookForSends();
          }
          // G15: a long supervision timeout and a steady interval for the transfer, so short stalls while
          // flash is written do not drop the link (Apple's limits: interval >= 15 ms, timeout <= 6 s).
          uint8_t phone[6];
          portENTER_CRITICAL(&mux);
          memcpy(phone, addrs[req.connId % MAX_CONN], 6);
          portEXIT_CRITICAL(&mux);
          if (OTA_TRIALS && (trialNow == ota::NO_REQUEST || (ota::asksEarly((ota::Trial)trialNow.load()) &&
              (linkReady[req.connId % MAX_CONN] || askedEarly[req.connId % MAX_CONN])))) {
            Serial.println("[ota] no request for connection parameters");  // G21; tick() waits until they are in place
          } else {
            esp_err_t r = askForParameters(req.connId, phone);
            Serial.printf("[ota] asked for 15-30 ms interval, 6 s timeout: %d\n", (int)r);
          }
        }
      }
      else if (req.kind == REQ_DATA) {
        pausedMs = 0;
        updater.data(link, req.buf, req.len, now);
        const uint32_t took = millis() - now - pausedMs;
        if (took > flashWorstMs.load()) flashWorstMs = took;
        if (OTA_TRIALS && trialNow == ota::SLOW) vTaskDelay(pdMS_TO_TICKS(ota::SLOW_CHUNK_MS));
      }
      else {
        Serial.printf("[ota] link %u gen %u dropped\n", req.connId, req.generation);
        updater.linkDropped(link);
      }
    }
    if (overflowPending.exchange(false)) {
      ota::Link link = { overflowConn.load(), overflowGen.load(), true };
      updater.overflow(link);
    }
    bool holds = calling.load();
    if (OTA_TRIALS && ota::asksEarly((ota::Trial)trialNow.load()) && updater.active()) {  // tick() looks at it in PREPARING only
      const int link = ownerConn % MAX_CONN;
      holds = holds || ota::waitsForLink(linkReady[link], linkReadyAt[link], begunAt, millis()) ||
        (trialNow == ota::SETTLED && ota::isYoung(linkUpAt[link], millis()));
    }
    if (erasesAhead() && updater.active()) {  // a calm link before the erases, and PREPARING published before they block this task
      const int link = ownerConn % MAX_CONN;
      holds = holds || (uint32_t)(millis() - begunAt) < 100 || ota::waitsForLink(linkReady[link], linkReadyAt[link], begunAt, millis());
    }
    updater.tick(playing.load(), millis(), holds);
    if (!updater.active()) updating = false;
    ota::Link who;
    ota::Error err;
    while (updater.takeRejection(who, err)) {
      // A refused request from a second phone: it reads the owner's active state (G4).
      Serial.printf("[ota] refused conn %u gen %u: error %d\n", who.connId, who.generation, (int)err);
    }
    // G19: a status the phone has already seen, sent in a silence. Whether its radio takes it tells a dead link from an
    // app that stopped sending, and an app that missed a status goes on.
    const bool probe = probeWanted.exchange(false) && updater.status().state == ota::RECEIVING;
    if (probe) probes++;
    if (updater.takeNotify() || probe) {
      publishStatus(true);
    } else {
      // Reads always return the current status, even between notifications (G12)
      ota::Status st = updater.status();
      uint8_t buf[ota::STATUS_LEN];
      ota::encodeStatus(st, buf);
      portENTER_CRITICAL(&mux);
      memcpy(statusBytes, buf, ota::STATUS_LEN);
      portEXIT_CRITICAL(&mux);
      if (st.received / 16384 != receivedNow.load() / 16384) {
        Serial.printf("[ota] received %u/%u\n", st.received, updater.size());
      }
      receivedNow = st.received;
    }
    if (updater.restartDue(millis())) {
      delay(50);
      esp_restart();
    }
  }
}

void enqueue(uint8_t kind, uint16_t connId, const uint8_t *data, size_t len) {
  if (queue == NULL) return;
  Req req;
  req.kind = kind;
  req.connId = connId;
  req.generation = generationOf(connId);
  if (len > sizeof(req.buf)) len = sizeof(req.buf) + 1;  // over-long: the updater rejects it by length
  req.len = (uint16_t)len;
  memcpy(req.buf, data, len > sizeof(req.buf) ? sizeof(req.buf) : len);
  if (xQueueSend(queue, &req, 0) != pdTRUE) {
    overflowConn = connId;
    overflowGen = req.generation;
    overflowPending = true;
  }
  const uint32_t waiting = uxQueueMessagesWaiting(queue);
  if (waiting > queueMost.load()) queueMost = waiting;
}

class ControlCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *chr, esp_ble_gatts_cb_param_t *param) override {
    std::string v = chr->getValue();
    enqueue(REQ_CONTROL, param->write.conn_id, (const uint8_t *)v.data(), v.size());
    uint8_t buf[ota::STATUS_LEN];
    portENTER_CRITICAL(&mux);
    memcpy(buf, statusBytes, ota::STATUS_LEN);
    portEXIT_CRITICAL(&mux);
    chr->setValue(buf, ota::STATUS_LEN);  // reads return status, never the command (G12)
  }
  void onRead(BLECharacteristic *chr, esp_ble_gatts_cb_param_t *) override {
    readCount++;
    uint8_t buf[ota::STATUS_LEN];
    portENTER_CRITICAL(&mux);
    memcpy(buf, statusBytes, ota::STATUS_LEN);
    portEXIT_CRITICAL(&mux);
    chr->setValue(buf, ota::STATUS_LEN);
  }
};

class DataCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *chr, esp_ble_gatts_cb_param_t *param) override {
    dataAt = millis();
    beat(CHUNK);
    std::string v = chr->getValue();
    enqueue(REQ_DATA, param->write.conn_id, (const uint8_t *)v.data(), v.size());
  }
};

}  // namespace

void begin(BLEService *service) {
  // G7/G8: what kind of boot is this?
  esp_ota_img_states_t st;
  const esp_partition_t *run = esp_ota_get_running_partition();
  if (esp_ota_get_state_partition(run, &st) == ESP_OK) {
    if (st == ESP_OTA_IMG_VALID) {
      imgState = 0;
      decided = true;
    } else if (st == ESP_OTA_IMG_PENDING_VERIFY) {
      imgState = 1;
      pendingVerify = true;
      enableLoopWDT();   // a hung loop() resets, and a reset before validation rolls back
    } else {
      usbInstall = true;
    }
  } else {
    usbInstall = true;
  }

  infoChar = service->createCharacteristic(INFO_UUID, BLECharacteristic::PROPERTY_READ);
  infoChar->setAccessPermissions(ESP_GATT_PERM_READ);

  controlChar = service->createCharacteristic(CONTROL_UUID,
    BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_NOTIFY);
  controlChar->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED | ESP_GATT_PERM_WRITE_ENCRYPTED);
  BLE2902 *cccd = new BLE2902();
  statusCccd = cccd;
  cccd->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED | ESP_GATT_PERM_WRITE_ENCRYPTED);
  controlChar->addDescriptor(cccd);
  controlChar->setCallbacks(new ControlCallbacks());

  BLECharacteristic *dataChar = service->createCharacteristic(DATA_UUID, BLECharacteristic::PROPERTY_WRITE_NR);
  dataChar->setAccessPermissions(ESP_GATT_PERM_WRITE_ENCRYPTED);
  dataChar->setCallbacks(new DataCallbacks());

  queue = xQueueCreate(QUEUE_DEPTH, sizeof(Req));
  gate = xSemaphoreCreateMutex();
  publishStatus(false);
  xTaskCreatePinnedToCore(otaTask, "ota", 6144, NULL, 2, NULL, 1);
}

void linkUp(uint16_t connId, const uint8_t bda[6], uint16_t handle, uint16_t interval, uint16_t latency, uint16_t timeout) {
  linkUpAt[connId % MAX_CONN] = millis();
  note(UP, connId, interval, latency, timeout);
  handles[connId % MAX_CONN] = handle;
  linkReady[connId % MAX_CONN] = false;
  askedEarly[connId % MAX_CONN] = false;
  portENTER_CRITICAL(&mux);
  generations[connId % MAX_CONN]++;
  memcpy(addrs[connId % MAX_CONN], bda, 6);
  linkIsUp[connId % MAX_CONN] = true;
  portEXIT_CRITICAL(&mux);
}

void linkDown(uint16_t connId, int reason) {
  const bool inTransfer = updating && ownerConn == connId;
  if (inTransfer) downReason = reason;
  note(DOWN, connId, reason, inTransfer && otaStateNow.load() == ota::RECEIVING ? (int32_t)(millis() - dataAt) : -1);
  portENTER_CRITICAL(&mux);
  linkIsUp[connId % MAX_CONN] = false;
  portEXIT_CRITICAL(&mux);
  if (updating && ownerConn == connId) {
    droppedAt = millis();
    droppedInTransfer = true;
  }
  Req req;
  req.kind = REQ_DROPPED;
  req.connId = connId;
  req.generation = generationOf(connId);
  req.len = 0;
  if (queue != NULL && xQueueSend(queue, &req, 0) != pdTRUE) {
    // A full queue: treat it like an overflow of that link, which ends its transfer the same way
    overflowConn = connId;
    overflowGen = req.generation;
    overflowPending = true;
  }
}

// The link of an address, or -1. A phone can change its address; the only link there is needs no match.
static int linkOf(const uint8_t bda[6]) {
  int found = -1;
  int only = -1;
  int up = 0;
  portENTER_CRITICAL(&mux);
  for (int i = 0; i < MAX_CONN; ++i) {
    if (!linkIsUp[i]) continue;
    up++;
    only = i;
    if (memcmp(addrs[i], bda, 6) == 0) found = i;
  }
  portEXIT_CRITICAL(&mux);
  return found >= 0 ? found : up == 1 ? only : -1;
}

void linkSecure(const uint8_t bda[6]) {
  if (!OTA_TRIALS) return;
  const int link = linkOf(bda);
  if (link >= 0) note(ENCRYPTED, link);
  if (updating || !ota::asksEarly(ota::trialFor(OTA_TRIALS, trialCount))) return;
  if (link < 0 || linkReady[link] || askedEarly[link].exchange(true)) return;
  uint8_t phone[6];
  portENTER_CRITICAL(&mux);
  memcpy(phone, addrs[link], 6);
  portEXIT_CRITICAL(&mux);
  if (askForParameters(link, phone) != ESP_OK) askedEarly[link] = false;  // then BEGIN asks
}

void linkParameters(const uint8_t bda[6], int status, uint16_t interval, uint16_t latency, uint16_t timeout) {
  const int link = linkOf(bda);
  if (link < 0) return;
  note(PARAMETERS, link, status, interval, latency, timeout);
  const bool ready = ota::linkIsReady(interval, latency, timeout);
  if (ready && !linkReady[link]) linkReadyAt[link] = millis();
  linkReady[link] = ready;
}

void rssiRead(int8_t rssi) {
  rssiNow = rssi;
  rssiAt = millis();
}

// G19, in Bluedroid's task, which owns both values
static void lookAtStack(void *) {
  static uint16_t mostFree = 0;         // the controller's LE send buffers when nothing waits in them
  const uint16_t free = esp_ble_get_sendable_packets_num();
  if (free > mostFree) mostFree = free;
  stackUnsent = mostFree - free;
  esp_bd_addr_t phone;
  portENTER_CRITICAL(&mux);
  memcpy(phone, addrs[ownerConn % MAX_CONN], 6);
  portEXIT_CRITICAL(&mux);
  uint8_t flags = 0;
  stackEncrypted = BTM_GetSecurityFlagsByTransport(phone, &flags, 2) ? (flags & 0x04) != 0 : -1;
  stackAt = millis();
  stackAsked = false;
}

void watchLoop(uint32_t nowMs) {
  static ota::QuietWatch watch;
  static bool watching = false;
  static bool over = false;           // this transfer was reported, but the OTA task has not left RECEIVING yet
  static uint32_t readsBefore = 0;
  static uint32_t askedAt = 0;
  static uint32_t lookedAt = 0;
  static bool beatsShown = false;
  const uint8_t state = otaStateNow.load();
  if (!watching) {
    if (state != ota::RECEIVING) over = droppedInTransfer = false;
    if (state != ota::RECEIVING || over) return;
    watching = true;
    dataAt = nowMs;
    watch.begin(nowMs);
    stackAt = nowMs;
    stackEncrypted = -1;
    readsBefore = readCount;
    askedAt = nowMs - RSSI_EVERY_MS;
    rssiNow = NO_RSSI;
    flashWorstMs = queueMost = probes = 0;
    beatsShown = false;
  }
  const bool dropped = droppedInTransfer.load();
  const bool ended = state != ota::RECEIVING;
  if (!dropped && !ended) {
    if ((uint32_t)(nowMs - lookedAt) >= STACK_EVERY_MS) {
      lookedAt = nowMs;
      if (!stackAsked.exchange(true) && !runInBluetooth(lookAtStack)) stackAsked = false;
    }
    const bool quiet = watch.look(dataAt, nowMs);
    longestQuiet = watch.longestMs();
    if (quiet) {
      Serial.printf("[ota] quiet for %u ms at %u/%u: %u probes, %u status reads, queue %u, "
        "encrypted %d, %u packets unsent, stack answered %u ms ago, rssi %d %u ms ago\n", (unsigned)(nowMs - watch.lastMs()), (unsigned)receivedNow.load(), (unsigned)sizeNow.load(),
        (unsigned)probes.load(), (unsigned)(readCount - readsBefore), (unsigned)uxQueueMessagesWaiting(queue),
        stackEncrypted.load(), (unsigned)stackUnsent.load(), (unsigned)(millis() - stackAt.load()), rssiNow.load(), (unsigned)(millis() - rssiAt.load()));
      if (OTA_TRIALS) Serial.printf("[link] status notifications are %s\n", statusCccd && statusCccd->getNotifications() ? "on" : "OFF");
      if (OTA_TRIALS && !beatsShown) printBeats();
      beatsShown = true;
      probeWanted = true;
    }
    if (quiet || (uint32_t)(nowMs - askedAt) >= RSSI_EVERY_MS) {
      askedAt = nowMs;
      esp_bd_addr_t phone;
      portENTER_CRITICAL(&mux);
      memcpy(phone, addrs[ownerConn % MAX_CONN], 6);
      portEXIT_CRITICAL(&mux);
      esp_ble_gap_read_rssi(phone);
    }
    return;
  }
  watching = false;
  over = true;
  if (OTA_TRIALS && dropped && !beatsShown && downReason == 0x08) printBeats();
  Serial.printf("[ota] transfer %s: ", dropped ? "lost its link" : "ended");
  if (dropped) Serial.printf("last chunk %u ms before, ", (unsigned)(droppedAt - watch.lastMs()));
  Serial.printf("longest quiet %u ms, %u probes, %u status reads, encrypted %d, %u packets unsent, longest flash write %u ms, "
    "queue at most %u, rssi %d\n", (unsigned)watch.longestMs(), (unsigned)probes.load(),
    (unsigned)(readCount - readsBefore), stackEncrypted.load(), (unsigned)stackUnsent.load(), (unsigned)flashWorstMs.load(), (unsigned)queueMost.load(), rssiNow.load());
}

// The LE power of one link; -1 when it cannot be read
static int linkPower(uint16_t handle) {
  if (handle > ESP_BLE_PWR_TYPE_CONN_HDL8) return -1;
  return (int)esp_ble_tx_power_get((esp_ble_power_type_t)(ESP_BLE_PWR_TYPE_CONN_HDL0 + handle));
}

static void setLinkPower(uint16_t handle, int level) {
  if (handle > ESP_BLE_PWR_TYPE_CONN_HDL8 || level < 0 || linkPower(handle) == level) return;
  esp_ble_tx_power_set((esp_ble_power_type_t)(ESP_BLE_PWR_TYPE_CONN_HDL0 + handle), (esp_power_level_t)level);
}

Advertising trialLoop() {
  if (!OTA_TRIALS) return ADV_LEAVE;
  printMoments();
  static uint32_t running = 0;   // the number of the transfer whose variant is on, from 1; 0: none
  static int variant = ota::PLAIN;
  static uint32_t got = 0;
  static uint32_t size = 0;
  static uint32_t receivingSince = 0;  // 0: not yet
  static bool cut = false;             // the badge asked for the end of the link, and the stack took the request
  static uint32_t cutTriedAt = 0;      // 0: not yet
  static uint16_t handle = 0;
  static int normalPower = -1;         // the level nobody has set
  static uint16_t clean[ota::NUM_TRIALS] = {};
  static uint16_t total[ota::NUM_TRIALS] = {};
  static uint16_t dead[ota::NUM_TRIALS] = {};
  const uint32_t now = millis();
  if (running == 0) {
    if (!updating) return ADV_LEAVE;
    running = trialCount;
    variant = trialNow;
    got = size = receivingSince = cutTriedAt = 0;
    cut = false;
    longestQuiet = 0;
    handle = handles[ownerConn % MAX_CONN];
    const int slept = variant == ota::NO_SLEEP ? (int)esp_bt_sleep_disable() : 0;
    const int before = linkPower(handle);
    if (normalPower < 0) normalPower = before;
    // Every transfer, not only a strong one: the level belongs to the handle and outlives a link
    setLinkPower(handle, variant == ota::STRONG ? (int)ESP_PWR_LVL_P9 : normalPower);
    static const char *const HOW[] = { "asked for now", "already set", "asked for early", "never asked for" };
    Serial.printf("[ota] trial %u begins: %s (%d), parameters %s, LE power level %d to %d on link %u\n", (unsigned)running,
      ota::trialName((ota::Trial)variant), slept, HOW[trialParameters.load()], before, linkPower(handle), (unsigned)handle);
    return variant == ota::NO_ADVERTISING ? ADV_STOP : ADV_LEAVE;
  }
  if (updating && trialCount == running) {
    const uint32_t bytes = receivedNow.load();
    if (bytes > got) {
      got = bytes;
      size = sizeNow;
    }
    if (otaStateNow.load() != ota::RECEIVING) return ADV_LEAVE;
    if (receivingSince == 0) {
      receivingSince = now ? now : 1;
      return ADV_LEAVE;
    }
    // A short trial ends with its link, so that the next one begins on a new one. The client starts over by itself (G18).
    if (got > 0 && (cutTriedAt == 0 || (uint32_t)(now - cutTriedAt) >= 3000) &&
        ota::cutsTrial(OTA_TRIAL_SECONDS * 1000u, receivingSince, dataAt, now)) {
      cutTriedAt = now ? now : 1;
      esp_bd_addr_t phone;
      portENTER_CRITICAL(&mux);
      memcpy(phone, addrs[ownerConn % MAX_CONN], 6);
      portEXIT_CRITICAL(&mux);
      const esp_err_t r = esp_ble_gap_disconnect(phone);
      if (r == ESP_OK) cut = true;
      Serial.printf("[ota] trial %u: %u s are over, the badge ends the link (%d)\n", (unsigned)running,
        (unsigned)OTA_TRIAL_SECONDS, (int)r);
    }
    return ADV_LEAVE;
  }
  // Over, or the next one has already begun: that one gets its variant in the next round
  const int slept = variant == ota::NO_SLEEP ? (int)esp_bt_sleep_enable() : 0;
  setLinkPower(handle, normalPower);
  const bool whole = size != 0 && got == size;
  const bool died = !whole && downReason == 0x08;  // also when the badge was just about to end the link
  const bool good = (whole || cut) && !died && longestQuiet < 1000;
  total[variant]++;
  if (good) clean[variant]++;
  if (died) dead[variant]++;
  Serial.printf("[ota] trial %u ended: %s, %s after %u/%u (%d), longest quiet %u ms\n", (unsigned)running,
    ota::trialName((ota::Trial)variant), whole ? "complete" : cut && !died ? "time over" : "stopped", (unsigned)got,
    (unsigned)size, slept, (unsigned)longestQuiet.load());
  Serial.printf("[ota] trial %u erases: %u with data, %u of them with unsent packets; waited %u ms in all, %u ms at most, %u given up\n",
    (unsigned)running, (unsigned)erases.load(), (unsigned)erasesUnsent.load(), (unsigned)waitTotalMs.load(), (unsigned)waitMostMs.load(),
    (unsigned)waitsGivenUp.load());
  char line[320];  // in one piece, or lines of other tasks land in it
  int n = snprintf(line, sizeof(line), "[ota] trials clean:");
  for (int t = 0; t < ota::NUM_TRIALS; ++t) {
    if (total[t] && n < (int)sizeof(line)) {
      n += snprintf(line + n, sizeof(line) - n, " %s %u of %u, %u lost;", ota::trialName((ota::Trial)t), clean[t], total[t], dead[t]);
    }
  }
  Serial.printf("%s\n", line);
  running = 0;
  return variant == ota::NO_ADVERTISING ? ADV_START : ADV_LEAVE;
}

void setPlaying(bool p) { playing = p; }

bool active() { return updating; }
bool restarting() { return otaStateNow.load() == ota::DONE; }

Gate::Gate() { xSemaphoreTake(gate, portMAX_DELAY); }
Gate::~Gate() { xSemaphoreGive(gate); }
void Gate::setCalling(bool c) { calling = c; }

uint8_t otaState() { return otaStateNow.load(); }
uint8_t imageState() { return imgState; }

bool picture(uint32_t nowMs, ledfx::Rgb out[ledfx::NUM_LEDS]) {
  uint8_t s = otaStateNow.load();
  ledfx::Rgb off = { 0, 0, 0 };
  if (s == ota::DONE) {
    ledfx::Rgb g = { 0, 120, 0 };
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) out[i] = g;
    return true;
  }
  if (s == ota::ERROR) {
    if ((uint32_t)(nowMs - stateSince.load()) >= 2000) return false;
    ledfx::Rgb r = { 120, 0, 0 };
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) out[i] = r;
    return true;
  }
  if (s != ota::PREPARING && s != ota::RECEIVING && s != ota::VERIFYING) return false;
  uint32_t size = sizeNow.load();
  uint32_t got = receivedNow.load();
  if (OTA_TRIALS && trialNow == ota::STILL_LIGHTS) {  // one picture from BEGIN to the end: no show() in between
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) out[i] = off;
    out[0] = { 0, 60, 120 };
    return true;
  }
  int n = size ? (int)((uint64_t)got * ledfx::NUM_LEDS / size) : 0;
  if (n > ledfx::NUM_LEDS) n = ledfx::NUM_LEDS;
  ledfx::Rgb c = { 0, 60, 120 };
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) out[i] = i < n ? c : off;
  if (n < ledfx::NUM_LEDS && (nowMs % 1000u) < 500u) out[n] = c;
  return true;
}

void advertisingStarted(bool success, uint32_t nowMs) {
  if (success && !advOk.load()) {
    advAt = nowMs;
    advOk = true;
  }
}

void healthLoop(uint32_t nowMs) {
  if (decided) return;
  bool ready = advOk.load() && (uint32_t)(nowMs - advAt.load()) >= READY_LOOP_MS;
  if (usbInstall) {
    // G7: a USB install becomes the valid baseline once it is healthy here
    if (ready && esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
      imgState = 0;
      decided = true;
      refreshInfo();
    }
    return;
  }
  if (pendingVerify) {
    if (ready && updater.confirmed()) {
      if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
        imgState = 0;
        decided = true;
        disableLoopWDT();
        refreshInfo();
      }
      return;
    }
    if ((!ready && nowMs >= READY_DEADLINE_MS) || nowMs >= CONFIRM_DEADLINE_MS) {
      // Back to the previous image; this returns only if there is none to go back to (G8)
      esp_ota_mark_app_invalid_rollback_and_reboot();
      decided = true;
    }
  }
}

}  // namespace otasvc
