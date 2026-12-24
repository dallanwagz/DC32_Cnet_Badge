// One-step audio pairing: ESP-IDF glue around badge_pair (SPEC-PAIR.md).
#include "pair_service.h"

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLE2902.h>
#include <string.h>
#include <atomic>
#include "esp_attr.h"
#include "mbedtls/aes.h"
#include "bt_task.h"

// The security settings Bluedroid reads for every pairing (F5): tBTE_APPL_CFG in the SDK's bte_appl.h, eight bytes.
// Not in a public header, so takeOverClassicEvents() checks its content before anything writes to it (K4).
extern "C" uint8_t bte_appl_cfg[pairing::SDK_CONFIG_LEN];

// What the stack last told the controller about answering Classic calls and searches (btm_inq.c). Only read, for the log.
extern "C" uint16_t BTM_ReadConnectability(uint16_t *window, uint16_t *interval);
extern "C" uint16_t BTM_ReadDiscoverability(uint16_t *window, uint16_t *interval);

// BTA's own way to end a Classic link: posts a message to the Bluetooth task and returns. The public API can only end
// audio; the link below it would outlive the restart (K33). Transport 1 is Classic.
extern "C" void BTA_DmCloseACL(uint8_t bda[6], uint8_t removeDevice, uint8_t transport);

// Whether a link is up (stack/btm_api.h). Only for Bluedroid's own task, which owns the list. Transport 1 is Classic.
extern "C" uint8_t BTM_IsAclConnectionUp(uint8_t bda[6], uint8_t transport);

// Bluedroid's bond store (btc_ble_storage.h, btc_storage.h). Each takes the store's own lock and may write flash: loop()
// only. They leave the keys in memory alone, which the public calls do not (F14). `addr` is a bt_bdaddr_t.
extern "C" int btc_storage_remove_ble_dev_type(uint8_t *addr, bool flush);
extern "C" int btc_storage_remove_remote_addr_type(uint8_t *addr, bool flush);
extern "C" int btc_storage_remove_ble_dev_auth_mode(uint8_t *addr, bool flush);
extern "C" int btc_storage_remove_ble_bonding_keys(uint8_t *addr);  // writes
extern "C" int btc_storage_remove_bonded_device(uint8_t *addr);     // Classic; writes
// What Bluedroid runs at its start: posts every stored LE bond to its own task (K36, K40)
extern "C" int btc_storage_load_bonded_ble_devices(void);

// K33: LINK_MARK while a Classic link is up. Survives a reset; after a power cut it holds anything.
const uint32_t LINK_MARK = 0x4C494E4B;
RTC_NOINIT_ATTR uint32_t linkMark;

namespace pairsvc {

namespace {

const char *AUDIO_LINK_UUID = "3be3836b-8c57-4f88-8836-1d8f82cade6e";
const int MAX_LINKS = 4;
const int MAX_BONDS = 16;
const uint32_t OFFER_LIMIT_MS = 35000;   // K5; SMP itself gives up after 30 s
const uint32_t LOOK_AGAIN_MS = 500;      // the stack stores some bonds just after it reports them
const uint32_t SEND_RETRY_MS = 100;
const uint32_t FORGET_LOOK_MS = 50;
const uint32_t LINK_LOOK_MS = 500;       // K35
const uint32_t LINK_LOOK_CLOSING_MS = 50;
const uint32_t QUIET_MS = 300;           // K38, K40: the stack cleans up just after a link has gone

struct Link {
  bool used;
  uint16_t connId;
  uint8_t addr[6];
  bool congested;
  bool subscribed;
  bool pending;                             // the value must still be sent
  uint8_t value[pairing::AUDIO_LINK_LEN];   // what a read answers
  bool secure;                              // encrypted
  bool asked;                               // it sent a pairing request
  bool known;                               // K37, K38: its address belongs to the LE bond of this phone:
  uint8_t identity[6];
  uint8_t irk[16];
};

struct Identity {  // loop() only, one per link
  bool known;
  bool keyStored;
  uint8_t addr[6];
};

portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
Link links[MAX_LINKS] = {};                 // guarded by mux
pairing::ClassicLinks classicPeers;         // guarded by mux
uint8_t wentDown[6] = {};                   // guarded by mux; the last link that did, for the log
esp_gatt_if_t gatts = ESP_GATT_IF_NONE;     // guarded by mux
esp_a2d_connection_state_t audio = ESP_A2D_CONNECTION_STATE_DISCONNECTED;  // guarded by mux
uint8_t audioPeer[6] = {};                  // guarded by mux
uint32_t offeredAt = 0;                     // guarded by mux
uint8_t offeredTo[6] = {};                  // Bluetooth task only
bool offerIsNew = false;                    // Bluetooth task only: the address follows in the same event
bool audioCameUp = false, audioWentDown = false;  // guarded by mux; for the pager
bool callCameUp = false, callWentDown = false;    // guarded by mux; the same for the reconnector
bool recordPending = false;                 // guarded by mux; audioPhone has had audio (K26)
uint8_t audioPhone[6] = {};                 // guarded by mux
pairing::StalePhones stale;                 // guarded by mux (K37)
bool staleChanged = false;                  // guarded by mux: not in flash yet
bool deadPending = false;                   // guarded by mux; deadPhone paired, but its Classic key is stale (K37)
uint8_t deadPhone[6] = {};                  // guarded by mux
bool freshPending = false;                  // guarded by mux; fresh has just paired (K36)
uint8_t fresh[6] = {};                      // guarded by mux
pairing::Bond bondCopy[MAX_BONDS];          // guarded by mux: the LE bonds, for a link that comes in
int bondCopies = 0;                         // guarded by mux
uint8_t undoPhone[6] = {};                  // guarded by mux (K38)
uint8_t replaceOf[6] = {};                  // Bluetooth task only: whose Classic key the offer may replace (K38)...
uint8_t replaceIrk[16] = {};                // ...and how that phone proves it is the one
bool replaces = false;                      // Bluetooth task only

std::atomic<bool> sdkKnown(false);
std::atomic<bool> granted(false);           // a pairing the window let in is running
std::atomic<bool> offered(false);           // ...and it was offered the audio key
std::atomic<bool> failedInWindow(false);
std::atomic<int> failures(0);               // offered pairings that failed in a row (K39)
std::atomic<bool> keysCame(false);          // the running pairing got as far as the keys
std::atomic<bool> undoing(false);           // K38: a pairing is being taken back
std::atomic<bool> reloadLe(false);          // K40
std::atomic<bool> pageRunning(false);       // written by loop()
std::atomic<bool> reconnectRunning(false);  // written by loop(): the badge calls the last phone by itself
std::atomic<bool> classicRefused(false);    // a Classic authentication failed
std::atomic<int> classicLinks(0);           // classicPeers.count()
std::atomic<int> linksDown(0);              // K35, not printed yet
std::atomic<bool> looking(false);           // lookAtLinks() is on its way
std::atomic<int> lateCalls(0);              // K31, not printed yet
std::atomic<bool> bondsChanged(true);
std::atomic<bool> wantConnectable(false);
std::atomic<bool> forgetRuns(false);        // written by loop()
std::atomic<bool> closing(false);           // written by loop(): the badge is about to restart (K33)

esp_bt_gap_cb_t nextClassic = NULL;
BLECharacteristic *chr = NULL;
BLE2902 *cccd = NULL;
Identity identities[MAX_LINKS] = {};
pairing::Pager pager;
pairing::Forgetter forgetter;               // loop() only
pairing::Reconnector reconnector;           // loop() only
bool heldBefore = false;                    // setup() only: a Classic link was up when the badge restarted (K33)
bool lastKnown = false;                     // loop() only: the phone that had audio last
uint8_t lastPhone[6] = {};

#define ADDR "%02x:%02x:%02x:%02x:%02x:%02x"
#define ADDR_ARGS(a) (a)[0], (a)[1], (a)[2], (a)[3], (a)[4], (a)[5]

Link *findLink(uint16_t connId) {  // call with mux held
  for (int i = 0; i < MAX_LINKS; ++i) {
    if (links[i].used && links[i].connId == connId) return &links[i];
  }
  return NULL;
}

// The count, and the mark of K33, follow the table. Returns false when nothing changed.
bool noteClassicLink(const uint8_t addr[6], bool up) {
  portENTER_CRITICAL(&mux);
  bool changed = true;
  if (up) classicPeers.up(addr);
  else changed = classicPeers.down(addr);
  classicLinks = classicPeers.count();
  linkMark = classicLinks != 0 ? LINK_MARK : 0;
  portEXIT_CRITICAL(&mux);
  return changed;
}

// K35, in Bluedroid's task: which links has the stack dropped? It reports none of them (F12).
void lookAtLinks(void *) {
  for (int i = 0; i < pairing::ClassicLinks::MAX; ++i) {
    uint8_t addr[6];
    portENTER_CRITICAL(&mux);
    const bool used = classicPeers.at(i, addr);
    portEXIT_CRITICAL(&mux);
    if (!used || BTM_IsAclConnectionUp(addr, 1) || !noteClassicLink(addr, false)) continue;
    portENTER_CRITICAL(&mux);
    memcpy(wentDown, addr, 6);
    portEXIT_CRITICAL(&mux);
    linksDown++;
  }
  looking = false;
}

void watchClassicLinks(uint32_t nowMs) {  // loop()
  static uint32_t lookedAt = 0;
  if (linksDown.exchange(0) > 0) {
    uint8_t a[6];
    portENTER_CRITICAL(&mux);
    memcpy(a, wentDown, 6);
    portEXIT_CRITICAL(&mux);
    Serial.printf("[pair] Classic link down, " ADDR ", %d left\n", ADDR_ARGS(a), classicLinks.load());
  }
  if (classicLinks == 0 || (uint32_t)(nowMs - lookedAt) < (closing ? LINK_LOOK_CLOSING_MS : LINK_LOOK_MS)) return;
  lookedAt = nowMs;
  if (!looking.exchange(true) && !runInBluetooth(lookAtLinks)) looking = false;
}

const char *keyName(esp_ble_key_type_t type) {
  switch (type) {
    case ESP_LE_KEY_PENC: return "phone's encryption key";
    case ESP_LE_KEY_PID: return "phone's identity";
    case ESP_LE_KEY_PCSRK: return "phone's signing key";
    case ESP_LE_KEY_PLK: return "phone's link key";
    case ESP_LE_KEY_LLK: return "badge's link key";
    case ESP_LE_KEY_LENC: return "badge's encryption key";
    case ESP_LE_KEY_LID: return "badge's identity";
    case ESP_LE_KEY_LCSRK: return "badge's signing key";
    default: return "other key";
  }
}

void aes128(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
  mbedtls_aes_context ctx;
  mbedtls_aes_init(&ctx);
  if (mbedtls_aes_setkey_enc(&ctx, key, 128) != 0 || mbedtls_aes_crypt_ecb(&ctx, MBEDTLS_AES_ENCRYPT, in, out) != 0) {
    memset(out, 0, 16);
  }
  mbedtls_aes_free(&ctx);
}

// The offered pairing failed (K3, K39)
void offerFailed() {
  if (pairing::withdrawsOffer(keysCame, ++failures)) failedInWindow = true;
}

// Classic GAP events (Bluetooth task). The A2DP library gets them too.
void classicEvent(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param) {
  if (event == ESP_BT_GAP_AUTH_CMPL_EVT) {
    const uint8_t *a = param->auth_cmpl.bda;
    if (param->auth_cmpl.stat != ESP_BT_STATUS_SUCCESS) {
      Serial.printf("[pair] Classic authentication failed, " ADDR ", status %d\n", ADDR_ARGS(a), (int)param->auth_cmpl.stat);
      classicRefused = true;
      reloadLe = true;  // K40
    } else if (offered) {
      // Derived keys are reported here before the LE pairing ends. Classic answers nobody meanwhile (K5), unless a
      // link was coming up at that very moment.
      Serial.printf("[pair] Classic key stored for " ADDR ", %s\n", ADDR_ARGS(a),
        classicLinks == 0 ? "derived from the LE pairing" : "WARNING: during an LE pairing, with a Classic link up");
    } else {
      Serial.printf("[pair] Classic paired with " ADDR "\n", ADDR_ARGS(a));
    }
    bondsChanged = true;
  } else if (event == ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT) {
    const bool up = param->acl_conn_cmpl_stat.stat == ESP_BT_STATUS_HCI_SUCCESS;  // HCI codes have their own base
    if (up) {
      noteClassicLink(param->acl_conn_cmpl_stat.bda, true);
    }
    Serial.printf("[pair] Classic link %s, " ADDR ", status 0x%x\n", up ? "up" : "failed",
      ADDR_ARGS(param->acl_conn_cmpl_stat.bda), (unsigned)param->acl_conn_cmpl_stat.stat);
  } else if (event == ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT) {
    noteClassicLink(param->acl_disconn_cmpl_stat.bda, false);
    Serial.printf("[pair] Classic link down, " ADDR ", reason 0x%x\n",
      ADDR_ARGS(param->acl_disconn_cmpl_stat.bda), (unsigned)param->acl_disconn_cmpl_stat.reason);
  } else if (event == ESP_BT_GAP_REMOVE_BOND_DEV_COMPLETE_EVT) {
    Serial.printf("[pair] Classic bond removed, " ADDR ", status %d\n",
      ADDR_ARGS(param->remove_bond_dev_cmpl.bda), (int)param->remove_bond_dev_cmpl.status);
    bondsChanged = true;
  }
  if (nextClassic != NULL) nextClassic(event, param);
}

class AudioLinkCallbacks : public BLECharacteristicCallbacks {
  void onRead(BLECharacteristic *c, esp_ble_gatts_cb_param_t *param) override {
    uint8_t buf[pairing::AUDIO_LINK_LEN];
    const pairing::AudioLink nothing = {};
    pairing::encodeAudioLink(nothing, buf);
    portENTER_CRITICAL(&mux);
    const Link *l = findLink(param->read.conn_id);
    if (l != NULL) memcpy(buf, l->value, sizeof(buf));
    portEXIT_CRITICAL(&mux);
    c->setValue(buf, sizeof(buf));
  }
};

// The LE bonds in flash, newest first (F13). Only public identities: no other can have an audio key.
int leBondList(pairing::Bond out[MAX_BONDS]) {
  static esp_ble_bond_dev_t list[MAX_BONDS];  // loop() only
  memset(list, 0, sizeof(list));  // the stack only adds bits to key_mask
  int count = MAX_BONDS;
  const int stored = esp_ble_get_bond_device_num();
  if (stored <= 0 || esp_ble_get_bond_device_list(&count, list) != ESP_OK) {
    portENTER_CRITICAL(&mux);
    bondCopies = 0;
    portEXIT_CRITICAL(&mux);
    return 0;
  }
  if (count > stored) count = stored;
  for (int i = 0; i < count; ++i) {
    const esp_ble_pid_keys_t &pid = list[i].bond_key.pid_key;
    memcpy(out[i].addr, list[i].bd_addr, 6);
    out[i].hasIdentity = (list[i].bond_key.key_mask & ESP_LE_KEY_PID) && pid.addr_type == BLE_ADDR_TYPE_PUBLIC;
    memcpy(out[i].identity, pid.static_addr, 6);
    memcpy(out[i].irk, pid.irk, 16);
  }
  memset(list, 0, sizeof(list));  // keys
  portENTER_CRITICAL(&mux);
  memcpy(bondCopy, out, (size_t)count * sizeof(out[0]));
  bondCopies = count;
  portEXIT_CRITICAL(&mux);
  return count;
}

// Which phone is behind each link, and whether it has a Classic key. Reads the stack's bond lists.
void lookUpIdentities(const Link copy[MAX_LINKS]) {
  static pairing::Bond le[MAX_BONDS];
  static esp_bd_addr_t classic[MAX_BONDS];
  static uint16_t toldConn[MAX_LINKS];
  static bool told[MAX_LINKS] = {};
  int classicCount = MAX_BONDS;
  const int leCount = leBondList(le);
  if (esp_bt_gap_get_bond_device_num() <= 0 || esp_bt_gap_get_bond_device_list(&classicCount, classic) != ESP_OK) {
    classicCount = 0;
  }
  for (int i = 0; i < MAX_LINKS; ++i) {
    Identity id = {};
    const int b = copy[i].used ? pairing::bondOf(le, leCount, copy[i].addr, aes128) : -1;
    if (b >= 0 && le[b].hasIdentity) {
      id.known = true;
      memcpy(id.addr, le[b].identity, 6);
      portENTER_CRITICAL(&mux);
      Link &l = links[i];
      if (l.used && l.connId == copy[i].connId && !l.known) {
        memcpy(l.identity, le[b].identity, 6);
        memcpy(l.irk, le[b].irk, 16);
        l.known = true;
      }
      portEXIT_CRITICAL(&mux);
    }
    if (!copy[i].used) {
      told[i] = false;
    } else if (!told[i] || toldConn[i] != copy[i].connId) {  // K42
      told[i] = true;
      toldConn[i] = copy[i].connId;
      if (id.known) Serial.printf("[pair] LE link from " ADDR ", the phone " ADDR "\n", ADDR_ARGS(copy[i].addr), ADDR_ARGS(id.addr));
      else Serial.printf("[pair] LE link from " ADDR ", no bond here\n", ADDR_ARGS(copy[i].addr));
    }
    for (int c = 0; id.known && c < classicCount; ++c) {
      if (memcmp(classic[c], id.addr, 6) == 0) id.keyStored = true;
    }
    identities[i] = id;
  }
}

}  // namespace

void takeOverClassicEvents(esp_bt_gap_cb_t next) {
  nextClassic = next;
  heldBefore = linkMark == LINK_MARK;
  linkMark = 0;
  // Before BLEDevice::init(), which already changes one of these values
  sdkKnown = pairing::knownSdkConfig(bte_appl_cfg);
  Serial.printf("[pair] one-step pairing %s\n", sdkKnown ? "ready" : "off: unknown SDK configuration");
  if (esp_bt_gap_register_callback(classicEvent) != ESP_OK) Serial.println("[pair] no Classic events");
}

uint8_t begin(BLEService *service) {
  chr = service->createCharacteristic(AUDIO_LINK_UUID,
    BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  chr->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED);
  cccd = new BLE2902();
  cccd->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED | ESP_GATT_PERM_WRITE_ENCRYPTED);
  chr->addDescriptor(cccd);
  chr->setCallbacks(new AudioLinkCallbacks());

  // The public API can only take bits away (F5), so the link-key bit must survive it; grantPairing() then sets both
  // bytes before every pairing, and nothing pairs without passing there.
  return sdkKnown ? pairing::KEYS_WITH_AUDIO : pairing::KEYS_LE;
}

bool usable() { return sdkKnown; }

bool grantPairing(bool windowOpen) {
  windowOpen = windowOpen && !forgetRuns && !undoing;  // K6, K38
  pairing::OfferInputs in;
  // Bluedroid runs one pairing at a time. Should a request still come in the middle of an offered one, it gets no key,
  // and the first keeps its protection (K5).
  const bool running = offered;
  in.usable = sdkKnown;
  in.windowOpen = windowOpen;
  in.failed = failedInWindow || running;
  in.classicBonds = esp_bt_gap_get_bond_device_num();
  in.classicLinks = classicLinks;
  // The request comes without an address here, so it is only clear who asks when a single link is not encrypted (K38)
  int open = 0;
  Link asking = {};
  portENTER_CRITICAL(&mux);
  in.audioIdle = audio == ESP_A2D_CONNECTION_STATE_DISCONNECTED;
  if (!running) offeredAt = millis();
  for (int i = 0; i < MAX_LINKS; ++i) {
    if (!links[i].used || links[i].secure) continue;
    ++open;
    asking = links[i];
  }
  portEXIT_CRITICAL(&mux);
  esp_bd_addr_t theirs;
  int one = 1;
  in.bondIsTheirs = open == 1 && asking.known && in.classicBonds == 1 &&
    esp_bt_gap_get_bond_device_list(&one, &theirs) == ESP_OK && one == 1 && memcmp(theirs, asking.identity, 6) == 0;
  const pairing::Offer offer = pairing::offerAudioKey(in);
  if (sdkKnown) {
    bte_appl_cfg[pairing::SDK_INIT_KEYS] = pairing::keysFor(offer);
    bte_appl_cfg[pairing::SDK_RESP_KEYS] = pairing::keysFor(offer);
  }
  granted = windowOpen || running;
  offerIsNew = offer == pairing::OFFER_YES;
  if (!running) {
    keysCame = false;
    replaces = offerIsNew && in.bondIsTheirs;
    memcpy(replaceOf, asking.identity, 6);
    memcpy(replaceIrk, asking.irk, 16);
  }
  // K5: nobody pairs over Classic until this pairing is over
  if (offerIsNew) offered = true;
  if (offerIsNew) esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
  Serial.printf("[pair] LE pairing request %s%s%s\n", windowOpen ? "granted " : "", pairing::offerText(offer),
    offerIsNew && in.bondIsTheirs ? ", in place of the old one of " : "");
  if (offerIsNew && in.bondIsTheirs) Serial.printf("[pair] ... " ADDR "\n", ADDR_ARGS(asking.identity));
  return windowOpen;
}

void pairingEnded(const esp_ble_auth_cmpl_t &info) {
  // Also raised when a paired phone comes back and only the encryption starts
  bool another = false;  // a known phone that came back while a new one pairs
  if (offered && memcmp(info.bd_addr, offeredTo, 6) != 0) {
    portENTER_CRITICAL(&mux);
    for (int i = 0; i < MAX_LINKS; ++i) another = another || (links[i].used && memcmp(links[i].addr, info.bd_addr, 6) == 0);
    portEXIT_CRITICAL(&mux);
  }
  const bool ends = !offered || pairing::endsOffer(info.bd_addr, offeredTo, another);
  const bool wasGranted = granted;
  const bool wasOffered = ends && offered.exchange(false);  // loop() may have ended it already
  const bool paired = info.success && wasGranted && ends;
  uint32_t took;
  portENTER_CRITICAL(&mux);
  took = millis() - offeredAt;
  for (int i = 0; i < MAX_LINKS; ++i) {
    Link &l = links[i];
    if (!l.used || memcmp(l.addr, info.bd_addr, 6) != 0) continue;
    l.secure = info.success;
    if (l.asked && l.known) {  // K37: it had a bond here and asked from scratch
      if (!info.success) {
        staleChanged = stale.add(l.identity) || staleChanged;
      } else if (paired && !wasOffered) {
        deadPending = true;
        memcpy(deadPhone, l.identity, 6);
      }
    }
    l.asked = false;
  }
  if (paired) {
    freshPending = true;
    memcpy(fresh, info.bd_addr, 6);
  }
  portEXIT_CRITICAL(&mux);
  if (info.success) {
    Serial.printf("[pair] LE link secure, " ADDR ", %s\n", ADDR_ARGS(info.bd_addr),
      paired ? "newly paired" : "known phone");
  } else {
    Serial.printf("[pair] LE pairing or encryption failed, " ADDR ", reason 0x%x (%s), %u.%u s after the request, %s\n",
      ADDR_ARGS(info.bd_addr), (unsigned)info.fail_reason, pairing::failText(info.fail_reason), (unsigned)(took / 1000),
      (unsigned)(took / 100 % 10), keysCame ? "after the keys came" : "no keys yet");
    if (wasOffered) offerFailed();
  }
  bondsChanged = true;
  if (!ends) return;
  if (wasGranted && (paired || !wasOffered)) failures = 0;  // it worked, or it failed without the audio key as well (K39)
  // K12; and an offered pairing is over, however it ended (K5)
  if (paired || wasOffered) wantConnectable = true;
  granted = false;
}

void gapEvent(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
  if (event == ESP_GAP_BLE_SEC_REQ_EVT) {
    portENTER_CRITICAL(&mux);
    for (int i = 0; i < MAX_LINKS; ++i) {
      if (links[i].used && memcmp(links[i].addr, param->ble_security.ble_req.bd_addr, 6) == 0) links[i].asked = true;
    }
    portEXIT_CRITICAL(&mux);
  }
  if (event == ESP_GAP_BLE_SEC_REQ_EVT && offerIsNew) {  // grantPairing() has just answered it, without an address
    memcpy(offeredTo, param->ble_security.ble_req.bd_addr, 6);
    offerIsNew = false;
  }
  if (event == ESP_GAP_BLE_REMOVE_BOND_DEV_COMPLETE_EVT) {
    Serial.printf("[pair] LE bond removed, " ADDR ", status %d\n",
      ADDR_ARGS(param->remove_bond_dev_cmpl.bd_addr), (int)param->remove_bond_dev_cmpl.status);
    bondsChanged = true;
  }
  if (event != ESP_GAP_BLE_KEY_EVT) return;
  const esp_ble_key_t &key = param->ble_security.ble_key;
  Serial.printf("[pair] got the %s%s\n", keyName(key.key_type),
    granted ? "" : " WITHOUT a request (derived from a Classic pairing?)");  // K7
  if (key.key_type == ESP_LE_KEY_PENC || key.key_type == ESP_LE_KEY_PID) keysCame = true;
  if (key.key_type == ESP_LE_KEY_PID) {
    const esp_ble_pid_keys_t &pid = key.p_key_value.pid_key;
    if (offered && replaces && memcmp(pid.static_addr, replaceOf, 6) == 0 && memcmp(pid.irk, replaceIrk, 16) != 0) {
      portENTER_CRITICAL(&mux);
      memcpy(undoPhone, replaceOf, 6);
      portEXIT_CRITICAL(&mux);
      undoing = true;  // loop() takes the pairing back (K38)
      Serial.println("[pair] WARNING: another device uses the address of a paired phone");
    }
    Serial.printf("[pair] identity address " ADDR ", %s\n", ADDR_ARGS(pid.static_addr),
      pid.addr_type == BLE_ADDR_TYPE_PUBLIC ? "public" : "random: no audio key can be derived");
  }
  bondsChanged = true;
}

void gattsEvent(esp_gatts_cb_event_t event, esp_gatt_if_t gattsIf, esp_ble_gatts_cb_param_t *param) {
  if (event == ESP_GATTS_CONNECT_EVT) {
    // Who it is must be known before it can ask to pair: a refusal deletes the bond that tells (K37)
    pairing::Bond who = {};
    bool known = false;
    for (int i = 0; !known && i < MAX_BONDS; ++i) {
      portENTER_CRITICAL(&mux);
      const bool there = i < bondCopies;
      if (there) who = bondCopy[i];
      portEXIT_CRITICAL(&mux);
      if (!there) break;
      known = who.hasIdentity && pairing::bondOf(&who, 1, param->connect.remote_bda, aes128) == 0;
    }
    portENTER_CRITICAL(&mux);
    gatts = gattsIf;
    Link *l = findLink(param->connect.conn_id);
    for (int i = 0; l == NULL && i < MAX_LINKS; ++i) {
      if (!links[i].used) l = &links[i];
    }
    if (l != NULL) {
      memset(l, 0, sizeof(*l));
      l->used = true;
      l->connId = param->connect.conn_id;
      memcpy(l->addr, param->connect.remote_bda, 6);
      l->value[0] = 1;
      l->known = known;
      memcpy(l->identity, who.identity, 6);
      memcpy(l->irk, who.irk, 16);
    }
    portEXIT_CRITICAL(&mux);
    bondsChanged = true;
  } else if (event == ESP_GATTS_DISCONNECT_EVT) {
    portENTER_CRITICAL(&mux);
    Link *l = findLink(param->disconnect.conn_id);
    if (l != NULL) l->used = false;
    portEXIT_CRITICAL(&mux);
    if (param->disconnect.reason == 0x3D) {  // K42
      Serial.println("[pair] LE link ended with 0x3d: the phone and the badge have different keys");
    }
    bondsChanged = true;
  } else if (event == ESP_GATTS_CONGEST_EVT) {
    portENTER_CRITICAL(&mux);
    Link *l = findLink(param->congest.conn_id);
    if (l != NULL) l->congested = param->congest.congested;
    portEXIT_CRITICAL(&mux);
  } else if (event == ESP_GATTS_CONF_EVT) {
    if (param->conf.handle != chr->getHandle()) return;
    if (param->conf.status == ESP_GATT_OK || param->conf.status == ESP_GATT_CONGESTED) return;
    portENTER_CRITICAL(&mux);
    Link *l = findLink(param->conf.conn_id);
    if (l != NULL) l->pending = l->subscribed;
    portEXIT_CRITICAL(&mux);
  } else if (event == ESP_GATTS_WRITE_EVT && !param->write.is_prep && param->write.len == 2 &&
      param->write.handle == cccd->getHandle()) {
    portENTER_CRITICAL(&mux);
    Link *l = findLink(param->write.conn_id);
    if (l != NULL) l->subscribed = l->pending = param->write.value[0] & 1;
    portEXIT_CRITICAL(&mux);
  }
}

void audioState(esp_a2d_connection_state_t state, const uint8_t peer[6]) {
  static const char *const NAMES[] = { "disconnected", "connecting", "connected", "disconnecting" };
  portENTER_CRITICAL(&mux);
  audio = state;
  memcpy(audioPeer, peer, 6);
  const char *by = pairing::startedBy(pageRunning, reconnectRunning);
  if (state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
    audioCameUp = callCameUp = recordPending = true;
    memcpy(audioPhone, peer, 6);
    staleChanged = stale.remove(peer) || staleChanged;  // its key is good (K37)
  }
  if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) audioWentDown = callWentDown = true;
  portEXIT_CRITICAL(&mux);
  if (state == ESP_A2D_CONNECTION_STATE_CONNECTED || state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) reconnectRunning = false;
  const bool starting = state == ESP_A2D_CONNECTION_STATE_CONNECTING || state == ESP_A2D_CONNECTION_STATE_CONNECTED;
  Serial.printf("[pair] audio %s, " ADDR "%s%s\n", (unsigned)state < 4 ? NAMES[state] : "?", ADDR_ARGS(peer),
    starting ? ", started by: " : "", starting ? by : "");
}

namespace {

void endReconnect(const char *why) {
  if (!reconnector.running()) return;
  reconnector.stop();  // a call under way ends by itself, and is still the badge's (K14)
  Serial.printf("[pair] reconnect: stopped, %s\n", why);
}

int classicBondList(esp_bd_addr_t list[MAX_BONDS]) {
  int count = MAX_BONDS;
  if (esp_bt_gap_get_bond_device_num() <= 0 || esp_bt_gap_get_bond_device_list(&count, list) != ESP_OK) return 0;
  return count;
}

bool hasClassicKey(const uint8_t phone[6]) {
  esp_bd_addr_t list[MAX_BONDS];
  const int count = classicBondList(list);
  for (int i = 0; i < count; ++i) {
    if (memcmp(list[i], phone, 6) == 0) return true;
  }
  return false;
}

}  // namespace

void windowOpened() {
  failedInWindow = pairing::withdrawsOffer(false, failures);  // K39: two in a row count in the next window too
  endReconnect("the pairing window was opened");
}

bool forgetting() { return forgetRuns; }
bool classicClosed() { return forgetRuns || offered || closing || undoing; }
bool calling() { return pageRunning || reconnectRunning; }
void callCameTooLate() { lateCalls++; }

void startForget(uint32_t nowMs) {
  endReconnect("every phone is being forgotten");
  lastKnown = false;
  forgetRuns = true;
  undoing = false;  // everything goes
  forgetter.start(nowMs);
  Serial.printf("[pair] forgetting %d LE and %d Classic bonds\n", esp_ble_get_bond_device_num(),
    esp_bt_gap_get_bond_device_num());
}

namespace {

void closeLeLinks() {
  Link copy[MAX_LINKS];
  portENTER_CRITICAL(&mux);
  memcpy(copy, links, sizeof(copy));
  const esp_gatt_if_t gattsIf = gatts;
  portEXIT_CRITICAL(&mux);
  for (int i = 0; i < MAX_LINKS; ++i) {
    if (copy[i].used) esp_ble_gatts_close(gattsIf, copy[i].connId);
  }
}

void removeLeBonds() {
  static esp_ble_bond_dev_t list[MAX_BONDS];
  int count = MAX_BONDS;
  if (esp_ble_get_bond_device_num() <= 0 || esp_ble_get_bond_device_list(&count, list) != ESP_OK) return;
  for (int i = 0; i < count; ++i) esp_ble_remove_bond_device(list[i].bd_addr);
}

void removeClassicBonds() {
  esp_bd_addr_t list[MAX_BONDS];
  const int count = classicBondList(list);
  for (int i = 0; i < count; ++i) esp_bt_gap_remove_bond_device(list[i]);
}

}  // namespace

namespace {

void logBonds() {  // K42
  static pairing::Bond le[MAX_BONDS];
  esp_bd_addr_t classic[MAX_BONDS];
  const int leCount = leBondList(le), classicCount = classicBondList(classic);
  for (int i = 0; i < leCount; ++i) {
    if (le[i].hasIdentity) Serial.printf("[pair] LE bond " ADDR " of the phone " ADDR "\n", ADDR_ARGS(le[i].addr), ADDR_ARGS(le[i].identity));
    else Serial.printf("[pair] LE bond " ADDR ", no public identity\n", ADDR_ARGS(le[i].addr));
  }
  for (int i = 0; i < classicCount; ++i) Serial.printf("[pair] Classic bond " ADDR "\n", ADDR_ARGS(classic[i]));
  if (leCount + classicCount == 0) Serial.println("[pair] no bonds");
}

// K36. `keep`: the bond just made, or NULL. Returns how many went.
int removeSuperseded(const uint8_t *keep) {
  static pairing::Bond le[MAX_BONDS];
  const int count = leBondList(le);
  int gone = 0;
  for (int i = 0; i < count; ++i) {
    if (!pairing::superseded(le, count, i, keep)) continue;
    uint8_t a[6];
    memcpy(a, le[i].addr, 6);
    btc_storage_remove_ble_dev_type(a, false);
    btc_storage_remove_remote_addr_type(a, false);
    btc_storage_remove_ble_dev_auth_mode(a, false);
    btc_storage_remove_ble_bonding_keys(a);
    Serial.printf("[pair] older LE bond " ADDR " of the phone " ADDR " removed\n", ADDR_ARGS(a), ADDR_ARGS(le[i].identity));
    ++gone;
  }
  return gone;
}

void removeStaleClassic(const uint8_t phone[6]) {
  if (classicLinks != 0) return;  // looked at again: a flash write may lie in between, and that phone may be pairing
  uint8_t a[6];
  memcpy(a, phone, 6);
  btc_storage_remove_bonded_device(a);
  bondsChanged = true;
  Serial.printf("[pair] Classic bond of " ADDR " removed: that phone has lost its keys\n", ADDR_ARGS(a));
}

// K37. No Classic link, audio or pairing is there.
void removeStaleBonds(bool windowOpen) {
  uint8_t phones[pairing::StalePhones::MAX][6], dead[6];
  portENTER_CRITICAL(&mux);
  const int count = stale.count();
  for (int i = 0; i < count; ++i) memcpy(phones[i], stale.at(i), 6);
  const bool hasDead = deadPending;
  deadPending = false;
  memcpy(dead, deadPhone, 6);
  portEXIT_CRITICAL(&mux);
  if (hasDead && hasClassicKey(dead)) removeStaleClassic(dead);
  for (int i = 0; i < count; ++i) {
    const bool stored = hasClassicKey(phones[i]);
    if (stored && !windowOpen) continue;
    if (stored) removeStaleClassic(phones[i]);
    portENTER_CRITICAL(&mux);
    staleChanged = stale.remove(phones[i]) || staleChanged;
    portEXIT_CRITICAL(&mux);
  }
}

// K38: whoever paired as undoPhone keeps nothing
void undoPairing(uint32_t nowMs, bool anyLink) {
  static uint32_t busyAt = 0, askedAt = 0;
  uint8_t phone[6];
  portENTER_CRITICAL(&mux);
  memcpy(phone, undoPhone, 6);
  portEXIT_CRITICAL(&mux);
  if (anyLink || classicLinks != 0 || offered) {
    busyAt = nowMs;
    if ((uint32_t)(nowMs - askedAt) < LOOK_AGAIN_MS) return;
    askedAt = nowMs;
    closeLeLinks();
    if (classicLinks != 0) BTA_DmCloseACL(phone, 0, 1);
    return;
  }
  if ((uint32_t)(nowMs - busyAt) < QUIET_MS) return;
  static pairing::Bond le[MAX_BONDS];
  const int count = leBondList(le);
  for (int i = 0; i < count; ++i) {
    if (le[i].hasIdentity && memcmp(le[i].identity, phone, 6) == 0) esp_ble_remove_bond_device(le[i].addr);
  }
  esp_bt_gap_remove_bond_device(phone);
  undoing = false;
  wantConnectable = true;
  Serial.printf("[pair] both bonds of " ADDR " removed, that phone has to pair again\n", ADDR_ARGS(phone));
}

// Everything about bonds that waits for a quiet moment
void bondLoop(uint32_t nowMs, bool windowOpen, bool anyLink, bool audioIdle) {
  static uint32_t busyAt = 0;
  if (anyLink || classicLinks != 0 || !audioIdle || granted) busyAt = nowMs;
  if (undoing) return undoPairing(nowMs, anyLink);

  uint8_t keep[6];
  portENTER_CRITICAL(&mux);
  const bool paired = freshPending;
  freshPending = false;
  memcpy(keep, fresh, 6);
  portEXIT_CRITICAL(&mux);
  if (paired) {
    removeSuperseded(keep);
    logBonds();
    bondsChanged = true;
  }
  if (classicLinks == 0 && audioIdle && !granted) removeStaleBonds(windowOpen);
  if (reloadLe && (uint32_t)(nowMs - busyAt) >= QUIET_MS) {
    reloadLe = false;
    btc_storage_load_bonded_ble_devices();
    Serial.println("[pair] LE keys loaded again");
  }
}

}  // namespace

void startBonds(const uint8_t *staleData, size_t len) {
  portENTER_CRITICAL(&mux);
  stale.load(staleData, len);
  portEXIT_CRITICAL(&mux);
  if (removeSuperseded(NULL) != 0) btc_storage_load_bonded_ble_devices();  // the oldest keys are in memory (F13)
  logBonds();
}

bool newStalePhones(uint8_t out[STALE_LEN], size_t *len) {
  portENTER_CRITICAL(&mux);
  const bool changed = staleChanged;
  staleChanged = false;
  *len = stale.size();
  memcpy(out, stale.data(), *len);
  portEXIT_CRITICAL(&mux);
  return changed;
}

pairing::ForgetStep forgetLoop(uint32_t nowMs) {
  static uint32_t lookedAt = 0;
  if (!forgetter.running() || (uint32_t)(nowMs - lookedAt) < FORGET_LOOK_MS) return pairing::FORGET_NOTHING;
  lookedAt = nowMs;
  pairing::ForgetInputs in = {};
  portENTER_CRITICAL(&mux);
  for (int i = 0; i < MAX_LINKS; ++i) in.leLinks += links[i].used;
  in.audioIdle = audio == ESP_A2D_CONNECTION_STATE_DISCONNECTED;
  portEXIT_CRITICAL(&mux);
  in.classicLinks = classicLinks;
  in.leBonds = esp_ble_get_bond_device_num();
  in.classicBonds = esp_bt_gap_get_bond_device_num();
  const pairing::ForgetStep step = forgetter.tick(nowMs, in);
  switch (step) {
    case pairing::FORGET_CLOSE: closeLeLinks(); break;
    case pairing::FORGET_REMOVE_LE: removeLeBonds(); break;
    case pairing::FORGET_REMOVE_CLASSIC: removeClassicBonds(); break;
    case pairing::FORGET_DONE:
      Serial.println("[pair] every phone is forgotten: 0 LE and 0 Classic bonds");
      forgetRuns = false;
      break;
    case pairing::FORGET_GAVE_UP:
      Serial.printf("[pair] FORGETTING FAILED: %d LE and %d Classic bonds, %d LE and %d Classic links are left\n",
        in.leBonds, in.classicBonds, in.leLinks, in.classicLinks);
      forgetRuns = false;
      break;
    default: break;
  }
  return step;
}

bool pageRequested(uint32_t nowMs, uint16_t connId, bool updating, uint8_t out[6]) {
  Identity id = {};
  portENTER_CRITICAL(&mux);
  for (int i = 0; i < MAX_LINKS; ++i) {
    if (links[i].used && links[i].connId == connId) id = identities[i];
  }
  const bool idle = audio == ESP_A2D_CONNECTION_STATE_DISCONNECTED;
  portEXIT_CRITICAL(&mux);
  // The badge is calling this very phone by itself: the command takes the call over (K10)
  const bool same = reconnector.calling() && id.known && memcmp(id.addr, lastPhone, 6) == 0;
  const pairing::PageInputs in = { updating, idle || same, id.known, id.keyStored };
  const pairing::PageResult result = pager.request(nowMs, connId, in);
  endReconnect("a phone asked to be called");  // also when refused (K27)
  if (result != pairing::RESULT_NONE) {
    Serial.printf("[pair] page refused, result %d\n", (int)result);
    return false;
  }
  pageRunning = true;
  if (same) {
    Serial.println("[pair] page: goes on with the call that is running");
    return false;
  }
  portENTER_CRITICAL(&mux);
  audioCameUp = audioWentDown = false;  // whatever came before is not this page's
  portEXIT_CRITICAL(&mux);
  memcpy(out, id.addr, 6);
  Serial.printf("[pair] page: calling " ADDR "\n", ADDR_ARGS(out));
  return true;
}

void startReconnect(uint32_t nowMs, const uint8_t last[6]) {
  esp_bd_addr_t list[MAX_BONDS];
  lastKnown = last != NULL;
  if (last != NULL) memcpy(lastPhone, last, 6);
  if (forgetRuns) return;
  const int count = classicBondList(list);
  if (last == NULL && count != 1) {
    Serial.printf("[pair] reconnect: nobody to call, no last phone recorded and %d Classic bonds\n", count);
    return;
  }
  // Not recorded yet: newAudioPhone() does that when its audio really connects (K26)
  if (last == NULL) memcpy(lastPhone, list[0], 6);
  if (!hasClassicKey(lastPhone)) {
    Serial.printf("[pair] reconnect: nobody to call, no Classic key for the last phone " ADDR "\n", ADDR_ARGS(lastPhone));
    return;
  }
  reconnector.start(nowMs, heldBefore);
  Serial.printf("[pair] reconnect: will call the last phone " ADDR "%s in %u s%s\n", ADDR_ARGS(lastPhone),
    last == NULL ? " (the only one with a Classic key)" : "", (unsigned)(reconnector.pauseMs() / 1000),
    heldBefore ? ", it may still hold the link from before the restart" : "");
}

void closeForRestart() {
  if (!closing.exchange(true)) esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
  // In every turn: a link that was coming up at that moment is closed too
  while (true) {
    uint8_t a[6];
    portENTER_CRITICAL(&mux);
    const bool more = classicPeers.toClose(a);
    portEXIT_CRITICAL(&mux);
    if (!more) return;
    Serial.printf("[pair] restart: closing the Classic link, " ADDR "\n", ADDR_ARGS(a));
    BTA_DmCloseACL(a, 0, 1);
  }
}

bool reconnectLoop(uint32_t nowMs, bool updating, uint8_t out[6]) {
  pairing::ReconnectInputs in = {};
  portENTER_CRITICAL(&mux);
  in.audioIdle = audio == ESP_A2D_CONNECTION_STATE_DISCONNECTED;
  in.cameUp = callCameUp || audio == ESP_A2D_CONNECTION_STATE_CONNECTED;
  in.wentDown = callWentDown;
  callCameUp = callWentDown = false;
  portEXIT_CRITICAL(&mux);
  in.updating = updating;
  in.pairing = offered;
  in.refused = classicRefused.exchange(false);

  const pairing::ReconnectStep step = reconnector.tick(nowMs, in);
  if (step == pairing::RECONNECT_NOTHING) return false;
  if (step == pairing::RECONNECT_CALL) {
    if (!hasClassicKey(lastPhone)) {
      endReconnect("the Classic key is gone");
      return false;
    }
    reconnectRunning = true;
    memcpy(out, lastPhone, 6);
    Serial.printf("[pair] reconnect: call %d of %d to " ADDR "\n", reconnector.call(), pairing::RECONNECT_CALLS, ADDR_ARGS(out));
    return true;
  }
  if (step == pairing::RECONNECT_NO_ANSWER || step == pairing::RECONNECT_GAVE_UP) reconnectRunning = false;  // also without an event
  switch (step) {
    case pairing::RECONNECT_NO_ANSWER:
      if (in.audioIdle) {
        Serial.printf("[pair] reconnect: call %d of %d failed, next one in %u s\n", reconnector.call(),
          pairing::RECONNECT_CALLS, (unsigned)(reconnector.pauseMs() / 1000));
      } else {  // K34
        Serial.printf("[pair] reconnect: call %d of %d failed, next one when the stack gives it up, up to 60 s after the call\n",
          reconnector.call(), pairing::RECONNECT_CALLS);
      }
      break;
    case pairing::RECONNECT_CONNECTED:
      Serial.printf("[pair] reconnect: over, audio is connected (after %d calls)\n", reconnector.call());
      break;
    case pairing::RECONNECT_GAVE_UP:
      Serial.printf("[pair] reconnect: GAVE UP after %d calls\n", reconnector.call());
      break;
    case pairing::RECONNECT_UPDATING: Serial.println("[pair] reconnect: stopped, an update is running"); break;
    default: Serial.println("[pair] reconnect: stopped, the phone refused the key"); break;
  }
  return false;
}

bool newAudioPhone(uint8_t out[6]) {
  if (reconnector.running()) return false;  // it still needs its own phone, and ends in the next turn of loop()
  portENTER_CRITICAL(&mux);
  const bool pending = recordPending;
  recordPending = false;
  memcpy(out, audioPhone, 6);
  portEXIT_CRITICAL(&mux);
  if (!pending || forgetRuns || (lastKnown && memcmp(out, lastPhone, 6) == 0)) return false;
  lastKnown = true;
  memcpy(lastPhone, out, 6);
  Serial.printf("[pair] last phone recorded, " ADDR "\n", ADDR_ARGS(out));
  return true;
}

// Which phones could reach the badge's audio side now: what the stack really set, whoever asked for it (K14)
void logClassicScan() {
  static int before = -1;
  const int now = ((BTM_ReadConnectability(NULL, NULL) & 0xFF) ? 1 : 0) | ((BTM_ReadDiscoverability(NULL, NULL) & 0xFF) ? 2 : 0);
  if (now == before) return;
  before = now;
  Serial.printf("[pair] Classic page scan %s, discoverable %s\n", now & 1 ? "on" : "off", now & 2 ? "yes" : "no");
}

bool loop(uint32_t nowMs, bool windowOpen) {
  watchClassicLinks(nowMs);
  logClassicScan();
  for (int n = lateCalls.exchange(0); n > 0; --n) Serial.println("[pair] a call came too late, another phone is connected");
  Link copy[MAX_LINKS];
  portENTER_CRITICAL(&mux);
  memcpy(copy, links, sizeof(copy));
  const esp_gatt_if_t gattsIf = gatts;
  const esp_a2d_connection_state_t state = audio;
  uint8_t peer[6];
  memcpy(peer, audioPeer, 6);
  const bool up = audioCameUp, down = audioWentDown;
  audioCameUp = audioWentDown = false;
  // millis(), not nowMs: the callback may have run since loop() read the clock
  bool anyLink = false;
  for (int i = 0; i < MAX_LINKS; ++i) anyLink = anyLink || copy[i].used;
  // Looked at together with the links: a pairing is only offered on a link that is in the table
  const bool offerOver = offered && (!anyLink || (uint32_t)(millis() - offeredAt) >= OFFER_LIMIT_MS);
  portEXIT_CRITICAL(&mux);

  // K5: the phone left, or went silent, in the middle of an offered pairing
  if (offerOver) {
    granted = false;
    if (offered.exchange(false)) {  // unless pairingEnded() was faster: one failure counts once
      offerFailed();
      wantConnectable = true;
    }
  } else if (!anyLink) {
    granted = false;
  }
  if (!forgetRuns) bondLoop(nowMs, windowOpen, anyLink, state == ESP_A2D_CONNECTION_STATE_DISCONNECTED);

  if (up) pager.connected();
  if (down && pager.ended()) Serial.println("[pair] page failed: no answer, or the phone refused");
  if (pager.tick(nowMs)) Serial.println("[pair] page failed: out of time");
  pageRunning = pager.calling();

  static uint16_t lastConn[MAX_LINKS];
  static bool lastUsed[MAX_LINKS] = {};
  bool changed = bondsChanged.exchange(false);
  for (int i = 0; i < MAX_LINKS; ++i) {
    if (copy[i].used == lastUsed[i] && copy[i].connId == lastConn[i]) continue;
    if (lastUsed[i]) pager.forget(lastConn[i]);
    lastUsed[i] = copy[i].used;
    lastConn[i] = copy[i].connId;
    changed = true;  // never another phone's identity on a new link
  }
  static uint32_t lookAgainAt = 0;
  static bool lookAgain = true;
  if (changed || (lookAgain && (int32_t)(nowMs - lookAgainAt) >= 0)) {
    lookUpIdentities(copy);
    lookAgain = changed;
    lookAgainAt = nowMs + LOOK_AGAIN_MS;
  }

  static uint32_t triedAt = 0;
  const bool maySend = (uint32_t)(nowMs - triedAt) >= SEND_RETRY_MS;
  if (maySend) triedAt = nowMs;
  for (int i = 0; i < MAX_LINKS; ++i) {
    if (!copy[i].used) continue;

    const Identity &id = identities[i];
    pairing::AudioLink a = {};
    a.key = !id.known ? pairing::KEY_UNKNOWN : id.keyStored ? pairing::KEY_STORED : pairing::KEY_NONE;
    a.audio = pairing::audioFor(state == ESP_A2D_CONNECTION_STATE_CONNECTED,
      state == ESP_A2D_CONNECTION_STATE_CONNECTING, id.known, id.addr, peer);
    pager.show(nowMs, copy[i].connId, &a);
    a.reconnecting = reconnector.running() && id.known && memcmp(id.addr, lastPhone, 6) == 0;
    uint8_t value[pairing::AUDIO_LINK_LEN];
    pairing::encodeAudioLink(a, value);

    portENTER_CRITICAL(&mux);
    Link &l = links[i];
    bool send = false;
    if (l.used && l.connId == copy[i].connId) {
      if (l.subscribed && pairing::worthNotifying(l.value, value)) l.pending = true;
      memcpy(l.value, value, sizeof(value));
      send = maySend && l.pending && !l.congested;
      if (send) l.pending = false;
    }
    portEXIT_CRITICAL(&mux);
    if (send && esp_ble_gatts_send_indicate(gattsIf, copy[i].connId, chr->getHandle(), sizeof(value), value, false) != ESP_OK) {
      portENTER_CRITICAL(&mux);
      if (links[i].used && links[i].connId == copy[i].connId) links[i].pending = links[i].subscribed;
      portEXIT_CRITICAL(&mux);
    }
  }

  if (forgetRuns) return false;  // whoever ends the forget opens Classic again
  return wantConnectable.exchange(false) && state == ESP_A2D_CONNECTION_STATE_DISCONNECTED;
}

}  // namespace pairsvc
