#pragma once
// The badge side of the player link (SPEC-PLAYER.md): the PLAYER, NOW_PLAYING and LED_FRAME characteristics, the
// per-connection subscriptions, the command queue and the hand-off of AVRCP metadata to loop().
#include <stddef.h>
#include <stdint.h>
#include <esp_gatts_api.h>
#include "badge_player.h"

class BLEService;

namespace playersvc {

// Creates the three characteristics on `service`, before service->start(). `caps`: what PLAYER reports (N3).
void begin(BLEService *service, uint32_t caps);

// From the Bluetooth tasks
void gattsEvent(esp_gatts_cb_event_t event, esp_gatt_if_t gattsIf, esp_ble_gatts_cb_param_t *param);
void queueCommand(uint16_t connId, const uint8_t *data, size_t len);  // a COMMAND write (N4, N8)
void metadata(uint8_t id, const uint8_t *text);         // set_avrc_metadata_callback (N11)
void sourceDisconnected();                              // N12, NA15
void sourceConnected();

// From loop() only
bool nextCommand(uint32_t nowMs, player::Command *out); // N9
player::SleepTimer &sleepTimer();
// What loop() knows and PLAYER reports (SPEC-V3 VA12, SPEC-PADS PS5)
struct Lights { bool dimmedOff, switchedOff; uint8_t padChanges; };
void loop(uint32_t nowMs, bool sourceConnected, const Lights &lights);  // publishes PLAYER and NOW_PLAYING
void frameShown(uint32_t nowMs, const ledfx::Rgb frame[ledfx::NUM_LEDS], bool paused);  // N13

}  // namespace playersvc
