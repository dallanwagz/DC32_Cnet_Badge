// Player link: ESP-IDF glue around badge_player (SPEC-PLAYER.md).
#include "player_service.h"

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLE2902.h>
#include <string.h>

namespace playersvc {

namespace {

const char *PLAYER_UUID = "3be38368-8c57-4f88-8836-1d8f82cade6e";
const char *NOW_PLAYING_UUID = "3be38369-8c57-4f88-8836-1d8f82cade6e";
const char *LED_FRAME_UUID = "3be3836a-8c57-4f88-8836-1d8f82cade6e";
const uint32_t SEND_RETRY_MS = 100;         // NA2
const uint32_t SLEEP_NOTIFY_MS = 60000;     // N17
const uint32_t STRAGGLER_MS = 1000;         // NA15
const uint16_t MIN_MTU = 23;

enum { SUB_PLAYER = 1, SUB_NOW = 2, SUB_FRAME = 4 };

// One per connection (NA1), guarded by mux. The Bluetooth task fills it in; loop() sends from it.
struct Link {
  bool used;
  uint16_t connId;
  uint16_t mtu;
  bool congested;
  uint8_t subs;     // SUB_* bits
  uint8_t pending;  // SUB_* bits whose value must still be sent; SUB_FRAME = a new frame subscriber
};

portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
Link links[player::MAX_LINKS] = {};             // guarded by mux
esp_gatt_if_t gattsIf = ESP_GATT_IF_NONE;       // guarded by mux
player::CommandQueue commands;                  // guarded by mux
player::MetadataCollector collector;            // guarded by mux
bool sourceGone = false;                        // guarded by mux; the last source left and none came since
uint32_t sourceGoneAt = 0;                      // guarded by mux
uint8_t playerValue[player::STATE_LEN] = {};    // guarded by mux; read callbacks copy it
uint8_t nowValue[player::NOW_MAX_LEN] = {};     // guarded by mux; zero padded (NA3)
size_t nowLen = 0;                              // written by loop() only

BLECharacteristic *playerChar = NULL, *nowChar = NULL, *frameChar = NULL;
BLE2902 *playerCccd = NULL, *nowCccd = NULL, *frameCccd = NULL;

// loop() only
uint32_t capabilities = 0;
player::SleepTimer timer;
player::FrameScheduler frames;
player::NowPlaying nowPlaying = {};

Link *findLink(uint16_t connId) {  // call with mux held
  for (int i = 0; i < player::MAX_LINKS; ++i) {
    if (links[i].used && links[i].connId == connId) return &links[i];
  }
  return NULL;
}

bool sendTo(const Link &l, esp_gatt_if_t gatts, BLECharacteristic *chr, uint8_t *data, size_t len) {
  size_t most = l.mtu - 3;
  if (len > most) len = most;
  return esp_ble_gatts_send_indicate(gatts, l.connId, chr->getHandle(), len, data, false) == ESP_OK;
}

void markPending(uint8_t bit) {
  portENTER_CRITICAL(&mux);
  for (int i = 0; i < player::MAX_LINKS; ++i) {
    if (links[i].used && (links[i].subs & bit)) links[i].pending |= bit;
  }
  portEXIT_CRITICAL(&mux);
}

// Sends the current value to every link still waiting for it (NA2)
void sendPending(uint8_t bit, BLECharacteristic *chr, uint8_t *data, size_t len) {
  for (int i = 0; i < player::MAX_LINKS; ++i) {
    portENTER_CRITICAL(&mux);
    Link l = links[i];
    esp_gatt_if_t gatts = gattsIf;
    bool due = l.used && !l.congested && (l.pending & bit);
    if (due) links[i].pending &= ~bit;
    portEXIT_CRITICAL(&mux);
    if (!due || sendTo(l, gatts, chr, data, len)) continue;
    portENTER_CRITICAL(&mux);
    if (links[i].used && links[i].connId == l.connId && (links[i].subs & bit)) links[i].pending |= bit;
    portEXIT_CRITICAL(&mux);
  }
}

// Reads copy the guarded value here, in the Bluetooth task, so loop() never touches the library's string (NA3)
class PlayerCallbacks : public BLECharacteristicCallbacks {
  void onRead(BLECharacteristic *chr, esp_ble_gatts_cb_param_t *) override {
    uint8_t buf[player::STATE_LEN];
    portENTER_CRITICAL(&mux);
    memcpy(buf, playerValue, sizeof(buf));
    portEXIT_CRITICAL(&mux);
    chr->setValue(buf, sizeof(buf));
  }
};

class NowPlayingCallbacks : public BLECharacteristicCallbacks {
  void onRead(BLECharacteristic *chr, esp_ble_gatts_cb_param_t *param) override {
    // The rest of a long read must come from the same snapshot (NA3). Core 2.0.12 already calls onRead only for the
    // first part; this keeps it true if that ever changes.
    if (param->read.is_long || param->read.offset != 0) return;
    uint8_t buf[player::NOW_MAX_LEN];
    portENTER_CRITICAL(&mux);
    memcpy(buf, nowValue, sizeof(buf));
    portEXIT_CRITICAL(&mux);
    chr->setValue(buf, sizeof(buf));
  }
};

BLE2902 *addCccd(BLECharacteristic *chr, bool encrypted) {
  BLE2902 *d = new BLE2902();
  if (encrypted) d->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED | ESP_GATT_PERM_WRITE_ENCRYPTED);
  chr->addDescriptor(d);
  return d;
}

void updatePlayer(uint32_t now, const Lights &lights) {
  static bool first = true;
  static uint32_t lastStarts = 0;
  static uint32_t notifiedAt = 0;
  static uint8_t value[player::STATE_LEN] = {};

  player::State s = { capabilities, (uint8_t)timer.state(), timer.secondsLeft(now), timer.minutesSet(),
    lights.dimmedOff, lights.switchedOff, lights.padChanges };
  uint8_t next[player::STATE_LEN];
  player::encodeState(s, next);
  if (first || timer.starts() != lastStarts || memcmp(next, value, sizeof(next)) != 0) {
    // N17: the countdown alone is worth a notification only once a minute
    bool notify = first || next[5] != value[5] || next[8] != value[8] || next[9] != value[9] || next[10] != value[10];
    memcpy(value, next, sizeof(next));
    portENTER_CRITICAL(&mux);
    memcpy(playerValue, next, sizeof(next));
    portEXIT_CRITICAL(&mux);
    if (timer.starts() != lastStarts) notify = true;
    if (s.sleepState == player::SLEEP_RUNNING && (uint32_t)(now - notifiedAt) >= SLEEP_NOTIFY_MS) notify = true;
    if (notify) {
      markPending(SUB_PLAYER);
      notifiedAt = now;
    }
    first = false;
  }
  lastStarts = timer.starts();
  static uint32_t triedAt = 0;
  if ((uint32_t)(now - triedAt) < SEND_RETRY_MS) return;
  triedAt = now;
  sendPending(SUB_PLAYER, playerChar, value, sizeof(value));
}

void updateNowPlaying(uint32_t now, bool sourceConnected) {
  static uint8_t value[player::NOW_MAX_LEN] = {};  // loop()'s copy of nowValue
  player::NowPlaying taken;
  portENTER_CRITICAL(&mux);
  bool changed = collector.take(millis(), &taken);  // not `now`: the callback may have run since loop() read it
  portEXIT_CRITICAL(&mux);
  if (changed) nowPlaying = taken;

  static bool wasConnected = false;
  if (changed || nowLen == 0 || sourceConnected != wasConnected) {
    wasConnected = sourceConnected;
    player::NowPlaying empty = {};
    uint8_t next[player::NOW_MAX_LEN] = {};
    size_t len = player::encodeNowPlaying(sourceConnected ? nowPlaying : empty, next);
    if (len != nowLen || memcmp(next, value, sizeof(next)) != 0) {
      memcpy(value, next, sizeof(next));
      nowLen = len;
      portENTER_CRITICAL(&mux);
      memcpy(nowValue, next, sizeof(next));
      portEXIT_CRITICAL(&mux);
      markPending(SUB_NOW);
    }
  }
  static uint32_t triedAt = 0;
  if ((uint32_t)(now - triedAt) < SEND_RETRY_MS) return;
  triedAt = now;
  sendPending(SUB_NOW, nowChar, value, nowLen);
}

}  // namespace

// Bluetooth task. Runs after the BLE library has handled the event.
void gattsEvent(esp_gatts_cb_event_t event, esp_gatt_if_t gatts_if, esp_ble_gatts_cb_param_t *param) {
  if (event == ESP_GATTS_CONNECT_EVT) {
    portENTER_CRITICAL(&mux);
    gattsIf = gatts_if;
    Link *l = findLink(param->connect.conn_id);
    for (int i = 0; l == NULL && i < player::MAX_LINKS; ++i) {
      if (!links[i].used) l = &links[i];
    }
    if (l != NULL) {
      Link fresh = { true, param->connect.conn_id, MIN_MTU, false, 0, 0 };
      *l = fresh;
    }
    portEXIT_CRITICAL(&mux);
  } else if (event == ESP_GATTS_DISCONNECT_EVT) {
    portENTER_CRITICAL(&mux);
    Link *l = findLink(param->disconnect.conn_id);
    if (l != NULL) l->used = false;
    portEXIT_CRITICAL(&mux);
  } else if (event == ESP_GATTS_MTU_EVT) {
    portENTER_CRITICAL(&mux);
    Link *l = findLink(param->mtu.conn_id);
    if (l != NULL) l->mtu = param->mtu.mtu;
    portEXIT_CRITICAL(&mux);
  } else if (event == ESP_GATTS_CONGEST_EVT) {
    portENTER_CRITICAL(&mux);
    Link *l = findLink(param->congest.conn_id);
    if (l != NULL) l->congested = param->congest.congested;
    portEXIT_CRITICAL(&mux);
  } else if (event == ESP_GATTS_CONF_EVT) {
    // A notification can still fail after the send call accepted it: queue the value again (NA14).
    // "Congested" means it was taken, and the next one must wait.
    if (param->conf.status == ESP_GATT_OK || param->conf.status == ESP_GATT_CONGESTED) return;
    uint8_t bit = param->conf.handle == playerChar->getHandle() ? SUB_PLAYER
                : param->conf.handle == nowChar->getHandle() ? SUB_NOW : 0;
    portENTER_CRITICAL(&mux);
    Link *l = findLink(param->conf.conn_id);
    if (l != NULL) l->pending |= l->subs & bit;
    portEXIT_CRITICAL(&mux);
  } else if (event == ESP_GATTS_WRITE_EVT && !param->write.is_prep && param->write.len == 2) {
    // An encrypted CCCD only gets here from an encrypted link: the stack checks its permission first
    uint8_t bit = param->write.handle == playerCccd->getHandle() ? SUB_PLAYER
                : param->write.handle == nowCccd->getHandle() ? SUB_NOW
                : param->write.handle == frameCccd->getHandle() ? SUB_FRAME : 0;
    if (bit == 0) return;
    bool on = param->write.value[0] & 1;
    portENTER_CRITICAL(&mux);
    Link *l = findLink(param->write.conn_id);
    if (l != NULL) {
      l->subs = on ? l->subs | bit : l->subs & ~bit;
      l->pending = on ? l->pending | bit : l->pending & ~bit;
    }
    portEXIT_CRITICAL(&mux);
  }
}

void begin(BLEService *service, uint32_t caps) {
  capabilities = caps;
  playerChar = service->createCharacteristic(PLAYER_UUID,
    BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  playerChar->setAccessPermissions(ESP_GATT_PERM_READ);
  playerCccd = addCccd(playerChar, false);
  playerChar->setCallbacks(new PlayerCallbacks());

  nowChar = service->createCharacteristic(NOW_PLAYING_UUID,
    BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  nowChar->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED);
  nowCccd = addCccd(nowChar, true);
  nowChar->setCallbacks(new NowPlayingCallbacks());

  frameChar = service->createCharacteristic(LED_FRAME_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  frameChar->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED);
  frameCccd = addCccd(frameChar, true);

  // Valid values before the first read
  updatePlayer(millis(), Lights());
  updateNowPlaying(millis(), false);
}

void queueCommand(uint16_t connId, const uint8_t *data, size_t len) {
  player::Command c;
  if (!player::parseCommand(data, len, &c)) return;
  c.connId = connId;
  portENTER_CRITICAL(&mux);
  commands.push(c);
  portEXIT_CRITICAL(&mux);
}

bool nextCommand(uint32_t nowMs, player::Command *out) {
  portENTER_CRITICAL(&mux);
  bool got = commands.pop(nowMs, out);
  portEXIT_CRITICAL(&mux);
  return got;
}

void metadata(uint8_t id, const uint8_t *text) {
  portENTER_CRITICAL(&mux);
  uint32_t now = millis();
  bool straggler = sourceGone && (uint32_t)(now - sourceGoneAt) < STRAGGLER_MS;
  if (!straggler) collector.attribute(id, (const char *)text, now);
  portEXIT_CRITICAL(&mux);
}

void sourceDisconnected() {
  portENTER_CRITICAL(&mux);
  collector.clear();
  sourceGone = true;
  sourceGoneAt = millis();
  portEXIT_CRITICAL(&mux);
}

void sourceConnected() {
  portENTER_CRITICAL(&mux);
  sourceGone = false;
  portEXIT_CRITICAL(&mux);
}

player::SleepTimer &sleepTimer() { return timer; }

void loop(uint32_t nowMs, bool sourceConnected, const Lights &lights) {
  updatePlayer(nowMs, lights);
  updateNowPlaying(nowMs, sourceConnected);
}

void frameShown(uint32_t nowMs, const ledfx::Rgb frame[ledfx::NUM_LEDS], bool paused) {
  if (paused) return;
  uint32_t eligible = 0;
  uint32_t fresh = 0;
  Link copy[player::MAX_LINKS];
  portENTER_CRITICAL(&mux);
  esp_gatt_if_t gatts = gattsIf;
  for (int i = 0; i < player::MAX_LINKS; ++i) {
    Link &l = links[i];
    if (l.pending & SUB_FRAME) fresh |= 1u << i;
    l.pending &= ~SUB_FRAME;
    if (l.used && (l.subs & SUB_FRAME) && !l.congested && l.mtu >= player::FRAME_LEN + 3) eligible |= 1u << i;
    copy[i] = l;
  }
  portEXIT_CRITICAL(&mux);
  for (int i = 0; i < player::MAX_LINKS; ++i) {
    if (fresh & (1u << i)) frames.reset(i);
  }
  if (eligible == 0) return;
  uint8_t value[player::FRAME_LEN];
  player::encodeFrame(frame, value);
  int i = frames.pick(nowMs, eligible, value);
  if (i >= 0 && !sendTo(copy[i], gatts, frameChar, value, sizeof(value))) frames.reset(i);
}

}  // namespace playersvc
