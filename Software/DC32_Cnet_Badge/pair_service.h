#pragma once
// One-step audio pairing: ESP-IDF glue around badge_pair (SPEC-PAIR.md). Offers the audio key while pairing, watches
// both kinds of Bluetooth bond, and owns the AUDIO_LINK characteristic.
#include <esp_a2dp_api.h>
#include <esp_gap_ble_api.h>
#include <esp_gap_bt_api.h>
#include <esp_gatts_api.h>
#include <stddef.h>
#include <stdint.h>
#include "badge_pair.h"

class BLEService;

namespace pairsvc {

// In setup(), in this order
// After a2dp_sink.start() and before BLEDevice::init(): also looks whether this is the SDK we know (K4).
// `next` still gets every event.
void takeOverClassicEvents(esp_bt_gap_cb_t next);
uint8_t begin(BLEService *service);                // before service->start(); returns the keys to ask the public API for
bool usable();                                     // K4

// Any task
bool forgetting();                                 // K6: nobody may connect or pair
bool classicClosed();                              // K5, K6, K33: Classic must not answer now
bool calling();                                    // K32: a call of the badge is under way
void callCameTooLate();                            // K31: counted here, printed by loop()

// From the Bluetooth tasks
bool grantPairing(bool windowOpen);                               // onSecurityRequest(): the answer, and K2's offer
void pairingEnded(const esp_ble_auth_cmpl_t &info);               // onAuthenticationComplete()
void gapEvent(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);
void gattsEvent(esp_gatts_cb_event_t event, esp_gatt_if_t gattsIf, esp_ble_gatts_cb_param_t *param);
void audioState(esp_a2d_connection_state_t state, const uint8_t peer[6]);

// From loop() only
void windowOpened();                                              // K3, K27
void startForget(uint32_t nowMs);                                 // K6: every phone, both kinds of bond
// Runs a started forget. The caller does FORGET_CLOSE (audio and advertising; the LE links are closed here), DONE and
// GAVE_UP; the bonds are removed here.
pairing::ForgetStep forgetLoop(uint32_t nowMs);
// COMMAND 27 from connection `connId` (K10). True: call `out` now.
bool pageRequested(uint32_t nowMs, uint16_t connId, bool updating, uint8_t out[6]);
// After a start: call the last phone (K25). `last`: the recorded one, or NULL. After begin().
void startReconnect(uint32_t nowMs, const uint8_t last[6]);
bool reconnectLoop(uint32_t nowMs, bool updating, uint8_t out[6]);  // true: call `out` now
// K36, K37, in setup() before anybody can connect. `stale`: what newStalePhones() gave last.
void startBonds(const uint8_t *stale, size_t len);
const size_t STALE_LEN = pairing::StalePhones::MAX * 6;
bool newStalePhones(uint8_t out[STALE_LEN], size_t *len);         // true once per change: record them (K37)
bool newAudioPhone(uint8_t out[6]);                               // true once per change: record `out` (K26)
void closeForRestart();                                           // K33: in every turn from DONE to the restart
// True: make the badge connectable on Classic again (K5, K12)
bool loop(uint32_t nowMs, bool windowOpen);

}  // namespace pairsvc
