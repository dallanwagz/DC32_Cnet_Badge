// SPEC-PAIR KV26..KV31: the real pair_service.cpp and bond_store.cpp on a fake Bluedroid.
#include "fake_stack.h"
#include <stdarg.h>
#include <list>
#include <map>
#include <string>
#include <vector>
#include "bond_store.h"
#include "pair_service.h"

static int gPassed = 0, gFailed = 0;
static const char *gTest = "";
#define CHECK(c, what) do { if (c) ++gPassed; else { ++gFailed; printf("FAIL %s: %s (line %d)\n", gTest, what, __LINE__); } } while (0)

// --- the clock, the log, the locks ---
static uint32_t gNow = 1000;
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
void FakeSerial::println(const char *s) { gLog += s; gLog += '\n'; }
static bool logged(const char *s) { return gLog.find(s) != std::string::npos; }

// Another task gets in when a critical section ends: gRace runs after the gRaceAt-th one
static void (*gRace)() = NULL;
static int gRaceAt = 0, gExits = 0, gDepth = 0;
void portENTER_CRITICAL(portMUX_TYPE *) { ++gDepth; }
void portEXIT_CRITICAL(portMUX_TYPE *) {
  if (--gDepth != 0 || gRace == NULL || ++gExits != gRaceAt) return;
  void (*f)() = gRace;
  gRace = NULL;
  f();
}

// --- Bluedroid's store: btc_config.c, newest section first ---
typedef std::map<std::string, std::string> Entries;
static std::list<std::pair<std::string, Entries> > gStore;
static int gFlushes = 0;
static bool gLocked = false;
static Entries *section(const std::string &n) {
  for (auto &s : gStore) if (s.first == n) return &s.second;
  return NULL;
}
extern "C" {
void btc_config_lock(void) { CHECK(!gLocked && gDepth == 0, "the store's lock, not twice and not in a critical section"); gLocked = true; }
void btc_config_unlock(void) { gLocked = false; }
void btc_config_flush(void) { ++gFlushes; }
bool btc_config_exist(const char *s, const char *k) { Entries *e = section(s); return e && e->count(k); }
bool btc_config_get_int(const char *s, const char *k, int *v) {
  if (!btc_config_exist(s, k)) return false;
  *v = atoi((*section(s))[k].c_str());
  return true;
}
static void put(const char *s, const char *k, const std::string &v) {
  if (!section(s)) gStore.push_front(std::make_pair(std::string(s), Entries()));
  (*section(s))[k] = v;
}
bool btc_config_set_int(const char *s, const char *k, int v) { put(s, k, std::to_string(v)); return true; }
bool btc_config_get_bin(const char *s, const char *k, uint8_t *v, size_t *len) {
  if (!btc_config_exist(s, k)) return false;
  const std::string &b = (*section(s))[k];
  if (b.size() > *len) return false;
  memcpy(v, b.data(), b.size());
  *len = b.size();
  return true;
}
bool btc_config_set_bin(const char *s, const char *k, const uint8_t *v, size_t len) { put(s, k, std::string((const char *)v, len)); return true; }
bool btc_config_remove(const char *s, const char *k) { return section(s) && section(s)->erase(k); }
bool btc_config_remove_section(const char *s) {
  for (auto i = gStore.begin(); i != gStore.end(); ++i) if (i->first == s) { gStore.erase(i); return true; }
  return false;
}
static int gLoads = 0;
int btc_storage_load_bonded_devices(void) { return 0; }
int btc_storage_load_bonded_ble_devices(void) { ++gLoads; return 0; }
uint8_t bte_appl_cfg[8] = { 0x0D, 0x04, 0x0F, 0x0F, 0x10, 0x07, 0x00, 0x00 };
uint16_t BTM_ReadConnectability(uint16_t *, uint16_t *) { return 0; }
uint16_t BTM_ReadDiscoverability(uint16_t *, uint16_t *) { return 0; }
static int gAclCloses = 0;
void BTA_DmCloseACL(uint8_t *, uint8_t, uint8_t) { ++gAclCloses; }
uint8_t BTM_IsAclConnectionUp(uint8_t *, uint8_t) { return 1; }
void *btu_get_current_thread(void) { return &gStore; }
bool osi_thread_post(void *, void (*f)(void *), void *c, int, uint32_t) { f(c); return true; }
}

struct Addr {
  uint8_t b[6];
  std::string text() const { char t[18]; snprintf(t, sizeof(t), "%02x:%02x:%02x:%02x:%02x:%02x", b[0], b[1], b[2], b[3], b[4], b[5]); return t; }
};
static Addr parse(const std::string &t) {
  Addr a; unsigned v[6];
  sscanf(t.c_str(), "%x:%x:%x:%x:%x:%x", v, v + 1, v + 2, v + 3, v + 4, v + 5);
  for (int i = 0; i < 6; ++i) a.b[i] = (uint8_t)v[i];
  return a;
}
static std::vector<Addr> bonds(bool le) {
  std::vector<Addr> r;
  for (auto &s : gStore) if (le ? s.second.count("DevType") && (atoi(s.second["DevType"].c_str()) & 2) : s.second.count("LinkKey")) r.push_back(parse(s.first));
  return r;
}
int esp_ble_get_bond_device_num() { return (int)bonds(true).size(); }
esp_err_t esp_ble_get_bond_device_list(int *count, esp_ble_bond_dev_t *list) {
  int n = 0;
  for (const Addr &a : bonds(true)) {
    if (n == *count) break;
    memcpy(list[n].bd_addr, a.b, 6);
    const std::string pid = (*section(a.text()))["LE_KEY_PID"];
    if (pid.size() == 23) {
      list[n].bond_key.key_mask |= ESP_LE_KEY_PID;
      memcpy(list[n].bond_key.pid_key.irk, pid.data(), 16);
      list[n].bond_key.pid_key.addr_type = pid[16];
      memcpy(list[n].bond_key.pid_key.static_addr, pid.data() + 17, 6);
    }
    ++n;
  }
  *count = n;
  return ESP_OK;
}
static const char *const LE_FIELDS[] = { "DevType", "AddrType", "AuthMode", "LE_KEY_PENC", "LE_KEY_PID", "LE_KEY_LENC", "LE_KEY_LID" };
static void stackDeletesLe(const Addr &a) {  // btc_dm_remove_ble_bonding_keys()
  if (!section(a.text())) return;
  for (const char *f : LE_FIELDS) section(a.text())->erase(f);
  if (section(a.text())->empty()) btc_config_remove_section(a.text().c_str());
}
esp_err_t esp_ble_remove_bond_device(uint8_t *a) { Addr x; memcpy(x.b, a, 6); stackDeletesLe(x); return ESP_OK; }
int esp_bt_gap_get_bond_device_num() { return (int)bonds(false).size(); }
esp_err_t esp_bt_gap_get_bond_device_list(int *count, esp_bd_addr_t *list) {
  int n = 0;
  for (const Addr &a : bonds(false)) if (n < *count) memcpy(list[n++], a.b, 6);
  *count = n;
  return ESP_OK;
}
esp_err_t esp_bt_gap_remove_bond_device(uint8_t *a) { Addr x; memcpy(x.b, a, 6); btc_config_remove_section(x.text().c_str()); return ESP_OK; }
static esp_bt_gap_cb_t gClassic = NULL;
esp_err_t esp_bt_gap_register_callback(esp_bt_gap_cb_t f) { gClassic = f; return ESP_OK; }
esp_err_t esp_bt_gap_set_scan_mode(int, int) { return ESP_OK; }
static int gLeCloses = 0;
esp_err_t esp_ble_gatts_close(esp_gatt_if_t, uint16_t) { ++gLeCloses; return ESP_OK; }
esp_err_t esp_ble_gatts_send_indicate(esp_gatt_if_t, uint16_t, uint16_t, uint16_t, uint8_t *, bool) { return ESP_OK; }

// --- phones ---
struct Phone { Addr identity; uint8_t irk[16]; };
static Phone phone(uint8_t n, uint8_t irk) {
  Phone p;
  memset(p.identity.b, n, 6);
  memset(p.irk, irk, 16);
  return p;
}
static Addr rpa(const Phone &p, uint8_t n) {  // a private address of that phone
  uint8_t in[16] = {}, out[16];
  mbedtls_aes_context c;
  mbedtls_aes_setkey_enc(&c, p.irk, 128);  // all bytes alike, so the order does not matter
  in[13] = 0x40; in[14] = n; in[15] = 1;
  mbedtls_aes_crypt_ecb(&c, 1, in, out);
  Addr a = { { 0x40, n, 1, out[13], out[14], out[15] } };
  return a;
}
static void storeLe(const Addr &at, const Phone &p, uint8_t key) {
  const std::string s = at.text();
  btc_config_set_int(s.c_str(), "DevType", 2 | (section(s) && section(s)->count("LinkKey") ? 1 : 0));
  btc_config_set_int(s.c_str(), "AddrType", 1);
  btc_config_set_int(s.c_str(), "AuthMode", 9);
  put(s.c_str(), "LE_KEY_PENC", std::string(28, (char)key));
  put(s.c_str(), "LE_KEY_PID", std::string((const char *)p.irk, 16) + std::string(1, 0) + std::string((const char *)p.identity.b, 6));
  put(s.c_str(), "LE_KEY_LENC", std::string(20, (char)key));
  put(s.c_str(), "LE_KEY_LID", "");
}
static void storeClassic(const Addr &at, uint8_t key) {
  const std::string s = at.text();
  put(s.c_str(), "LinkKey", std::string(16, (char)key));
  put(s.c_str(), "LinkKeyType", "8");
  put(s.c_str(), "PinLength", "16");
  put(s.c_str(), "SCSupport", std::string(1, 1));
}
static int leKey(const Addr &at) { Entries *e = section(at.text()); return e && e->count("LE_KEY_PENC") ? (uint8_t)(*e)["LE_KEY_PENC"][0] : -1; }
static int classicKey(const Addr &at) { Entries *e = section(at.text()); return e && e->count("LinkKey") ? (uint8_t)(*e)["LinkKey"][0] : -1; }

// --- what happens on the air ---
static uint16_t gConn = 0;
static uint16_t connects(const Addr &a) {
  esp_ble_gatts_cb_param_t p = {};
  p.connect.conn_id = ++gConn;
  memcpy(p.connect.remote_bda, a.b, 6);
  pairsvc::gattsEvent(ESP_GATTS_CONNECT_EVT, 1, &p);
  return gConn;
}
static void leaves(uint16_t conn) {
  esp_ble_gatts_cb_param_t p = {};
  p.disconnect.conn_id = conn;
  p.disconnect.reason = 0x13;
  pairsvc::gattsEvent(ESP_GATTS_DISCONNECT_EVT, 1, &p);
}
static bool asks(const Addr &a, bool window) {
  const bool yes = pairsvc::grantPairing(window);
  esp_ble_gap_cb_param_t p = {};
  memcpy(p.ble_security.ble_req.bd_addr, a.b, 6);
  pairsvc::gapEvent(ESP_GAP_BLE_SEC_REQ_EVT, &p);
  return yes;
}
static bool offeredKey() { return (bte_appl_cfg[2] & 8) != 0; }
static void fails(const Addr &a, uint8_t reason = 0x55) {
  stackDeletesLe(a);
  ++gFlushes;
  esp_ble_auth_cmpl_t i = {};
  memcpy(i.bd_addr, a.b, 6);
  i.fail_reason = reason;
  pairsvc::pairingEnded(i);
}
static void reportsSuccess(const Addr &a) {
  esp_ble_auth_cmpl_t i = {};
  memcpy(i.bd_addr, a.b, 6);
  i.success = true;
  pairsvc::pairingEnded(i);
}
static void classicEvent(esp_bt_gap_cb_event_t e, const Addr &a, int stat) {
  esp_bt_gap_cb_param_t p = {};
  memcpy(p.auth_cmpl.bda, a.b, 6); p.auth_cmpl.stat = stat;
  memcpy(p.acl_conn_cmpl_stat.bda, a.b, 6); p.acl_conn_cmpl_stat.stat = stat;
  memcpy(p.acl_disconn_cmpl_stat.bda, a.b, 6);
  gClassic(e, &p);
}
static void pairs(const Addr &a, const Phone &p, uint8_t key) {  // the whole exchange, after asks()
  esp_ble_gap_cb_param_t e = {};
  e.ble_security.ble_key.key_type = ESP_LE_KEY_PENC;
  pairsvc::gapEvent(ESP_GAP_BLE_KEY_EVT, &e);
  e.ble_security.ble_key.key_type = ESP_LE_KEY_PID;
  memcpy(e.ble_security.ble_key.p_key_value.pid_key.static_addr, p.identity.b, 6);
  pairsvc::gapEvent(ESP_GAP_BLE_KEY_EVT, &e);
  if (offeredKey()) {
    storeClassic(p.identity, key);
    classicEvent(ESP_BT_GAP_AUTH_CMPL_EVT, p.identity, 0);
  }
  storeLe(a, p, key);
  reportsSuccess(a);
}
static void turns(int n = 1200, bool updating = false) {  // of loop()
  for (int i = 0; i < n; i += 100) {
    gNow += 100;
    pairsvc::bondLoop(gNow, updating);
    pairsvc::loop(gNow);
  }
}
static void audio(esp_a2d_connection_state_t s, const Addr &a) { pairsvc::audioState(s, a.b); }

static const Phone A = phone(0xA1, 0x11), B = phone(0xB2, 0x22);
static uint16_t gLinks[16]; static int gUp = 0;
static uint16_t link(const Addr &a) { return gLinks[gUp++] = connects(a); }
static void begin(const char *name) {  // a badge that knows A, with both keys, and nothing else
  gTest = name;
  while (gUp > 0) leaves(gLinks[--gUp]);
  gStore.clear();
  pairsvc::startForget(gNow);
  for (int i = 0; i < 40 && pairsvc::forgetting(); ++i) { gNow += 100; pairsvc::forgetLoop(gNow); }
  CHECK(!pairsvc::forgetting(), "starts empty");
  storeLe(rpa(A, 1), A, 1);
  storeClassic(A.identity, 1);
  // Two pairings that fail without the offer or work: the count of K39 starts at nothing
  const uint16_t c = connects(rpa(B, 99));
  asks(rpa(B, 99), true); fails(rpa(B, 99));
  leaves(c);
  pairsvc::windowOpened();
  asks(rpa(B, 99), true); fails(rpa(B, 99));
  pairsvc::windowOpened();
  turns();
  gLog.clear();
  gFlushes = gLoads = gLeCloses = gAclCloses = 0;
}
static bool untouched() {
  return bonds(true).size() == 1 && bonds(false).size() == 1 && leKey(rpa(A, 1)) == 1 && classicKey(A.identity) == 1 &&
    (*section(rpa(A, 1).text()))["LE_KEY_PID"].size() == 23 && (*section(rpa(A, 1).text()))["DevType"] == "2" &&
    (*section(rpa(A, 1).text()))["AddrType"] == "1" && (*section(rpa(A, 1).text()))["AuthMode"] == "9" &&
    section(rpa(A, 1).text())->count("LE_KEY_LID") == 1 && (*section(rpa(A, 1).text()))["LE_KEY_LENC"].size() == 20;
}

static void leavesNoTrace() {
  const Addr at = rpa(A, 1);
  for (int window = 0; window < 2; ++window) {
    for (int gone = 0; gone < 2; ++gone) {
      begin("KV26 a failed or refused request leaves no trace");
      const uint16_t c = link(at);
      CHECK(asks(at, window) == (window == 1), "the window answers");
      if (gone) leaves(c);                  // the end of the link comes before the end of the pairing
      fails(at, window ? 0x55 : 0x56);
      CHECK(bonds(true).empty(), "the stack has deleted the bond");
      if (!gone) leaves(c);
      turns();
      CHECK(untouched(), "both bonds are as before");
      CHECK(gLoads == 1, "and in memory again");
      pairsvc::windowOpened();
      turns(60000);
      CHECK(untouched() && gFlushes == 2, "also in the next window, and nothing more is written");
    }
  }
  begin("KV26 without asking");
  link(at);
  fails(at, 0x50);
  turns();
  CHECK(untouched(), "a malformed request");
  begin("KV26 again and again");
  for (int i = 0; i < 20; ++i) { const uint16_t c = connects(at); asks(at, i % 2); fails(at); leaves(c); if (i % 3 == 0) turns(); }
  turns();
  CHECK(untouched(), "still there");
}

static void replaces() {
  begin("KV27 the phone forgot the badge and pairs again");
  const Addr old = rpa(A, 1), now = rpa(A, 2);
  uint16_t c = link(now);
  asks(now, false); fails(now, 0x56); leaves(c);
  turns();
  pairsvc::windowOpened();
  link(now);
  CHECK(asks(now, true) && offeredKey(), "it gets the audio key although its old Classic bond is stored");
  CHECK(untouched(), "nothing is deleted first");
  pairs(now, A, 7);
  turns();
  CHECK(bonds(true).size() == 1 && leKey(now) == 7 && leKey(old) == -1 && bonds(false).size() == 1 && classicKey(A.identity) == 7, "one bond of each kind, the new ones");
  CHECK(gLeCloses == 0 && gAclCloses == 0, "no link is closed");

  begin("KV28 the same identity address with another identity key");
  Phone other = A;
  memset(other.irk, 0x77, 16);
  const Addr at = rpa(other, 5);
  link(at);
  CHECK(asks(at, true) && !offeredKey(), "nobody known asks, so no audio key");
  CHECK(untouched(), "nothing yet");
  audio(ESP_A2D_CONNECTION_STATE_CONNECTED, B.identity);
  pairs(at, other, 8);
  turns();
  CHECK(bonds(true).size() == 1 && leKey(at) == 8, "the pairing made in the window stays, the older one goes");
  CHECK(gLeCloses == 0 && gAclCloses == 0, "no link is closed, and audio goes on");
  audio(ESP_A2D_CONNECTION_STATE_DISCONNECTED, B.identity);

  begin("KV28 a claim that was not true");
  Phone c2 = phone(0xC3, 0x33);
  link(old);                                                        // recorded address of A
  asks(old, true);
  stackDeletesLe(old);
  pairs(old, c2, 9);
  turns();
  CHECK(classicKey(c2.identity) == 9 && classicKey(A.identity) == 1, "A's Classic key is not touched");
}

static void secondReview() {
  const Addr a1 = rpa(A, 1), a2 = rpa(A, 2), a4 = rpa(A, 4);
  begin("KV32 the end of a pairing is reported after another phone took the link's place");
  uint16_t c = link(a1);
  asks(a1, false); leaves(c);
  for (int i = 0; i < 4; ++i) { storeLe(rpa(B, 10 + i), phone(0xD0 + i, 0x40 + i), 5); link(rpa(B, 10 + i)); }
  fails(a1);
  turns();
  CHECK(leKey(a1) == 1 && bonds(true).size() == 5, "the bond comes back");

  begin("KV32 a known phone comes back while another pairs without the audio key");
  storeLe(rpa(B, 1), B, 5);
  storeClassic(B.identity, 5);
  leaves(connects(rpa(B, 50)));               // the badge looks at its bonds again
  turns();
  link(a2); link(rpa(B, 1));
  asks(a2, true);
  CHECK(!offeredKey(), "no offer");
  reportsSuccess(rpa(B, 1));
  CHECK(logged("known phone") && !logged("newly paired"), "that is no new phone");
  const uint16_t x = link(rpa(B, 7));
  pairsvc::grantPairing(false); fails(rpa(B, 7), 0x56); leaves(x);
  pairs(a2, A, 7);
  CHECK(logged("newly paired"), "this one is");
  turns();
  CHECK(leKey(a1) == -1 && leKey(a2) == 7 && classicKey(A.identity) == -1 && classicKey(B.identity) == 5 && leKey(rpa(B, 1)) == 5, "and replaces its own bonds only");

  begin("KV32 says it is A, and pairs as somebody else, without the audio key");
  storeClassic(B.identity, 5);
  link(a4);
  asks(a4, true);
  pairs(a4, phone(0xC3, 0x33), 9);
  turns();
  CHECK(classicKey(A.identity) == 1 && leKey(a1) == 1, "A keeps both");

  begin("KV32 pairs twice during an update");
  link(a2); asks(a2, true); pairs(a2, A, 7);
  link(a4); asks(a4, true); pairs(a4, A, 8);
  turns(1000, true);
  turns();
  CHECK(bonds(true).size() == 1 && leKey(a4) == 8, "the last one counts");

  begin("KV32 the newest bond is lost while an older one is still there");
  c = link(a2); asks(a2, true); pairs(a2, A, 7); leaves(c);
  c = link(a2); asks(a2, false); fails(a2); leaves(c);
  turns(1000, true);
  turns();
  CHECK(bonds(true).size() == 1 && leKey(a2) == 7, "it comes back, and the older one goes");

  begin("KV32 paired twice, and the newer one is lost");
  c = link(a2); asks(a2, true); pairs(a2, A, 7); leaves(c);
  c = link(a4); asks(a4, true); pairs(a4, A, 8); leaves(c);
  c = link(a4); asks(a4, false); fails(a4); leaves(c);
  turns(1000, true);
  turns();
  CHECK(bonds(true).size() == 1 && leKey(a4) == 8, "the newer one comes back");

  begin("KV32 a device with an old address of A stays while A pairs again, and then fails");
  link(a1);
  c = link(a2); asks(a2, true); pairs(a2, A, 7);
  turns();
  CHECK(leKey(a1) == -1, "the old bond is replaced");
  fails(a1, 0x50);
  turns();
  pairsvc::startBonds();
  CHECK(bonds(true).size() == 1 && leKey(a2) == 7, "and does not return, nor cost the new one at a restart");

  begin("KV32 two phones pair without the audio key during an update");
  storeLe(rpa(B, 1), B, 5);
  storeClassic(B.identity, 5);
  leaves(connects(rpa(B, 50)));               // the badge looks at its bonds again
  turns();
  c = link(a2); asks(a2, true); pairs(a2, A, 7); leaves(c);
  c = link(rpa(B, 2)); asks(rpa(B, 2), true); pairs(rpa(B, 2), B, 8); leaves(c);
  turns(1000, true);
  CHECK(bonds(false).size() == 2, "it waits");
  turns();
  CHECK(bonds(false).empty() && leKey(a2) == 7 && leKey(rpa(B, 2)) == 8 && bonds(true).size() == 2, "both old Classic keys go");
}

static void update() {
  begin("KV29 nothing is written during an update");
  const Addr at = rpa(A, 1), now = rpa(A, 2);
  uint16_t c = link(at);
  asks(at, false); fails(at); leaves(c);
  const int before = gFlushes;
  turns(5000, true);
  CHECK(gFlushes == before && gLoads == 0 && bonds(true).empty(), "it waits");
  turns();
  CHECK(untouched() && gLoads == 1, "done afterwards");
  link(now);
  asks(now, true);
  pairs(now, A, 7);
  gFlushes = 0;
  turns(5000, true);
  CHECK(gFlushes == 0 && bonds(true).size() == 2, "the older bond stays for now");
  turns();
  CHECK(bonds(true).size() == 1 && leKey(now) == 7, "and goes afterwards");

  begin("KV29 paired again before the lost bond could come back");
  c = link(at);
  asks(at, false); fails(at); leaves(c);
  link(now);
  asks(now, true);
  pairs(now, A, 7);
  turns(1000, true);
  turns();
  CHECK(bonds(true).size() == 1 && leKey(now) == 7, "the old one does not return");

  begin("KV29 forgetting");
  c = link(at);
  asks(at, false); fails(at); leaves(c);
  pairsvc::startForget(gNow);
  c = connects(at); fails(at); leaves(c);
  for (int i = 0; i < 100 && pairsvc::forgetting(); ++i) { pairsvc::forgetLoop(gNow); turns(100); }
  turns(3000);
  CHECK(!pairsvc::forgetting() && gStore.empty(), "a forgotten bond does not come back");
}

static void classicOfAPlainPairing() {
  const Addr now = rpa(A, 2);
  for (int how = 0; how < 4; ++how) {
    begin("KV30 a known phone pairs without the audio key");
    storeClassic(B.identity, 5);              // another phone's bond: no offer (K2)
    link(now);
    CHECK(asks(now, true) && !offeredKey(), "no offer");
    pairs(now, A, 7);
    if (how == 1 || how == 2) classicEvent(ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT, A.identity, ESP_BT_STATUS_HCI_SUCCESS);
    if (how == 2) audio(ESP_A2D_CONNECTION_STATE_CONNECTED, A.identity);
    if (how == 3) storeClassic(A.identity, 6);
    turns();
    if (how == 0) CHECK(classicKey(A.identity) == -1, "its Classic key from before goes");
    if (how == 1 || how == 2) CHECK(classicKey(A.identity) == 1, "not while a Classic link is up");
    if (how == 2) audio(ESP_A2D_CONNECTION_STATE_DISCONNECTED, A.identity);
    if (how == 1 || how == 2) classicEvent(ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT, A.identity, 0);
    turns();
    if (how == 1) CHECK(classicKey(A.identity) == -1, "but afterwards");
    if (how == 2) CHECK(classicKey(A.identity) == 1, "a key that worked stays");
    if (how == 3) CHECK(classicKey(A.identity) == 6, "a key made since stays");
    CHECK(classicKey(B.identity) == 5, "nobody else's");
  }
}

static void raceNew() { link(rpa(A, 2)); asks(rpa(A, 2), true); }
static void raceNext() { fails(rpa(B, 1)); asks(rpa(B, 1), true); }
static void races() {
  int ran = 0;
  for (int other = 0; other < 2; ++other) for (int k = 1; k < 60; ++k) {
    begin("KV31 a phone connects and asks in the middle of loop()");
    if (other) {                              // another phone is there already
      link(rpa(B, 3));
      reportsSuccess(rpa(B, 3));
      pairsvc::loop(gNow);
    }
    gExits = 0; gRaceAt = k; gRace = raceNew;
    pairsvc::bondLoop(gNow, false);
    pairsvc::loop(gNow);
    if (gRace != NULL) { gRace = NULL; break; }
    ++ran;
    turns(300);
    CHECK(pairsvc::classicClosed(), "its pairing still runs");
    pairs(rpa(A, 2), A, 7);
    CHECK(logged("newly paired"), "and counts as one");
    turns();
    CHECK(bonds(true).size() == 1 && leKey(rpa(A, 2)) == 7, "with one bond");
  }
  CHECK(ran >= 3, "really in the middle");
  ran = 0;
  for (int k = 1; k < 60; ++k) {
    begin("KV31 an offered pairing ends, and the next begins, as loop() gives it up");
    btc_config_remove_section(A.identity.text().c_str());
    link(rpa(B, 1));
    asks(rpa(B, 1), true);
    CHECK(offeredKey(), "offered");
    gNow += 35000;
    gExits = 0; gRaceAt = k; gRace = raceNext;
    pairsvc::loop(gNow);
    if (gRace != NULL) { gRace = NULL; break; }
    ++ran;
    pairsvc::loop(gNow);
    CHECK(pairsvc::classicClosed() == offeredKey(), "the next one is not given up in its place");
    if (k == 1) CHECK(offeredKey(), "the first failure keeps the offer: it counted once");
    pairs(rpa(B, 1), B, 7);
    CHECK(logged("newly paired"), "and works");
  }
  CHECK(ran >= 1, "really in the middle");
}

int main() {
  static BLEService service;
  pairsvc::takeOverClassicEvents(NULL);
  pairsvc::begin(&service);
  const Addr o1 = rpa(A, 3), o2 = rpa(A, 4);
  gTest = "K36 at the start";
  storeLe(o1, A, 1);
  storeLe(o2, A, 2);
  pairsvc::startBonds();
  CHECK(bonds(true).size() == 1 && leKey(o2) == 2 && gLoads == 1, "the newest stays and is loaded");
  leavesNoTrace();
  replaces();
  secondReview();
  update();
  classicOfAPlainPairing();
  races();
  printf("%d passed, %d failed\n", gPassed, gFailed);
  return gFailed != 0;
}
