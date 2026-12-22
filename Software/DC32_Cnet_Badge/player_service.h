#pragma once
// The badge side of the player link (SPEC-PLAYER.md): the PLAYER, NOW_PLAYING and LED_FRAME characteristics, the
// per-connection subscriptions, the command queue and the hand-off of AVRCP metadata to loop().
#include <stddef.h>
#include <stdint.h>
#include "badge_player.h"

class BLEService;

namespace playersvc {

// Creates the three characteristics on `service`, before service->start(). Installs the custom GATTS handler.
void begin(BLEService *service);

// From the Bluetooth tasks
void queueCommand(const uint8_t *data, size_t len);     // a COMMAND write (N4, N8)
void metadata(uint8_t id, const uint8_t *text);         // set_avrc_metadata_callback (N11)
void sourceDisconnected();                              // N12, NA15
void sourceConnected();

// From loop() only
bool nextCommand(uint32_t nowMs, player::Command *out); // N9
player::SleepTimer &sleepTimer();
void loop(uint32_t nowMs, bool sourceConnected, bool lightsOff);  // publishes PLAYER and NOW_PLAYING
void frameShown(uint32_t nowMs, const ledfx::Rgb frame[ledfx::NUM_LEDS], bool paused);  // N13

}  // namespace playersvc
