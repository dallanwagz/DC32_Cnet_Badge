// Firmware updates over BLE: ESP-IDF glue around badge_ota (SPEC-OTA.md, amendments G1..G12).
#include "ota_service.h"

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLE2902.h>
#include <atomic>
#include <string.h>
#include "esp_bt.h"
#include "esp_ota_ops.h"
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
    // Erase each sector just before it is written instead of the whole image up front: a multi-second erase
    // starves Bluetooth and the phone drops the link (G14, found on the badge).
    return esp_ota_begin(target_, OTA_WITH_SEQUENTIAL_WRITES, &handle_) == ESP_OK ? 0 : 1;
  }
  int write(const uint8_t *data, size_t len) override {
    return esp_ota_write(handle_, data, len) == ESP_OK ? 0 : 1;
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
  }
}

// G2: every flash call happens here, in order.
void otaTask(void *) {
  Req req;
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
          if (OTA_TRIALS && !wasActive) trialNow = ota::trialFor(OTA_TRIALS, trialCount++);
          updating = true;
        }
        xSemaphoreGive(gate);
        if (!wasActive && updater.active() && calling) Serial.println("[ota] waits for the end of a call");
        if (!wasActive && updater.active()) {
          // G15: a long supervision timeout and a steady interval for the transfer, so short stalls while
          // flash is written do not drop the link (Apple's limits: interval >= 15 ms, timeout <= 6 s).
          esp_ble_conn_update_params_t p;
          ownerConn = req.connId;
          portENTER_CRITICAL(&mux);
          memcpy(p.bda, addrs[req.connId % MAX_CONN], 6);
          portEXIT_CRITICAL(&mux);
          p.min_int = 12;    // 15 ms
          p.max_int = 24;    // 30 ms
          p.latency = 0;
          p.timeout = 600;   // 6 s
          esp_err_t r = esp_ble_gap_update_conn_params(&p);
          Serial.printf("[ota] asked for 15-30 ms interval, 6 s timeout: %d\n", (int)r);
        }
      }
      else if (req.kind == REQ_DATA) {
        updater.data(link, req.buf, req.len, now);
        const uint32_t took = millis() - now;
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
    updater.tick(playing.load(), millis(), calling.load());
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

void linkUp(uint16_t connId, const uint8_t bda[6]) {
  portENTER_CRITICAL(&mux);
  generations[connId % MAX_CONN]++;
  memcpy(addrs[connId % MAX_CONN], bda, 6);
  portEXIT_CRITICAL(&mux);
}

void linkDown(uint16_t connId) {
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
  }
  const bool dropped = droppedInTransfer.load();
  const bool ended = state != ota::RECEIVING;
  if (!dropped && !ended) {
    if ((uint32_t)(nowMs - lookedAt) >= STACK_EVERY_MS) {
      lookedAt = nowMs;
      if (!stackAsked.exchange(true) && !runInBluetooth(lookAtStack)) stackAsked = false;
    }
    const bool quiet = watch.look(dataAt, nowMs);
    if (quiet) {
      Serial.printf("[ota] quiet for %u ms at %u/%u: %u probes, %u status reads, queue %u, "
        "encrypted %d, %u packets unsent, stack answered %u ms ago, rssi %d %u ms ago\n", (unsigned)(nowMs - watch.lastMs()), (unsigned)receivedNow.load(), (unsigned)sizeNow.load(),
        (unsigned)probes.load(), (unsigned)(readCount - readsBefore), (unsigned)uxQueueMessagesWaiting(queue),
        stackEncrypted.load(), (unsigned)stackUnsent.load(), (unsigned)(millis() - stackAt.load()), rssiNow.load(), (unsigned)(millis() - rssiAt.load()));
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
  Serial.printf("[ota] transfer %s: ", dropped ? "lost its link" : "ended");
  if (dropped) Serial.printf("last chunk %u ms before, ", (unsigned)(droppedAt - watch.lastMs()));
  Serial.printf("longest quiet %u ms, %u probes, %u status reads, encrypted %d, %u packets unsent, longest flash write %u ms, "
    "queue at most %u, rssi %d\n", (unsigned)watch.longestMs(), (unsigned)probes.load(),
    (unsigned)(readCount - readsBefore), stackEncrypted.load(), (unsigned)stackUnsent.load(), (unsigned)flashWorstMs.load(), (unsigned)queueMost.load(), rssiNow.load());
}

Advertising trialLoop() {
  if (!OTA_TRIALS) return ADV_LEAVE;
  static uint32_t running = 0;   // the number of the transfer whose variant is on, from 1; 0: none
  static int variant = ota::PLAIN;
  static uint32_t got = 0;
  static uint32_t size = 0;
  if (running == 0) {
    if (!updating) return ADV_LEAVE;
    running = trialCount;
    variant = trialNow;
    got = size = 0;
    const int slept = variant == ota::NO_SLEEP ? (int)esp_bt_sleep_disable() : 0;
    Serial.printf("[ota] trial %u begins: %s (%d)\n", (unsigned)running, ota::trialName((ota::Trial)variant), slept);
    return variant == ota::NO_ADVERTISING ? ADV_STOP : ADV_LEAVE;
  }
  if (updating && trialCount == running) {
    const uint32_t now = receivedNow.load();
    if (now > got) {
      got = now;
      size = sizeNow;
    }
    return ADV_LEAVE;
  }
  // Over, or the next one has already begun: that one gets its variant in the next round
  const int slept = variant == ota::NO_SLEEP ? (int)esp_bt_sleep_enable() : 0;
  Serial.printf("[ota] trial %u ended: %s, %s after %u/%u (%d)\n", (unsigned)running, ota::trialName((ota::Trial)variant),
    size != 0 && got == size ? "complete" : "stopped", (unsigned)got, (unsigned)size, slept);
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
