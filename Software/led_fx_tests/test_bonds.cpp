// SPEC-PAIR KV25..KV31: the real pair_service.cpp on a fake Bluedroid, that of ESP-IDF 4.4.5 or of 4.4.7 (K47).
#include "fake_stack.h"
#include <stdarg.h>
#include <stdlib.h>
#include <list>
#include <map>
#include <string>
#include <vector>
#include "pair_service.h"

static int gPassed = 0, gFailed = 0;
static const char *gTest = "";
#define CHECK(c, what) do { if (c) ++gPassed; else { ++gFailed; printf("FAIL %s: %s (line %d)\n", gTest, what, __LINE__); } } while (0)

static uint32_t gNow = 100000;
uint32_t millis() { return gNow; }
FakeSerial Serial;
static std::string gLog;
int FakeSerial::printf(const char *f, ...) {
  char b[300];
  va_list a;
  va_start(a, f);
  vsnprintf(b, sizeof(b), f, a);
  va_end(a);
  gLog += b;
  return 0;
}
void FakeSerial::println(const char *s) { gLog += s; }
static bool logged(const char *s) { return gLog.find(s) != std::string::npos; }

// The Bluetooth task gets in after the gRaceAt-th critical section, or, if the store is locked then, as soon as it is not
static void (*gRace)() = NULL;
static int gRaceAt = 0, gExits = 0, gDepth = 0;
static bool gLocked = false;
static void race() {
  if (gRace == NULL || gDepth != 0 || gLocked || gExits < gRaceAt) return;
  void (*f)() = gRace;
  gRace = NULL;
  f();
}
void portENTER_CRITICAL(portMUX_TYPE *) { ++gDepth; }
void portEXIT_CRITICAL(portMUX_TYPE *) { --gDepth; ++gExits; race(); }

// --- the bonds: btc_config.c in flash, the newest section first, and the LE keys in memory by identity ---
typedef std::map<std::string, std::string> Entries;
typedef std::list<std::pair<std::string, Entries> > Store;
static Store gStore;
static std::map<std::string, std::string> gMemory;
static int gFlushes = 0, gLoads = 0;
static const bool NEW = FAKE_IDF_PATCH >= 7;
static bool gLoading = false;
static void (*gInLoad)() = NULL;
static Entries *section(const std::string &n) {
  for (auto &s : gStore) if (s.first == n) return &s.second;
  return NULL;
}
static void put(const std::string &s, const char *k, const std::string &v) {
  if (!section(s)) gStore.push_front(std::make_pair(s, Entries()));
  (*section(s))[k] = v;
}
extern "C" {
void btc_config_lock(void) { CHECK(!gLocked && gDepth == 0, "the store's lock: once, and not in a critical section"); gLocked = true; }
void btc_config_unlock(void) {
  gLocked = false;
  if (gLoading) { gLoading = false; if (gInLoad != NULL) { void (*f)() = gInLoad; gInLoad = NULL; f(); } }
  race();
}
void btc_config_flush(void) {
  ++gFlushes;
  for (auto i = gStore.begin(); i != gStore.end();) i = i->second.empty() ? gStore.erase(i) : ++i;
}
const void *btc_config_section_begin(void) { return gStore.empty() ? NULL : &gStore.front(); }
const void *btc_config_section_end(void) { return NULL; }
const void *btc_config_section_next(const void *s) {
  for (auto i = gStore.begin(); i != gStore.end(); ++i) if (&*i == s) return ++i == gStore.end() ? NULL : &*i;
  return NULL;
}
const char *btc_config_section_name(const void *s) { return ((const Store::value_type *)s)->first.c_str(); }
bool btc_config_exist(const char *s, const char *k) { CHECK(gLocked, "looked at with the lock"); return section(s) && section(s)->count(k); }
bool btc_config_get_bin(const char *s, const char *k, uint8_t *v, size_t *len) {
  if (!btc_config_exist(s, k)) return false;
  const std::string &b = (*section(s))[k];
  if (b.size() > *len) return false;
  memcpy(v, b.data(), b.size());
  *len = b.size();
  return true;
}
bool btc_config_remove(const char *s, const char *k) { CHECK(gLocked, "changed with the lock"); return section(s) && section(s)->erase(k); }
static void intoMemory(Entries &e) { if (e.count("LE_KEY_PID")) gMemory[e["LE_KEY_PID"].substr(17)] = e["LE_KEY_PENC"]; }
#if FAKE_IDF_PATCH < 7
int btc_storage_load_bonded_ble_devices(void) {
  ++gLoads;
  if (gInLoad != NULL) { void (*f)() = gInLoad; gInLoad = NULL; f(); }
  for (auto &s : gStore) intoMemory(s.second);
  return 0;
}
#else
bool btc_config_get_int(const char *s, const char *k, int *v) {
  if (!btc_config_exist(s, k)) return false;
  *v = atoi((*section(s))[k].c_str());
  return true;
}
int _btc_storage_in_fetch_bonded_ble_device(const char *s, int add) {
  CHECK(gLocked && add == 1 && section(s) && section(s)->count("LE_KEY_PID"), "an LE bond, loaded with the lock");
  if (!gLoading) ++gLoads;
  gLoading = true;
  intoMemory(*section(s));
  return 0;
}
#endif
uint8_t bte_appl_cfg[8] = { 0x0D, 0x04, 0x0F, 0x0F, 0x10, 0x07, 0x00, 0x00 };
uint16_t BTM_ReadConnectability(uint16_t *, uint16_t *) { return 0; }
uint16_t BTM_ReadDiscoverability(uint16_t *, uint16_t *) { return 0; }
static int gCloses = 0;
void BTA_DmCloseACL(uint8_t *, uint8_t, uint8_t) { ++gCloses; }
uint8_t BTM_IsAclConnectionUp(uint8_t *, uint8_t) { return 1; }
static std::vector<std::pair<void (*)(void *), void *> > gPosted;
void *btu_get_current_thread(void) { return &gPosted; }
bool osi_thread_post(void *, void (*f)(void *), void *c, int, uint32_t) { gPosted.push_back(std::make_pair(f, c)); return true; }
}

struct Addr {
  uint8_t b[6];
  std::string bytes() const { return std::string((const char *)b, 6); }
  std::string text() const { char t[18]; snprintf(t, sizeof(t), "%02x:%02x:%02x:%02x:%02x:%02x", b[0], b[1], b[2], b[3], b[4], b[5]); return t; }
};
static Addr addr(uint8_t n) { Addr a; memset(a.b, n, 6); return a; }
static Addr copyOf(const uint8_t *b) { Addr a; memcpy(a.b, b, 6); return a; }
static Addr priv(const Addr &phone, uint8_t n) {  // a private address, with the phone's address byte as its identity key
  uint8_t in[16] = {}, out[16];
  in[13] = 0x40; in[14] = n; in[15] = 1;
  mbedtls_aes_context c;
  uint8_t key[16];
  memset(key, phone.b[0], sizeof(key));
  mbedtls_aes_setkey_enc(&c, key, 128);
  mbedtls_aes_crypt_ecb(&c, 1, in, out);
  Addr a = { { 0x40, n, 1, out[13], out[14], out[15] } };
  return a;
}
static Addr parse(const std::string &t) {
  Addr a;
  for (int i = 0; i < 6; ++i) a.b[i] = (uint8_t)strtoul(t.substr(3 * i, 2).c_str(), NULL, 16);
  return a;
}
static std::vector<Addr> bonds(const char *key) {
  std::vector<Addr> r;
  for (auto &s : gStore) if (s.second.count(key)) r.push_back(parse(s.first));
  return r;
}
int esp_ble_get_bond_device_num() { return (int)bonds("LE_KEY_PID").size(); }
esp_err_t esp_ble_get_bond_device_list(int *count, esp_ble_bond_dev_t *list) {
  int n = 0;
  for (const Addr &a : bonds("LE_KEY_PID")) {
    if (n == *count) break;
    const std::string pid = (*section(a.text()))["LE_KEY_PID"];
    memcpy(list[n].bd_addr, a.b, 6);
    list[n].bond_key.key_mask |= ESP_LE_KEY_PID;
    memcpy(list[n].bond_key.pid_key.irk, pid.data(), 16);
    memcpy(list[n++].bond_key.pid_key.static_addr, pid.data() + 17, 6);
  }
  *count = n;
  return ESP_OK;
}
static void stackDeletesLe(const Addr &a) {
  if (!section(a.text())) return;
  for (const char *k : { "DevType", "AddrType", "AuthMode", "LE_KEY_PENC", "LE_KEY_PID", "LE_KEY_LENC", "LE_KEY_LID" }) section(a.text())->erase(k);
  if (section(a.text())->empty()) gStore.remove_if([&](const Store::value_type &s) { return s.first == a.text(); });
}
esp_err_t esp_ble_remove_bond_device(uint8_t *a) {
  stackDeletesLe(copyOf(a));
  return ESP_OK;
}
int esp_bt_gap_get_bond_device_num() { return (int)bonds("LinkKey").size(); }
esp_err_t esp_bt_gap_get_bond_device_list(int *count, esp_bd_addr_t *list) {
  int n = 0;
  for (const Addr &a : bonds("LinkKey")) if (n < *count) memcpy(list[n++], a.b, 6);
  *count = n;
  return ESP_OK;
}
esp_err_t esp_bt_gap_remove_bond_device(uint8_t *a) {
  const std::string n = copyOf(a).text();
  gStore.remove_if([&](const Store::value_type &s) { return s.first == n; });
  return ESP_OK;
}
static esp_bt_gap_cb_t gClassic = NULL;
esp_err_t esp_bt_gap_register_callback(esp_bt_gap_cb_t f) { gClassic = f; return ESP_OK; }
esp_err_t esp_bt_gap_set_scan_mode(int, int) { return ESP_OK; }
esp_err_t esp_ble_gatts_close(esp_gatt_if_t, uint16_t) { ++gCloses; return ESP_OK; }
esp_err_t esp_ble_gatts_send_indicate(esp_gatt_if_t, uint16_t, uint16_t, uint16_t, uint8_t *, bool) { return ESP_OK; }

static void storeLe(const Addr &at, const Addr &phone, char key) {
  const std::string s = at.text();
  put(s, "DevType", "2");
  put(s, "AddrType", "1");
  put(s, "AuthMode", "9");
  put(s, "LE_KEY_PENC", std::string(28, key));
  put(s, "LE_KEY_PID", std::string(16, (char)phone.b[0]) + std::string(1, 0) + phone.bytes());
  put(s, "LE_KEY_LENC", std::string(20, key));
  put(s, "LE_KEY_LID", "");
}
// ESP-IDF 4.4.7: the entry of a phone that connects moves to the front
static void toFront(const Addr &a) {
  for (auto i = gStore.begin(); NEW && i != gStore.end(); ++i) if (i->first == a.text()) { gStore.splice(gStore.begin(), gStore, i); return; }
}
// ... and before the keys of a pairing are stored, the phone's other LE bonds go, in flash only
static void stackDropsOthers(const Addr &at, const Addr &phone) {
  if (!NEW) return;
  for (const Addr &a : bonds("LE_KEY_PID")) {
    if (a.bytes() != at.bytes() && (*section(a.text()))["LE_KEY_PID"].substr(17) == phone.bytes()) stackDeletesLe(a);
  }
}
static void stackLoads() { for (auto &s : gStore) intoMemory(s.second); }
static void stackStarts() {  // the first in the list stays, then the keys are loaded
  for (const Addr &a : bonds("LE_KEY_PID")) {
    if (section(a.text()) && section(a.text())->count("LE_KEY_PID")) stackDropsOthers(a, copyOf((const uint8_t *)(*section(a.text()))["LE_KEY_PID"].data() + 17));
  }
  stackLoads();
}
static void storeClassic(const Addr &phone, char key) {
  put(phone.text(), "LinkKey", std::string(16, key));
  put(phone.text(), "LinkKeyType", "8");
}
static char key(const Addr &a, const char *k) { return section(a.text()) && section(a.text())->count(k) ? (*section(a.text()))[k][0] : '-'; }
static char le(const Addr &a) { return key(a, "LE_KEY_PENC"); }
static char classic(const Addr &a) { return key(a, "LinkKey"); }
static char memory(const Addr &a) { return gMemory.count(a.bytes()) ? gMemory[a.bytes()][0] : '-'; }

// --- on the air ---
static uint16_t gConn = 0;
static std::vector<uint16_t> gUp;
static void connects(const Addr &a) {
  esp_ble_gatts_cb_param_t p = {};
  p.connect.conn_id = ++gConn;
  memcpy(p.connect.remote_bda, a.b, 6);
  gUp.push_back(gConn);
  toFront(a);
  pairsvc::gattsEvent(ESP_GATTS_CONNECT_EVT, 1, &p);
}
static void allLeave() {
  for (uint16_t c : gUp) {
    esp_ble_gatts_cb_param_t p = {};
    p.disconnect.conn_id = c;
    pairsvc::gattsEvent(ESP_GATTS_DISCONNECT_EVT, 1, &p);
  }
  gUp.clear();
}
static bool asks(const Addr &a, bool window) {
  const bool yes = pairsvc::grantPairing(window);
  esp_ble_gap_cb_param_t p = {};
  memcpy(p.ble_security.ble_req.bd_addr, a.b, 6);
  pairsvc::gapEvent(ESP_GAP_BLE_SEC_REQ_EVT, &p);
  return yes;
}
static bool offeredKey() { return (bte_appl_cfg[2] & 8) != 0; }
static void result(const Addr &a, bool success, uint8_t reason = 0x55) {
  esp_ble_auth_cmpl_t i = {};
  memcpy(i.bd_addr, a.b, 6);
  i.success = success;
  i.fail_reason = reason;
  pairsvc::pairingEnded(i);
}
static void fails(const Addr &a) { stackDeletesLe(a); result(a, false); }
static void classicEvent(esp_bt_gap_cb_event_t e, const Addr &a, int stat) {
  esp_bt_gap_cb_param_t p = {};
  memcpy(p.auth_cmpl.bda, a.b, 6);
  p.auth_cmpl.stat = stat;
  gClassic(e, &p);
}
static void pairs(const Addr &at, const Addr &phone, char k) {  // the rest, after asks()
  esp_ble_gap_cb_param_t e = {};
  e.ble_security.ble_key.key_type = ESP_LE_KEY_PENC;
  pairsvc::gapEvent(ESP_GAP_BLE_KEY_EVT, &e);
  if (offeredKey()) storeClassic(phone, k);
  stackDropsOthers(at, phone);
  storeLe(at, phone, k);
  gMemory[phone.bytes()] = std::string(28, k);
  result(at, true);
}
static void turns(uint32_t ms = 1000, bool updating = false) {
  for (uint32_t i = 0; i < ms; i += 100) {
    gNow += 100;
    pairsvc::bondLoop(gNow, updating);
    pairsvc::loop(gNow);
    std::vector<std::pair<void (*)(void *), void *> > posted;
    posted.swap(gPosted);
    for (auto &p : posted) p.first(p.second);
  }
}

// Phone A at the private addresses A1 and A2, phone B, and a stranger
static const Addr A = addr(0xA0), A1 = priv(A, 1), A2 = priv(A, 2), B = addr(0xB0), B1 = priv(B, 1), C = addr(0xC0), C1 = priv(C, 1);
static void forget() {
  pairsvc::startForget(gNow);
  for (int i = 0; i < 60 && pairsvc::forgetting(); ++i) { gNow += 100; pairsvc::forgetLoop(gNow); }
}
static void begin(const char *name) {  // a badge that knows A, with both keys
  gTest = name;
  allLeave();
  forget();
  CHECK(gStore.empty() && !pairsvc::forgetting(), "starts empty");
  connects(B1); asks(B1, true); pairs(B1, B, 'x');  // a pairing that worked: the count of K39 starts again
  allLeave();
  forget();
  pairsvc::windowOpened();
  turns();
  storeLe(A1, A, '1');
  storeClassic(A, '1');
  stackLoads();
  gLog.clear();
  gFlushes = gLoads = gCloses = 0;
}

static void start() {
  gTest = "KV25 at the start";
  storeLe(A1, A, '1');
  storeLe(B1, B, 'b');
  storeLe(A2, A, '2');
  storeClassic(A1, 'c');  // somebody's Classic bond in the same section
  stackStarts();
  CHECK(memory(A) == (NEW ? '2' : '1'), "4.4.5: the oldest keys count (F13); 4.4.7 has removed that bond");
  pairsvc::startForget(gNow);
  const Store before = gStore;
  pairsvc::bondLoop(gNow, false);
  CHECK(gStore == before, "a forget goes first");
  forget();
  gStore = before;
  pairsvc::bondLoop(gNow += 1000, false);
  CHECK(le(A2) == '2' && le(A1) == '-' && le(B1) == 'b' && classic(A1) == 'c' && memory(A) == '2', "the newest stays, in flash and in memory");
  CHECK(section(A1.text())->size() == 2 && gFlushes == (NEW ? 0 : 1), "nothing of the LE bond is left, and Classic is whole");
}

static void pairsAgain() {
  begin("KV26 forgot the badge, and was refused first");
  connects(A1);
  CHECK(!asks(A1, false), "refused");
  fails(A1);
  allLeave();
  const Store after = gStore;
  turns(5000);
  pairsvc::windowOpened();
  turns(5000);
  CHECK(gStore == after && gFlushes == 0 && classic(A) == '1', "the badge itself deletes nothing for it, also not in the window");
  connects(A2);
  CHECK(asks(A2, true) && offeredKey() && gStore == after, "offered, with the old Classic bond still there");
  pairs(A2, A, '2');
  turns();
  CHECK(le(A2) == '2' && classic(A) == '2' && logged("newly paired"), "both new");

  begin("KV26 forgot the badge, and the window was open first");
  connects(A2);  // at a new private address, as an iPhone does
  CHECK(asks(A2, true) && offeredKey(), "offered");
  pairs(A2, A, '2');
  allLeave();
  turns();
  CHECK(le(A2) == '2' && le(A1) == '-' && classic(A) == '2', "both new, and the older LE bond gone");

  begin("KV26 a failed pairing");
  connects(A2);
  storeLe(A2, A, '1');
  asks(A2, true); fails(A2); allLeave();
  turns();
  CHECK(classic(A) == '1' && le(A1) == '1', "leaves the other bonds");

  begin("KV26 whom the offer is not for");
  connects(C1);
  CHECK(asks(C1, true) && !offeredKey(), "a stranger, when the Classic bond's phone still has its LE bond");
  pairs(C1, C, '3');
  allLeave();
  turns();
  CHECK(le(A1) == '1' && classic(A) == '1' && le(C1) == '3', "nothing of A goes");
  begin("KV26 two Classic bonds");
  storeClassic(B, 'b');
  connects(A1);
  CHECK(asks(A1, true) && !offeredKey(), "no offer");
  begin("KV26 somebody else, after A was refused");
  connects(A1); asks(A1, false); fails(A1); allLeave();
  connects(C1);
  CHECK(asks(C1, true) && offeredKey(), "offered: nobody can tell who asks");
  pairs(C1, C, '3');
  CHECK(classic(A) == '1' && classic(C) == '3', "but only the key of who really paired changes");
}

static void lateResult() {
  begin("KV30 the result of a phone that has gone");
  connects(A2); asks(A2, false); allLeave();
  connects(B1); esp_bt_gap_remove_bond_device((uint8_t *)A.b);
  CHECK(asks(B1, true) && offeredKey() && pairsvc::classicClosed(), "B pairs");
  result(A2, false);
  CHECK(pairsvc::classicClosed(), "a failure of A, whose link is gone, does not end it");
  result(A2, true);
  CHECK(pairsvc::classicClosed() && !logged("newly paired"), "nor a success");
  pairs(B1, B, 'b');
  CHECK(!pairsvc::classicClosed() && logged("newly paired"), "B's own does");
}

static void secondRequest() {
  begin("KV30 a request during a pairing without the audio key");
  connects(C1);
  CHECK(asks(C1, true) && !offeredKey(), "C pairs");
  esp_bt_gap_remove_bond_device((uint8_t *)A.b);
  connects(B1);
  asks(B1, true);
  CHECK(!offeredKey() && !pairsvc::classicClosed(), "B gets no offer, although nothing else forbids it now");
  result(B1, true);
  CHECK(!logged("newly paired"), "nor C's place");
  pairs(C1, C, '3');
  CHECK(logged("newly paired"), "which is still C's");
}

static void oneEach() {
  begin("KV27 one LE bond for one phone");
  storeLe(B1, B, 'b');
  connects(A2); asks(A2, true); pairs(A2, A, '2');
  const Store before = gStore;
  turns(5000);
  CHECK(gStore == before && gFlushes == 0, "not while a link is up");
  allLeave();
  turns(5000, true);
  CHECK(gStore == before && gFlushes == 0 && gLoads == 0, "not during an update");
  turns();
  CHECK(le(A1) == '-' && le(A2) == '2' && le(B1) == 'b' && memory(A) == '2' && gFlushes == (NEW ? 0 : 1) && gCloses == 0, "afterwards, with one write");
  turns(5000);
  CHECK(gFlushes == (NEW ? 0 : 1) && gLoads == 1, "and once");

  begin("KV27 paired again at the older address");
  connects(A2); asks(A2, true); pairs(A2, A, '2'); allLeave();
  connects(A1); asks(A1, true); pairs(A1, A, '3'); allLeave();
  turns();
  CHECK(le(A1) == '3' && le(A2) == '-' && memory(A) == '3', "the last one made stays, not the first in the list");
}

static void manyBonds() {
  begin("KV27 many pairings before there is time");
  connects(C1);  // stays connected
  connects(A2); asks(A2, true); pairs(A2, A, '2');
  connects(A1); asks(A1, true); pairs(A1, A, '3');
  for (int i = 0; i < 20; ++i) { asks(B1, true); pairs(B1, B, 'b'); }
  allLeave();
  turns();
  CHECK(le(A1) == '3' && le(A2) == '-' && le(B1) == 'b', "the last one of each phone stays");
}

static void reload() {
  begin("KV28 a failed Classic authentication");
  connects(A1);
  result(A1, true);
  gMemory.clear();
  classicEvent(ESP_BT_GAP_AUTH_CMPL_EVT, A, 9);
  turns();
  CHECK(gLoads == 0, "not while a link is up");
  allLeave();
  turns(1000, true);
  CHECK(gLoads == 0, "nor during an update");
  turns();
  CHECK(gLoads == 1 && memory(A) == '1', "the LE keys come back");
  classicEvent(ESP_BT_GAP_AUTH_CMPL_EVT, A, 9);
  gInLoad = [] { connects(B1); };
  turns();
  CHECK(gLoads == 2, "a phone connects in the middle");
  allLeave();
  turns();
  CHECK(gLoads == 3, "so once more afterwards");
}

static void pairsAtA1() { connects(A1); asks(A1, true); pairs(A1, A, '9'); }
static void asksAtA1() { connects(A1); asks(A1, true); }
static void storesAtA1() { asksAtA1(); stackDropsOthers(A1, A); storeLe(A1, A, '9'); gMemory[A.bytes()] = "9"; }  // the stack stores the bond before it reports the pairing
static void races() {
  void (*const what[3])() = { pairsAtA1, asksAtA1, storesAtA1 };
  int ran[3] = {};
  for (int step = 0; step < 3; ++step) for (int k = 1; k < 80; ++k) {
    begin("KV29 the Bluetooth task gets in anywhere in loop()");
    connects(A2); asks(A2, true); pairs(A2, A, '2'); allLeave();   // so there is an older bond to remove, at A1
    gExits = 0; gRaceAt = k; gRace = what[step];
    pairsvc::bondLoop(gNow, false);
    pairsvc::loop(gNow);
    if (gRace != NULL) { gRace = NULL; break; }
    ++ran[step];
    turns(300);
    if (step) {
      CHECK(pairsvc::classicClosed() == offeredKey(), "a pairing that has just begun goes on");
      if (step == 1) pairs(A1, A, '9');
      else result(A1, true);
    }
    allLeave();
    turns();
    CHECK(le(A1) == '9' && le(A2) == '-' && memory(A) == '9', "the bond it made stays");
  }
  CHECK(ran[0] >= 3 && ran[1] >= 3 && ran[2] >= 3, "really in the middle");
}

static void lastConnectedFirst() {  // KV31
  if (!NEW) return;
  begin("KV31 the older of two bonds is first in the list");
  storeLe(A2, A, '2');                                 // the newer one, but nobody saw the pairing
  connects(A1); allLeave();
  CHECK(gStore.front().first == A1.text(), "the older one is in front");
  connects(B1); asks(B1, true); pairs(B1, B, 'b'); allLeave();
  turns();
  CHECK(le(A1) == '1' && le(A2) == '2' && le(B1) == 'b' && gFlushes == 0, "nothing goes because of its place");

  begin("KV31 a pairing that was seen counts, not the place");
  connects(A2); asks(A2, true); pairs(A2, A, '2');
  storeLe(A1, A, '1');                                 // as if the stack had left the older one
  allLeave();
  connects(A1); allLeave();
  turns();
  CHECK(le(A2) == '2' && le(A1) == '-' && memory(A) == '2', "the bond just made stays");

  begin("KV31 nothing to remove, and an older key in memory");
  storeClassic(C, 'c');                                // no LE in it: not loaded (the fake checks)
  put(B.text(), "DevType", "1");                       // nor here
  put("Adapter", "DevType", "2");                      // nor what is not a phone
  connects(A1); asks(A1, true); pairs(A1, A, '3');
  gMemory[A.bytes()] = "1";
  turns(5000);
  CHECK(gLoads == 0, "not while the link is up");
  allLeave();
  turns(5000);
  CHECK(gLoads == 1 && memory(A) == '3', "loaded once, the new key");
}

int main() {
  static BLEService service;
  pairsvc::takeOverClassicEvents(NULL);
  pairsvc::begin(&service);
  start();
  pairsAgain();
  lateResult();
  secondRequest();
  oneEach();
  manyBonds();
  reload();
  races();
  lastConnectedFirst();
  printf("%d passed, %d failed\n", gPassed, gFailed);
  return gFailed != 0;
}
