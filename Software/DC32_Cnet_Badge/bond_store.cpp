#include "bond_store.h"

#include <stdio.h>
#include <string.h>

// btc_config.h of the pinned SDK (core 2.0.12, ESP-IDF 4.4.5), not a public header. A section is an address in text.
extern "C" {
void btc_config_lock(void);
void btc_config_unlock(void);
void btc_config_flush(void);  // writes flash
bool btc_config_exist(const char *section, const char *key);
bool btc_config_get_int(const char *section, const char *key, int *value);
bool btc_config_set_int(const char *section, const char *key, int value);
bool btc_config_get_bin(const char *section, const char *key, uint8_t *value, size_t *length);
bool btc_config_set_bin(const char *section, const char *key, const uint8_t *value, size_t length);
bool btc_config_remove(const char *section, const char *key);
bool btc_config_remove_section(const char *section);
}

namespace bondstore {

namespace {

const char *const VALUES[LE_VALUES] = { "DevType", "AddrType", "AuthMode" };
const int DEV_TYPE = 0, DEV_CLASSIC = 1, DEV_LE = 2;
const char *const KEYS[LE_KEYS] = { "LE_KEY_PENC", "LE_KEY_PID", "LE_KEY_PCSRK", "LE_KEY_LENC", "LE_KEY_LID", "LE_KEY_LCSRK" };
const int PID = 1;
const size_t PID_ADDR_TYPE = 16, PID_ADDR = 17, PID_LEN = 23;  // tBTM_LE_PID_KEYS: identity key, address type, address
const char *const CLASSIC[] = { "LinkKeyType", "PinLength", "LinkKey", "SCSupport" };

struct Lock {
  Lock() { btc_config_lock(); }
  ~Lock() { btc_config_unlock(); }
};

struct Section {
  char name[18];
  explicit Section(const uint8_t a[6]) {
    snprintf(name, sizeof(name), "%02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5]);
  }
};

bool readLe(const uint8_t addr[6], LeBond *out) {  // with the lock
  memset(out, 0, sizeof(*out));
  memcpy(out->addr, addr, 6);
  const Section s(addr);
  size_t used = 0;
  bool any = false;
  for (int i = 0; i < LE_KEYS; ++i) {
    if (!btc_config_exist(s.name, KEYS[i])) continue;
    size_t len = sizeof(out->data) - used;
    if (!btc_config_get_bin(s.name, KEYS[i], out->data + used, &len)) return false;
    out->hasKey[i] = any = true;
    out->len[i] = (uint8_t)len;
    used += len;
  }
  for (int i = 0; i < LE_VALUES; ++i) out->has[i] = btc_config_get_int(s.name, VALUES[i], &out->value[i]);
  return out->used = any;
}

bool readClassic(const char *section, uint8_t out[KEY_LEN]) {  // with the lock
  size_t len = KEY_LEN;
  return btc_config_get_bin(section, "LinkKey", out, &len) && len == (size_t)KEY_LEN;
}

}  // namespace

bool copyLe(const uint8_t addr[6], LeBond *out) {
  Lock lock;
  return readLe(addr, out);
}

bool identityOf(const LeBond &bond, uint8_t out[6]) {
  if (!bond.used || !bond.hasKey[PID] || bond.len[PID] < PID_LEN) return false;
  const uint8_t *pid = bond.data + bond.len[0];
  if (pid[PID_ADDR_TYPE] != 0) return false;  // not public
  memcpy(out, pid + PID_ADDR, 6);
  return true;
}

bool classicKey(const uint8_t addr[6], uint8_t out[KEY_LEN]) {
  Lock lock;
  return readClassic(Section(addr).name, out);
}

bool sameLeKeys(const LeBond &a, const LeBond &b) {
  return a.used && b.used && memcmp(a.hasKey, b.hasKey, sizeof(a.hasKey)) == 0 &&
    memcmp(a.len, b.len, sizeof(a.len)) == 0 && memcmp(a.data, b.data, sizeof(a.data)) == 0;
}

bool putBackLe(const LeBond &bond) {
  if (!bond.used) return false;
  Lock lock;
  const Section s(bond.addr);
  for (int i = 0; i < LE_KEYS; ++i) {
    if (btc_config_exist(s.name, KEYS[i])) return false;
  }
  int type = 0;
  btc_config_get_int(s.name, VALUES[DEV_TYPE], &type);  // Classic may use the same section
  for (int i = 0; i < LE_VALUES; ++i) {
    if (bond.has[i]) btc_config_set_int(s.name, VALUES[i], i == DEV_TYPE ? (bond.value[i] & DEV_LE) | type : bond.value[i]);
  }
  const uint8_t *data = bond.data;
  for (int i = 0; i < LE_KEYS; ++i) {
    if (bond.hasKey[i]) btc_config_set_bin(s.name, KEYS[i], data, bond.len[i]);
    data += bond.len[i];
  }
  btc_config_flush();
  return true;
}

bool removeLe(const LeBond &bond) {
  Lock lock;
  LeBond now;
  if (!readLe(bond.addr, &now) || !sameLeKeys(now, bond)) return false;
  const Section s(bond.addr);
  if (btc_config_exist(s.name, "LinkKey")) {  // Classic uses the same section
    for (int i = 0; i < LE_KEYS; ++i) {
      if (now.hasKey[i]) btc_config_remove(s.name, KEYS[i]);
    }
    for (int i = 0; i < LE_VALUES; ++i) {
      if (i != DEV_TYPE && now.has[i]) btc_config_remove(s.name, VALUES[i]);
    }
    btc_config_set_int(s.name, VALUES[DEV_TYPE], DEV_CLASSIC);
  } else {
    btc_config_remove_section(s.name);
  }
  btc_config_flush();
  return true;
}

bool removeClassic(const uint8_t addr[6], const uint8_t key[KEY_LEN], bool (*still)(const uint8_t addr[6])) {
  Lock lock;
  const Section s(addr);
  uint8_t now[KEY_LEN];
  if (!readClassic(s.name, now) || memcmp(now, key, KEY_LEN) != 0 || !still(addr)) return false;
  for (size_t i = 0; i < sizeof(CLASSIC) / sizeof(CLASSIC[0]); ++i) {
    if (btc_config_exist(s.name, CLASSIC[i])) btc_config_remove(s.name, CLASSIC[i]);
  }
  btc_config_flush();
  return true;
}

}  // namespace bondstore
