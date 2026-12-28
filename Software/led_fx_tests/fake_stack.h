#pragma once
// Just enough of Arduino, the BLE library and Bluedroid to run pair_service.cpp on the host (SPEC-PAIR KV25..KV30).
// run_host_tests.sh makes a header of each name pair_service.cpp includes, all of which come here.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef FAKE_IDF_PATCH
#define FAKE_IDF_PATCH 5
#endif
#define ESP_IDF_VERSION_VAL(major, minor, patch) ((major << 16) | (minor << 8) | (patch))
#define ESP_IDF_VERSION ESP_IDF_VERSION_VAL(4, 4, FAKE_IDF_PATCH)
#define RTC_NOINIT_ATTR
uint32_t millis();
struct FakeSerial {
  int printf(const char *f, ...) __attribute__((format(printf, 2, 3)));
  void println(const char *s);
};
extern FakeSerial Serial;

struct portMUX_TYPE { int depth; };
#define portMUX_INITIALIZER_UNLOCKED { 0 }
void portENTER_CRITICAL(portMUX_TYPE *m);
void portEXIT_CRITICAL(portMUX_TYPE *m);

typedef int esp_err_t;
const esp_err_t ESP_OK = 0;
typedef uint8_t esp_bd_addr_t[6];
typedef uint8_t esp_gatt_if_t;
const esp_gatt_if_t ESP_GATT_IF_NONE = 0xFF;

enum esp_a2d_connection_state_t {
  ESP_A2D_CONNECTION_STATE_DISCONNECTED, ESP_A2D_CONNECTION_STATE_CONNECTING, ESP_A2D_CONNECTION_STATE_CONNECTED,
  ESP_A2D_CONNECTION_STATE_DISCONNECTING
};

const uint8_t ESP_LE_KEY_PENC = 1, ESP_LE_KEY_PID = 2, ESP_LE_KEY_PCSRK = 4, ESP_LE_KEY_PLK = 8, ESP_LE_KEY_LLK = 128,
  ESP_LE_KEY_LENC = 16, ESP_LE_KEY_LID = 32, ESP_LE_KEY_LCSRK = 64;
typedef uint8_t esp_ble_key_type_t;
enum { BLE_ADDR_TYPE_PUBLIC = 0 };
struct esp_ble_pid_keys_t { uint8_t irk[16]; int addr_type; esp_bd_addr_t static_addr; };
struct esp_ble_bond_key_info_t { uint8_t key_mask; esp_ble_pid_keys_t pid_key; };
struct esp_ble_bond_dev_t { esp_bd_addr_t bd_addr; esp_ble_bond_key_info_t bond_key; };
struct esp_ble_auth_cmpl_t { esp_bd_addr_t bd_addr; bool success; uint8_t fail_reason; };
struct esp_ble_key_t { esp_bd_addr_t bd_addr; esp_ble_key_type_t key_type; struct { esp_ble_pid_keys_t pid_key; } p_key_value; };
enum esp_gap_ble_cb_event_t { ESP_GAP_BLE_SEC_REQ_EVT, ESP_GAP_BLE_KEY_EVT, ESP_GAP_BLE_REMOVE_BOND_DEV_COMPLETE_EVT };
struct esp_ble_gap_cb_param_t {
  struct { struct { esp_bd_addr_t bd_addr; } ble_req; esp_ble_key_t ble_key; } ble_security;
  struct { int status; esp_bd_addr_t bd_addr; } remove_bond_dev_cmpl;
};
int esp_ble_get_bond_device_num();
esp_err_t esp_ble_get_bond_device_list(int *count, esp_ble_bond_dev_t *list);
esp_err_t esp_ble_remove_bond_device(uint8_t *addr);

enum { ESP_BT_STATUS_SUCCESS = 0, ESP_BT_STATUS_HCI_SUCCESS = 0x100 };
enum { ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE };
enum esp_bt_gap_cb_event_t {
  ESP_BT_GAP_AUTH_CMPL_EVT, ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT, ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT,
  ESP_BT_GAP_REMOVE_BOND_DEV_COMPLETE_EVT
};
struct esp_bt_gap_cb_param_t {
  struct { esp_bd_addr_t bda; int stat; } auth_cmpl;
  struct { esp_bd_addr_t bda; int stat; } acl_conn_cmpl_stat;
  struct { esp_bd_addr_t bda; int reason; } acl_disconn_cmpl_stat;
  struct { esp_bd_addr_t bda; int status; } remove_bond_dev_cmpl;
};
typedef void (*esp_bt_gap_cb_t)(esp_bt_gap_cb_event_t, esp_bt_gap_cb_param_t *);
esp_err_t esp_bt_gap_register_callback(esp_bt_gap_cb_t);
esp_err_t esp_bt_gap_set_scan_mode(int, int);
int esp_bt_gap_get_bond_device_num();
esp_err_t esp_bt_gap_get_bond_device_list(int *count, esp_bd_addr_t *list);
esp_err_t esp_bt_gap_remove_bond_device(uint8_t *addr);

enum { ESP_GATT_OK = 0, ESP_GATT_CONGESTED = 0x8f, ESP_GATT_PERM_READ_ENCRYPTED = 2, ESP_GATT_PERM_WRITE_ENCRYPTED = 32 };
enum esp_gatts_cb_event_t {
  ESP_GATTS_CONNECT_EVT, ESP_GATTS_DISCONNECT_EVT, ESP_GATTS_CONGEST_EVT, ESP_GATTS_CONF_EVT, ESP_GATTS_WRITE_EVT
};
struct esp_ble_gatts_cb_param_t {
  struct { uint16_t conn_id; esp_bd_addr_t remote_bda; } connect;
  struct { uint16_t conn_id; int reason; } disconnect;
  struct { uint16_t conn_id; bool congested; } congest;
  struct { uint16_t conn_id, handle; int status; } conf;
  struct { uint16_t conn_id, handle, len; bool is_prep; uint8_t *value; } write;
  struct { uint16_t conn_id; } read;
};
esp_err_t esp_ble_gatts_close(esp_gatt_if_t, uint16_t);
esp_err_t esp_ble_gatts_send_indicate(esp_gatt_if_t, uint16_t, uint16_t, uint16_t, uint8_t *, bool);

struct BLE2902 { void setAccessPermissions(int) {} uint16_t getHandle() { return 2; } };
struct BLECharacteristic;
struct BLECharacteristicCallbacks {
  virtual ~BLECharacteristicCallbacks() {}
  virtual void onRead(BLECharacteristic *, esp_ble_gatts_cb_param_t *) {}
};
struct BLECharacteristic {
  enum { PROPERTY_READ = 1, PROPERTY_NOTIFY = 2 };
  void setAccessPermissions(int) {}
  void addDescriptor(BLE2902 *) {}
  void setCallbacks(BLECharacteristicCallbacks *) {}
  void setValue(uint8_t *, size_t) {}
  uint16_t getHandle() { return 1; }
};
class BLEService {
public:
  BLECharacteristic *createCharacteristic(const char *, int) { static BLECharacteristic c; return &c; }
};

struct mbedtls_aes_context { uint8_t key[16]; };
enum { MBEDTLS_AES_ENCRYPT = 1 };
inline void mbedtls_aes_init(mbedtls_aes_context *) {}
inline void mbedtls_aes_free(mbedtls_aes_context *) {}
inline int mbedtls_aes_setkey_enc(mbedtls_aes_context *c, const uint8_t *key, int) { memcpy(c->key, key, 16); return 0; }
inline int mbedtls_aes_crypt_ecb(mbedtls_aes_context *c, int, const uint8_t in[16], uint8_t out[16]) {  // no AES: any function of both
  uint32_t h = 2166136261u;
  for (int i = 0; i < 32; ++i) h = (h ^ (i < 16 ? c->key[i] : in[i - 16])) * 16777619u;
  for (int i = 0; i < 16; ++i) out[i] = (uint8_t)((h = h * 1103515245u + 12345u) >> 16);
  return 0;
}
