#pragma once
// The badge side of firmware updates over BLE (SPEC-OTA.md): the INFO, OTA_CONTROL and OTA_DATA
// characteristics, the OTA task that owns every flash call, and the post-update health check.
#include <stdint.h>
#include "led_fx.h"

class BLEService;

namespace otasvc {

// Creates the three characteristics on `service` (before service->start()) and the OTA task.
void begin(BLEService *service);
// From BLEServerCallbacks (Bluetooth task): a link came or went.
void linkUp(uint16_t connId, const uint8_t bda[6], uint16_t handle, uint16_t interval, uint16_t latency, uint16_t timeout);
void linkDown(uint16_t connId, int reason);
// From loop(): A2DP started or AVRCP playing (G6).
void setPlaying(bool playing);
// An update is running (PREPARING, RECEIVING or VERIFYING): Play must not start music, settings saves wait and
// FORGET_BONDS is refused (G6).
bool active();
// The update is done and the badge restarts within RESTART_DELAY_MS (G5, G17).
bool restarting();
// loop() only, for what must not begin during an update (SPEC-PAIR K32). BEGIN is admitted in the OTA task; while a Gate
// exists it waits, so updating() stays true to its word. Keep it short, and never two at once.
class Gate {
public:
  Gate();
  ~Gate();
  bool updating() const { return active(); }
  // The badge is calling a phone over Classic: an update that begins now waits for the end of it (G16)
  void setCalling(bool calling);
private:
  Gate(const Gate &);
  Gate &operator=(const Gate &);
};
// From loop(): what the link does during a transfer, for the serial log (G19).
void watchLoop(uint32_t nowMs);
// From loop(), trial builds only (G21): switches the variant of a transfer on and off and prints its result. Returns
// what the sketch has to do with the LE advertising.
enum Advertising { ADV_LEAVE, ADV_STOP, ADV_START };
Advertising trialLoop();
// GAP event hook (Bluetooth task): the answer to watchLoop()'s question; 127 when there is none.
void rssiRead(int8_t rssi);
// The progress picture (U3/G12): true when it replaces everything else this frame.
bool picture(uint32_t nowMs, ledfx::Rgb out[ledfx::NUM_LEDS]);
// GAP event hooks (Bluetooth task), used by trial builds (G21): the link is encrypted; its parameters are known.
void linkSecure(const uint8_t bda[6]);
void linkParameters(const uint8_t bda[6], int status, uint16_t interval, uint16_t latency, uint16_t timeout);
// GAP event hook: advertising start completed (G8 local readiness).
void advertisingStarted(bool success, uint32_t nowMs);
// Called every loop(): marks the image valid or rolls it back (G7/G8).
void healthLoop(uint32_t nowMs);
// For the debug line: "ota:<state> img:<0 valid|1 pending|2 other>"
uint8_t otaState();
uint8_t imageState();

}  // namespace otasvc
