/*
@slash128
@compunetbiz
DEF CON 32

Fony Bitman - ESP32 Bluetooth (A2DP) speaker badge with touch controls,
a 16 pixel NeoPixel VU meter and a Cassette SAO.

Tested toolchain: esp32 by Espressif 2.0.12, Adafruit NeoPixel 1.12.0,
ESP32-A2DP 1.7.x (see Software/Notes.txt and Docs/programming.md).
*/

#include <esp_bt.h>
#include <esp_system.h>
#include <esp_gap_ble_api.h>
#include <math.h>
#include <string.h>
#include <atomic>
#include <Adafruit_NeoPixel.h>
#include <Preferences.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLE2902.h>
#include <BLESecurity.h>
#include "BluetoothA2DPSink.h"
#include "led_fx.h"
#include "audio_bands.h"
#include "badge_settings.h"
#include "badge_pads.h"
#include "ota_service.h"
#include "player_service.h"
#include "pair_service.h"
#include "fw_version.h"
#include "esp_gap_ble_api.h"


// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------

#define BT_DEVICE_NAME "FONY BITMAN"

// Print status and raw touch readings to the serial monitor (921600 baud).
// Set to 0 to silence it.
#define DEBUG_SERIAL 1
const uint32_t DEBUG_INTERVAL_MS = 500;

// I2S to the MAX98357 amplifier
#define I2S_BCK_PIN  27
#define I2S_WS_PIN   26
#define I2S_DOUT_PIN 25
// Note: GPIO34 is tied to GPIO25 (I2S data) on the PCB. Older firmware sampled
// it with the ADC to fake a VU meter; the level now comes straight from the
// decoded audio, so GPIO34 is unused.

// NeoPixel meter (two 8 pixel sticks wired in parallel, so 8 logical pixels)
#define LEDPIN    16
#define NUMPIXELS 8

// Capacitive touch pads (ESP32 touch channels T0, T8, T3, T5, T4, T6)
#define PLAYPIN 4
#define RWDPIN  33
#define FWDPIN  15
#define VDNPIN  12
#define VUPPIN  13
#define MUTEPIN 14

// touchRead() drops when a pad is touched. A pad counts as pressed below
// TOUCH_THRESHOLD and as released again above TOUCH_THRESHOLD + TOUCH_HYSTERESIS.
// Use the debug output to tune these for your badge.
const uint16_t TOUCH_THRESHOLD     = 20;
const uint16_t TOUCH_HYSTERESIS    = 3;
const uint32_t TOUCH_SCAN_MS       = 10;   // how often the pads are read
const uint32_t TOUCH_DEBOUNCE_MS   = 30;   // state must hold this long to count
// Repeat and hold times, and what each pad does: badge_pads.h
const uint32_t STATUS_REFRESH_MS   = 200;  // STATUS and PADS refresh period
const uint32_t SETTINGS_SAVE_MS    = 2000; // save settings this long after the last change
const uint8_t FORGET_BOOTS          = 3;     // starts that may finish an interrupted "forget all phones"
const uint32_t LINK_ENCRYPT_MS     = 30000; // a link must be encrypted this long after connecting

// A2DP volume is 0..127 (AVRCP absolute volume)
const int VOL_MAX  = 127;
const int VOL_STEP = 10;

// Classic Bluetooth (BR/EDR) TX power range. The A2DP link is Classic BT, so
// this, not the BLE advertising power, is what affects range.
const esp_power_level_t BT_TX_POWER_MIN = ESP_PWR_LVL_N0;  //  0 dBm
const esp_power_level_t BT_TX_POWER_MAX = ESP_PWR_LVL_P9;  // +9 dBm

// LED renderer
const uint32_t LED_FRAME_MS = 20;  // 50 fps

// Cassette SAO: three LEDs, lit one at a time to look like turning reels
#define CASSPIN_A 21
#define CASSPIN_B 22
#define CASSPIN_C 23
const uint32_t CASSETTE_PLAY_MS   = 150;
const uint32_t CASSETTE_REWIND_MS = 75;


// ---------------------------------------------------------------------------
// Globals
// ---------------------------------------------------------------------------

Adafruit_NeoPixel pixels(NUMPIXELS, LEDPIN, NEO_GRB + NEO_KHZ800);

// The library's own reconnect stays off (SPEC-PAIR F7, K26); reconnectLoop() does it.
class BadgeSink : public BluetoothA2DPSink {
public:
	// From loop(): one line per play, pause, next or previous, with the phone's answer (SPEC-PLAYER NA20)
	void logKeys(uint32_t now, bool flush = false) {
		portENTER_CRITICAL(&keyMux);
		const player::KeyTrace done = keyTrace;
		const bool print = done.active() && (flush || done.finished(now));
		if (print) keyTrace.clear();
		portEXIT_CRITICAL(&keyMux);
		if (!print) return;
		char line[player::KEY_LINE_MAX];
		done.line(line);
		Serial.println(line);
	}

protected:
	// As in the library (label 0, 100 ms between press and release), but it keeps what came of it
	void execute_avrc_command(int key) override {
		logKeys(millis(), true);  // the one before, answered or not
		portENTER_CRITICAL(&keyMux);
		keyTrace.begin(key, is_avrc_connected(), phoneFeatures);
		portEXIT_CRITICAL(&keyMux);
		if (sendKey(key, false)) {
			delay(100);
			sendKey(key, true);
		}
		portENTER_CRITICAL(&keyMux);
		keyTrace.end();
		portEXIT_CRITICAL(&keyMux);
	}

	// Library task: only notes what the phone said; loop() prints it
	void av_hdl_avrc_evt(uint16_t event, void *param) override {
		const esp_avrc_ct_cb_param_t *rc = (const esp_avrc_ct_cb_param_t *)param;
		if (event == ESP_AVRC_CT_PASSTHROUGH_RSP_EVT) {
			const uint32_t now = millis();
			portENTER_CRITICAL(&keyMux);
			keyTrace.answer(rc->psth_rsp.key_code, rc->psth_rsp.key_state == ESP_AVRC_PT_CMD_STATE_RELEASED,
				rc->psth_rsp.rsp_code, now);
			portEXIT_CRITICAL(&keyMux);
		} else if (event == ESP_AVRC_CT_REMOTE_FEATURES_EVT) {
			phoneFeatures = rc->rmt_feats.feat_mask;
		} else if (event == ESP_AVRC_CT_CONNECTION_STATE_EVT && !rc->conn_stat.connected) {
			phoneFeatures = 0;
		}
		BluetoothA2DPSink::av_hdl_avrc_evt(event, param);
	}

	// The stack turns down a call that comes too late, because another phone has just connected, by reporting
	// "disconnected" for the phone it did not call. The library would end the live audio for it (SPEC-PAIR K31).
	void handle_connection_state(uint16_t event, void *param) override {
		const esp_a2d_cb_param_t *a2d = (const esp_a2d_cb_param_t *)param;
		if (a2d->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED && is_connected() &&
				memcmp(a2d->conn_stat.remote_bda, connectedPhone, ESP_BD_ADDR_LEN) != 0) {
			pairsvc::callCameTooLate();
			return;
		}
		if (a2d->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
			memcpy(connectedPhone, a2d->conn_stat.remote_bda, ESP_BD_ADDR_LEN);
		}
		BluetoothA2DPSink::handle_connection_state(event, param);
	}

	// The library opens Classic again whenever audio ends, also in the middle of a pairing or a forget (SPEC-PAIR K5, K6)
	void set_scan_mode_connectable(bool connectable) override {
		BluetoothA2DPSink::set_scan_mode_connectable(connectable && !pairsvc::classicClosed());
		// Closed by another task just now: its request may have gone out before this one
		if (connectable && pairsvc::classicClosed()) BluetoothA2DPSink::set_scan_mode_connectable(false);
	}

private:
	bool sendKey(int key, bool release) {
		portENTER_CRITICAL(&keyMux);
		keyTrace.sending(release, millis());
		portEXIT_CRITICAL(&keyMux);
		const esp_err_t err = esp_avrc_ct_send_passthrough_cmd(0, key,
			release ? ESP_AVRC_PT_CMD_STATE_RELEASED : ESP_AVRC_PT_CMD_STATE_PRESSED);
		portENTER_CRITICAL(&keyMux);
		keyTrace.result(release, err);
		portEXIT_CRITICAL(&keyMux);
		return err == ESP_OK;
	}

	portMUX_TYPE keyMux = portMUX_INITIALIZER_UNLOCKED;
	player::KeyTrace keyTrace;
	std::atomic<uint32_t> phoneFeatures{0};

	// Not the library's peer_bd_addr: a pairing request from anybody overwrites that
	esp_bd_addr_t connectedPhone = {};
};
BadgeSink a2dp_sink;

struct TouchButton {
	const char *name;
	uint8_t pin;
	bool pressed;           // debounced state
	bool touching;          // raw state from the last scan
	uint16_t raw;           // last touchRead() value
	uint16_t threshold;     // live from settings.touchThreshold[] (I15)
	uint32_t changedAt;     // when `touching` last flipped
	bool wasDark;           // at the press: the lights were switched off, asleep, fading or dimmed to off (SPEC-PADS PM9)
	bool wasTimed;          // at the press: a sleep timer was active (PM10)
};

#define TOUCH_BUTTON(name, pin) { name, pin, false, false, 0, 0, 0, false, false }
// In pad order (pads::Pad)
TouchButton buttons[pads::COUNT] = {
	TOUCH_BUTTON("Play", PLAYPIN),
	TOUCH_BUTTON("Rwd",  RWDPIN),
	TOUCH_BUTTON("Fwd",  FWDPIN),
	TOUCH_BUTTON("VDn",  VDNPIN),
	TOUCH_BUTTON("VUp",  VUPPIN),
	TOUCH_BUTTON("Mute", MUTEPIN),
};
pads::Dispatcher padDispatcher;   // turns presses into actions, with settings.padMap
pads::ForgetHold forgetHold;      // Rwd and Mute held together (SPEC-PADS PF)
static_assert(pads::FORGET_HOLD_MS == ledfx::FORGET_HOLD_MS, "the bar must run out when the hold is over");
pads::ForgetWatch forgetWatch;    // what the lights tell about the forget it starts or finds running
bool lightsSwitchedOff = false;   // by the "lights off or on" action; not saved (PM9)
uint8_t padChanges = 0;           // settings changed with a pad since the start (PS5)
uint8_t padChangesShown = 0;      // those the readable SETTINGS value already holds; this is what the app is told (PMA1)

bool muted = false;
int volumeBeforeMute = VOL_MAX / 2;

// Written by the Bluetooth task, read by loop()
portMUX_TYPE audioPeakMux = portMUX_INITIALIZER_UNLOCKED;
uint16_t audioPeak = 0;      // guarded by audioPeakMux
uint16_t audioBassPeak = 0;  // guarded by audioPeakMux, low-passed peak
uint32_t audioCbMaxUs = 0;     // guarded by audioPeakMux, callback cost since the last debug line (Y17)
uint32_t audioCbSumUs = 0;     // guarded by audioPeakMux
uint32_t audioCbMaxBytes = 0;  // guarded by audioPeakMux
uint32_t audioCbCount = 0;     // guarded by audioPeakMux
std::atomic<bool> bandsWanted(false);  // written by loop(): a band mode is showing music (I20)
// Goes up whenever the audio before and after must not mix: analysis switched on (loop()), or the stream or
// connection changed state (Bluetooth callbacks). The analyser then starts afresh (Y11).
std::atomic<uint32_t> bandsGeneration(0);
bands::BlockQueue bandQueue;   // audio from the Bluetooth task to loop(), without a lock (Y14)

// The band analysis. Only loop() touches these.
bands::Analyzer bandAnalyzer;
uint8_t bandLevels[bands::NUM_BANDS] = {};  // levels not shown yet (SPEC F8)
bool bandsFresh = false;
uint32_t bandsTag = 0;                      // the bandsGeneration they belong to
uint32_t bandsMaxUs = 0, bandsSumUs = 0, bandsBlocks = 0;  // cost since the last debug line (Y17)
int bandsMostWaiting = 0;
std::atomic<int> avrcPlayStatus(-1);  // esp_avrc_playback_stat_t, -1 = phone hasn't said
// Until the phone or a pad sets a volume, the library reports 0 but plays at
// full volume (its volume control is off), so track whether a volume is set.
std::atomic<bool> volumeSet(false);

ledfx::Renderer renderer(esp_random());
Preferences prefs;  // remembers the settings across reboots

// Live settings and the pairing window (P4, I11, I13)
badge::Settings settings;
badge::PairingGate pairingGate;
// Only loop() writes this; the Bluetooth task only reads it (I14)
std::atomic<bool> pairingOpen(false);

// A link that is not encrypted after LINK_ENCRYPT_MS is dropped (I12).
// Only loop() touches this table.
const int MAX_BLE_LINKS = 4;
struct BleLink {
	bool used;
	uint16_t connId;
	esp_bd_addr_t addr;
	uint32_t connectedAt;
	bool encrypted;
};
BleLink bleLinks[MAX_BLE_LINKS] = {};

// Everything the BLE callbacks hand to loop() (I14)
portMUX_TYPE bleMux = portMUX_INITIALIZER_UNLOCKED;
bool bleConnectPending = false;       // guarded by bleMux
uint16_t bleConnectConnId = 0;        // guarded by bleMux
esp_bd_addr_t bleConnectAddr = {};    // guarded by bleMux
bool bleDisconnectPending = false;    // guarded by bleMux
uint16_t bleDisconnectConnId = 0;     // guarded by bleMux
bool bleAuthPending = false;          // guarded by bleMux
bool bleAuthSuccess = false;          // guarded by bleMux
esp_bd_addr_t bleAuthAddr = {};       // guarded by bleMux
bool bleSettingsPending = false;      // guarded by bleMux
uint8_t bleSettingsBuf[badge::SETTINGS_LEN] = {};  // guarded by bleMux
size_t bleSettingsLen = 0;            // 16 (v1), 20 (v2), 36 (v3) or 48 (v4) bytes; guarded by bleMux
bool bleSettingsTouched = false;      // a write replaced the readable value (SPEC-V3 VA1); guarded by bleMux

// BLE GATT objects, created once in startBle()
BLEServer *bleServer = nullptr;
BLECharacteristic *bleStatusChar = nullptr;
BLECharacteristic *bleSettingsChar = nullptr;
BLECharacteristic *blePadsChar = nullptr;
BLECharacteristic *bleCommandChar = nullptr;
BLE2902 *blePadsDesc = nullptr;  // PADS CCCD, needs encrypted write (I11)

// Settings persistence (I16)
bool settingsDirty = false;
uint32_t settingsChangedAt = 0;

// Last frame pushed to the sticks, so show() is skipped when nothing changed
uint32_t shownFrame[NUMPIXELS] = {0};

const uint8_t cassettePins[] = { CASSPIN_C, CASSPIN_B, CASSPIN_A };
uint8_t cassetteIndex = 2;  // first step lights CASSPIN_C


// ---------------------------------------------------------------------------
// Bluetooth callbacks (run in the Bluetooth task: keep them short)
// ---------------------------------------------------------------------------

// Receives the decoded 16 bit stereo PCM after volume is applied, so the meter
// follows the volume and shows nothing when muted.
void audioLevelReader(const uint8_t *data, uint32_t len) {
	// Low-pass filter state, kept across calls to give a cheap bass band
	static float lp = 0.0f;
	const uint32_t startedAt = micros();

	const int16_t *samples = (const int16_t *)data;
	uint32_t count = len / sizeof(int16_t);
	int32_t peak = 0;
	int32_t bassPeak = 0;

	// Stereo frames: L and R alternate, mono is their average
	for (uint32_t i = 0; i + 1 < count; i += 2) {
		float mono = (samples[i] + samples[i + 1]) * 0.5f;
		lp += (mono - lp) / 32.0f;
		int32_t bass = (int32_t)fabsf(lp);

		int32_t l = samples[i], r = samples[i + 1];
		if (l < 0) l = -l;
		if (r < 0) r = -r;
		if (l > peak) peak = l;
		if (r > peak) peak = r;
		if (bass > bassPeak) bassPeak = bass;
	}
	if (peak > 32767) peak = 32767;
	if (bassPeak > 32767) bassPeak = 32767;

	// For the spectrum, only while a mode shows it (I20). loop() does the analysis: this task must stay short (Y14).
	if (bandsWanted) {
		const uint32_t generation = bandsGeneration;  // read after bandsWanted: loop() raises it first
		bandQueue.push(samples, count / 2, generation, a2dp_sink.sample_rate());
	}
	const uint32_t tookUs = micros() - startedAt;

	portENTER_CRITICAL(&audioPeakMux);
	if (tookUs > audioCbMaxUs) audioCbMaxUs = tookUs;
	audioCbSumUs += tookUs;
	if (len > audioCbMaxBytes) audioCbMaxBytes = len;
	audioCbCount++;
	if (peak > audioPeak) audioPeak = peak;
	if (bassPeak > audioBassPeak) audioBassPeak = bassPeak;
	portEXIT_CRITICAL(&audioPeakMux);
}

void playStatusChanged(esp_avrc_playback_stat_t status) {
	avrcPlayStatus = status;
}

void remoteVolumeChanged(int) {
	volumeSet = true;
}

void connectionStateChanged(esp_a2d_connection_state_t state, void *) {
	// Forget the last phone's play status; the next one may never report it
	if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
		avrcPlayStatus = -1;
		playersvc::sourceDisconnected();  // SPEC-PLAYER N12
	} else if (state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
		playersvc::sourceConnected();
	}
	bandsGeneration++;
	pairsvc::audioState(state, *a2dp_sink.get_current_peer_address());
}

// The stream started, stopped or was suspended. The phone may keep reporting "playing" throughout, and it can all
// happen between two LED frames, so loop() cannot be the one to notice (Y11).
void audioStateChanged(esp_a2d_audio_state_t, void *) {
	bandsGeneration++;
}


// ---------------------------------------------------------------------------
// BLE callbacks (I14: they only hand values to loop() through bleMux)
// ---------------------------------------------------------------------------

class BadgeServerCallbacks : public BLEServerCallbacks {
	void onConnect(BLEServer *, esp_ble_gatts_cb_param_t *param) {
		otasvc::linkUp(param->connect.conn_id, param->connect.remote_bda);
		portENTER_CRITICAL(&bleMux);
		bleConnectPending = true;
		bleConnectConnId = param->connect.conn_id;
		memcpy(bleConnectAddr, param->connect.remote_bda, ESP_BD_ADDR_LEN);
		portEXIT_CRITICAL(&bleMux);
	}

	void onDisconnect(BLEServer *, esp_ble_gatts_cb_param_t *param) {
		portENTER_CRITICAL(&bleMux);
		bleDisconnectPending = true;
		bleDisconnectConnId = param->disconnect.conn_id;
		portEXIT_CRITICAL(&bleMux);
		// Never inside the lock: both can wait for another task, and that crashed the badge (SPEC-PAIR K23)
		otasvc::linkDown(param->disconnect.conn_id);
		Serial.printf("[ble] link %u down, reason 0x%02x\n", param->disconnect.conn_id, (unsigned)param->disconnect.reason);
	}
};

class BadgeSettingsCallbacks : public BLECharacteristicCallbacks {
	void onWrite(BLECharacteristic *chr) {
		std::string value = chr->getValue();
		// Only v1..v4 lengths are queued; the real length goes to the decoder (SPEC-V3 B31)
		size_t n = value.size();
		portENTER_CRITICAL(&bleMux);
		bleSettingsTouched = true;
		if (badge::settingsLength(n)) {
			memcpy(bleSettingsBuf, value.data(), n);
			bleSettingsLen = n;
			bleSettingsPending = true;
		}
		portEXIT_CRITICAL(&bleMux);
	}
};

class BadgeCommandCallbacks : public BLECharacteristicCallbacks {
	void onWrite(BLECharacteristic *chr, esp_ble_gatts_cb_param_t *param) {
		std::string value = chr->getValue();
		playersvc::queueCommand(param->write.conn_id, (const uint8_t *)value.data(), value.size());  // SPEC-PLAYER N4, N8
	}
};

class BadgeSecurityCallbacks : public BLESecurityCallbacks {
	uint32_t onPassKeyRequest() {
		return 0;  // Just Works, no pass key is shown
	}

	void onPassKeyNotify(uint32_t) {}

	// Pairing requests are answered only while the gate is open (I11).
	// pairingOpen is written by loop() only (I14). The answer is the gate's;
	// what is offered along with it is SPEC-PAIR K2.
	bool onSecurityRequest() {
		return pairsvc::grantPairing(pairingOpen.load());
	}

	bool onConfirmPIN(uint32_t) {
		return pairingOpen.load();
	}

	void onAuthenticationComplete(esp_ble_auth_cmpl_t info) {
		portENTER_CRITICAL(&bleMux);
		bleAuthPending = true;
		bleAuthSuccess = info.success;
		memcpy(bleAuthAddr, info.bd_addr, ESP_BD_ADDR_LEN);
		portEXIT_CRITICAL(&bleMux);
		pairsvc::pairingEnded(info);
	}
};


// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// Prefer the phone's own play status; fall back to the A2DP stream state for
// phones that don't send AVRCP notifications.
bool isPlaying() {
	int status = avrcPlayStatus;
	if (status >= 0) {
		return status == ESP_AVRC_PLAYBACK_PLAYING;
	}
	return a2dp_sink.get_audio_state() == ESP_A2D_AUDIO_STATE_STARTED;
}

// ---------------------------------------------------------------------------
// Settings (I15, I16)
// ---------------------------------------------------------------------------

// TOUCH_THRESHOLD, TOUCH_HYSTERESIS and VOL_STEP above are the defaults of the
// settings blob (badge::defaults()); the running code uses these live values.
uint16_t touchHysteresis = TOUCH_HYSTERESIS;
int volStep = VOL_STEP;

// Pushes the current settings into the renderer, the pads and the volume step
void applySettings() {
	if (renderer.mode() != (ledfx::Mode)settings.mode) renderer.setMode(settings.mode);
	renderer.setConfig(badge::toRendererConfig(settings));
	for (int i = 0; i < pads::COUNT; i++) {
		buttons[i].threshold = settings.touchThreshold[i];
	}
	touchHysteresis = settings.touchHysteresis;
	volStep = settings.volStep;
}

// A stored settings value, 0 bytes when there is none of a known length
size_t loadBlob(const char *key, uint8_t out[badge::SETTINGS_LEN]) {
	if (!prefs.isKey(key)) return 0;
	size_t n = prefs.getBytesLength(key);
	return badge::settingsLength(n) && prefs.getBytes(key, out, n) == n ? n : 0;
}

// Boot: load the blob, or start from defaults (with the old "mode" key as the
// migration fallback for badges that never saw a settings write)
void loadSettings() {
	// "settings" and "settings3" hold what older firmware knows too, "settings4" everything (SPEC-V3 B32, SPEC-PADS PS3)
	uint8_t common[badge::SETTINGS_LEN];
	uint8_t v3[badge::SETTINGS_LEN];
	uint8_t v4[badge::SETTINGS_LEN];
	size_t commonLen = loadBlob("settings", common);
	size_t v3Len = loadBlob("settings3", v3);
	size_t v4Len = loadBlob("settings4", v4);
	if (badge::loadStored(common, commonLen, v3, v3Len, v4, v4Len, &settings)) return;
	settings = badge::defaults();
	if (prefs.isKey("mode")) {
		uint8_t oldMode = prefs.getUChar("mode", (uint8_t)ledfx::MODE_GRADIENT);
		settings.mode = oldMode > 3 ? 0 : oldMode;  // those badges had four modes (I23)
	}
}

void saveSettings() {
	// No flash writes of our own while an update owns the flash (SPEC-OTA G6): retry later
	if (otasvc::active()) {
		settingsDirty = true;
		return;
	}
	// The oldest form first: it wins on load, and firmware the badge may roll back to can read it (SPEC-V3 B32, VA8, PS3)
	uint8_t common[badge::SETTINGS_LEN_V2];
	badge::encodeSettingsV2(settings, common);
	prefs.putBytes("settings", common, sizeof(common));
	uint8_t v3[badge::SETTINGS_LEN_V3];
	badge::encodeSettingsV3(settings, v3);
	prefs.putBytes("settings3", v3, sizeof(v3));
	uint8_t buf[badge::SETTINGS_LEN];
	badge::encodeSettings(settings, buf);
	prefs.putBytes("settings4", buf, sizeof(buf));
	settingsDirty = false;
}

// Somebody is here: ends a fading or asleep sleep timer (SPEC-PLAYER N15) and the idle dimming (SPEC-V3 Z5)
void wakeLights() {
	playersvc::sleepTimer().wake();
	renderer.wake();
}

// Saves SETTINGS_SAVE_MS after the last change
void markSettingsChanged(uint32_t now) {
	settingsDirty = true;
	settingsChangedAt = now;
}


// ---------------------------------------------------------------------------
// Touch buttons
// ---------------------------------------------------------------------------

// The volume being played, 0..VOL_MAX
int currentVolume() {
	return volumeSet ? a2dp_sink.get_volume() : VOL_MAX;
}

void setVolume(int volume) {
	a2dp_sink.set_volume(constrain(volume, 0, VOL_MAX));
	volumeSet = true;
}

// If the phone raised the volume while we were muted, we're not muted any more
void syncMuteState() {
	if (muted && currentVolume() != 0) muted = false;
}

void changeVolume(int delta) {
	syncMuteState();
	int volume = currentVolume();
	if (muted) {
		// Changing volume while muted unmutes from the saved level
		muted = false;
		volume = volumeBeforeMute;
	}
	setVolume(volume + delta);
}

void toggleMute() {
	syncMuteState();
	if (muted) {
		setVolume(volumeBeforeMute);
		muted = false;
	} else {
		volumeBeforeMute = currentVolume();
		setVolume(0);
		muted = true;
	}
}

// An absolute volume from the app (SPEC-PLAYER N10)
void setVolumeFromApp(int volume) {
	muted = false;
	setVolume(volume);
}

void keyNotSent(const char *key, const char *why) { Serial.printf("[avrc] %s not sent: %s\n", key, why); }  // NA20

// Play or pause, from a pad or the app
void playPause() {
	if (!a2dp_sink.is_connected()) return keyNotSent("play/pause", "no audio source");
	if (otasvc::active() && !isPlaying()) return keyNotSent("play", "update running");  // SPEC-OTA G6
	if (isPlaying()) a2dp_sink.pause();
	else a2dp_sink.play();
}

void skipTrack(bool forward) {
	if (!a2dp_sink.is_connected()) return keyNotSent(forward ? "next" : "previous", "no audio source");
	if (forward) a2dp_sink.next();
	else a2dp_sink.previous();
}

void muteOnOff(uint32_t now) {
	toggleMute();
	renderer.notify(ledfx::EVENT_MUTE, now);
}

void stepVolume(bool up, uint32_t now) {
	changeVolume(up ? volStep : -volStep);
	renderer.notify(ledfx::EVENT_VOLUME, now);
}

// A setting changed with a pad is saved like any other (I16), and the app is told (SPEC-PADS PS5)
void padChangedSettings(uint32_t now) {
	padChanges++;
	markSettingsChanged(now);
}

void stepMode(bool forward, uint32_t now) {
	if (forward) renderer.nextMode(now);
	else renderer.prevMode(now);
	settings.mode = (uint8_t)renderer.mode();
	padChangedSettings(now);
}

// 0..7 one animation, 8 = cycle all; no EVENT_MODE overlay, the new animation is the feedback
void stepIdle(bool forward, uint32_t now) {
	const int count = ledfx::IDLE_CYCLE + 1;
	settings.idleAnim = (uint8_t)((settings.idleAnim + (forward ? 1 : count - 1)) % count);
	applySettings();
	padChangedSettings(now);
}

// The LED mode while music plays, else the idle animation (SPEC-IDLE J1/E12)
void stepLook(bool forward, uint32_t now) {
	if (a2dp_sink.is_connected() && isPlaying()) stepMode(forward, now);
	else stepIdle(forward, now);
}

void stepBrightness(bool up, uint32_t now) {
	const uint8_t next = pads::stepBrightness(settings.brightness, up);
	if (next == settings.brightness) return;  // at the limit: holding on must not put off the save (SPEC-PADS PMA7)
	settings.brightness = next;
	applySettings();
	padChangedSettings(now);
}

void openPairing(uint32_t now) {
	pairsvc::windowOpened();
	pairingGate.open(now);
	pairingOpen = true;
	renderer.setPairing(true);
	lightsSwitchedOff = false;  // its blue pulse must be seen (SPEC-PADS PM9)
}

// Runs one action of the pad map (SPEC-PADS PM1)
void runPadAction(uint8_t action, const TouchButton &b, uint32_t now) {
	switch (action) {
		case pads::ACT_PLAY_PAUSE:  playPause(); break;
		case pads::ACT_NEXT_TRACK:  skipTrack(true); break;
		case pads::ACT_PREV_TRACK:  skipTrack(false); break;
		case pads::ACT_VOLUME_UP:   stepVolume(true, now); break;
		case pads::ACT_VOLUME_DOWN: stepVolume(false, now); break;
		case pads::ACT_MUTE:        muteOnOff(now); break;
		case pads::ACT_NEXT_MODE:   stepMode(true, now); break;
		case pads::ACT_PREV_MODE:   stepMode(false, now); break;
		case pads::ACT_NEXT_IDLE:   stepIdle(true, now); break;
		case pads::ACT_PREV_IDLE:   stepIdle(false, now); break;
		case pads::ACT_NEXT_LOOK:   stepLook(true, now); break;
		case pads::ACT_PREV_LOOK:   stepLook(false, now); break;
		case pads::ACT_BRIGHTER:    stepBrightness(true, now); break;
		case pads::ACT_DARKER:      stepBrightness(false, now); break;
		case pads::ACT_LIGHTS:      lightsSwitchedOff = !b.wasDark; break;
		case pads::ACT_SLEEP:
			if (b.wasTimed) playersvc::sleepTimer().cancel();
			else playersvc::sleepTimer().start(pads::SLEEP_MINUTES, now);
			renderer.notify(b.wasTimed ? ledfx::EVENT_SLEEP_OFF : ledfx::EVENT_SLEEP_ON, now);
			break;
		case pads::ACT_PAIR:        openPairing(now); break;
		default: break;
	}
}

// Remembers what a press found and wakes the lights
void padPressed(TouchButton &b) {
	const player::SleepState sleep = playersvc::sleepTimer().state();
	b.wasTimed = sleep != player::SLEEP_OFF;
	b.wasDark = lightsSwitchedOff || sleep == player::SLEEP_FADING || sleep == player::SLEEP_ASLEEP || renderer.dimmedOff();
	wakeLights();
}

// "Forget all phones", from the app or with two pads (SPEC-PAIR K6, K45). False: refused during an update (G6).
bool forgetPhones(uint32_t now) {
	otasvc::Gate gate;  // no update begins between the look and the start (SPEC-PAIR K32)
	if (gate.updating() || otasvc::restarting()) return false;
	if (pairsvc::forgetting()) return true;
	prefs.putUChar("forget", FORGET_BOOTS);  // first, so that a power cut does not leave a phone behind (K24)
	prefs.remove("lastphone");
	pairsvc::startForget(now);
	return true;
}

void showForgetTell(pads::ForgetTell tell, uint32_t now) {
	switch (tell) {
		case pads::TELL_RUNNING: renderer.showForget(ledfx::FORGET_RUNNING, now); break;
		case pads::TELL_DONE:    renderer.showForget(ledfx::FORGET_DONE, now); break;
		case pads::TELL_FAILED:  renderer.showForget(ledfx::FORGET_REFUSED, now); break;
		default: break;
	}
}

// The 10 s are over: starts a forget, unless command 0x02 did during the hold (SPEC-PADS PF7)
void forgetHoldDone(uint32_t now) {
	const bool bondsLeft = esp_ble_get_bond_device_num() > 0 || esp_bt_gap_get_bond_device_num() > 0;
	const pads::ForgetTell tell = forgetWatch.holdDone(pairsvc::forgetting(), bondsLeft);
	if (tell != pads::TELL_START) {
		Serial.println("[pads] Rwd and Mute held: the app started a forget meanwhile");
		showForgetTell(tell, now);
	} else if (forgetPhones(now)) {
		Serial.println("[pads] Rwd and Mute held: forgetting all phones");
		showForgetTell(pads::TELL_RUNNING, now);
	} else {
		Serial.println("[pads] Rwd and Mute held: refused, an update runs");
		forgetWatch.drop();
		renderer.showForget(ledfx::FORGET_REFUSED, now);
	}
}

// Rwd and Mute held together (SPEC-PADS PF). `isNew`: the pads pressed in this scan, which have run nothing yet
void forgetHoldStep(pads::HoldStep step, const bool isNew[pads::COUNT], uint32_t now) {
	switch (step) {
		case pads::HOLD_STARTED:
			for (int id : { pads::FORGET_PAD_A, pads::FORGET_PAD_B }) {
				if (!isNew[id] && padDispatcher.atPress(id) == pads::ACT_MUTE) muteOnOff(now);  // undone (PF6)
			}
			if (pairsvc::forgetting()) {
				forgetHold.stop();
			} else if (otasvc::active() || otasvc::restarting()) {
				forgetHold.stop();
				renderer.showForget(ledfx::FORGET_REFUSED, now);
				Serial.println("[pads] Rwd and Mute held: refused, an update runs");
			} else {
				forgetWatch.holdBegins();
				renderer.showForget(ledfx::FORGET_HOLDING, now);
			}
			break;
		case pads::HOLD_DONE:
			forgetHoldDone(now);
			break;
		case pads::HOLD_CANCELLED:
			forgetWatch.drop();
			renderer.showForget(ledfx::FORGET_CANCELLED, now);
			Serial.println("[pads] Rwd and Mute: cancelled");
			break;
		default: break;
	}
}

void scanTouchButtons(uint32_t now) {
	bool pressed[pads::COUNT], changed[pads::COUNT], isNew[pads::COUNT];
	for (int id = 0; id < pads::COUNT; id++) {
		TouchButton &b = buttons[id];
		b.raw = touchRead(b.pin);

		uint16_t limit = b.pressed ? b.threshold + touchHysteresis : b.threshold;
		bool touching = b.raw < limit;
		if (touching != b.touching) {
			b.touching = touching;
			b.changedAt = now;
		}
		changed[id] = b.touching != b.pressed && now - b.changedAt >= TOUCH_DEBOUNCE_MS;
		if (changed[id]) b.pressed = b.touching;
		pressed[id] = b.pressed;
		isNew[id] = changed[id] && b.pressed;
	}
	forgetHoldStep(forgetHold.scan(pressed, now), isNew, now);

	for (int id = 0; id < pads::COUNT; id++) {
		TouchButton &b = buttons[id];
		if (isNew[id]) padPressed(b);
		if (forgetHold.takes(id)) continue;  // SPEC-PADS PF6
		uint8_t action = pads::ACT_NONE;
		if (isNew[id]) action = padDispatcher.press(id, settings.padMap, now);
		else if (changed[id]) action = padDispatcher.release(id);
		else if (b.pressed && b.touching) action = padDispatcher.held(id, now);
		runPadAction(action, b, now);
	}
}


// ---------------------------------------------------------------------------
// BLE server (P1-P6, I10, I11)
// ---------------------------------------------------------------------------

const char *BLE_SERVICE_UUID  = "3be38360-8c57-4f88-8836-1d8f82cade6e";
const char *BLE_STATUS_UUID   = "3be38361-8c57-4f88-8836-1d8f82cade6e";
const char *BLE_SETTINGS_UUID = "3be38362-8c57-4f88-8836-1d8f82cade6e";
const char *BLE_PADS_UUID     = "3be38363-8c57-4f88-8836-1d8f82cade6e";
const char *BLE_COMMAND_UUID  = "3be38364-8c57-4f88-8836-1d8f82cade6e";
const uint32_t BLE_ADV_INTERVAL = 800;  // 0.625 ms units, 500 ms

// GATT server events (Bluetooth task), after the BLE library has handled them
void bleGattsEvent(esp_gatts_cb_event_t event, esp_gatt_if_t gattsIf, esp_ble_gatts_cb_param_t *param) {
	playersvc::gattsEvent(event, gattsIf, param);
	pairsvc::gattsEvent(event, gattsIf, param);
}

// GAP events (Bluetooth task)
void bleGapEvent(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
	pairsvc::gapEvent(event, param);
	if (event == ESP_GAP_BLE_ADV_START_COMPLETE_EVT) {
		otasvc::advertisingStarted(param->adv_start_cmpl.status == ESP_BT_STATUS_SUCCESS, millis());
		Serial.printf("[ble] advertising start: status %d\n", (int)param->adv_start_cmpl.status);
	} else if (event == ESP_GAP_BLE_UPDATE_CONN_PARAMS_EVT) {
		Serial.printf("[ble] conn params: status %d interval %u latency %u timeout %u\n",
			(int)param->update_conn_params.status, param->update_conn_params.conn_int,
			param->update_conn_params.latency, param->update_conn_params.timeout);
	} else if (event == ESP_GAP_BLE_READ_RSSI_COMPLETE_EVT) {
		otasvc::rssiRead(param->read_rssi_cmpl.status == ESP_BT_STATUS_SUCCESS ? param->read_rssi_cmpl.rssi : 127);
	} else if (event == ESP_GAP_BLE_ADV_STOP_COMPLETE_EVT) {
		Serial.printf("[ble] advertising stop: status %d\n", (int)param->adv_stop_cmpl.status);
	} else if (event == ESP_GAP_BLE_ADV_DATA_SET_COMPLETE_EVT) {
		Serial.printf("[ble] adv data set: status %d\n", (int)param->adv_data_cmpl.status);
	} else if (event == ESP_GAP_BLE_SCAN_RSP_DATA_SET_COMPLETE_EVT) {
		Serial.printf("[ble] scan response set: status %d\n", (int)param->scan_rsp_data_cmpl.status);
	}
}

// Starts advertising, or starts it again (I10). Not with BLEAdvertising::start(): that one always says "BR/EDR not
// supported", and a phone that believes it has no reason to look for the audio side (SPEC-PAIR K13). Everything else is
// what the library sends.
void advertiseBle() {
	if (pairsvc::forgetting()) return;  // forgetLoop() starts it again (SPEC-PAIR K6)
	BLEUUID uuid(BLE_SERVICE_UUID);
	esp_ble_adv_data_t data = {};
	data.include_txpower = false;
	data.min_interval = 0x20;  // the connection interval the badge would like
	data.max_interval = 0x40;
	data.service_uuid_len = ESP_UUID_LEN_128;
	data.p_service_uuid = uuid.getNative()->uuid.uuid128;
	data.flag = ESP_BLE_ADV_FLAG_GEN_DISC;
	esp_err_t err = esp_ble_gap_config_adv_data(&data);

	data.set_scan_rsp = true;
	data.include_name = true;
	data.include_txpower = true;
	data.flag = 0;
	if (err == ESP_OK) err = esp_ble_gap_config_adv_data(&data);

	esp_ble_adv_params_t params = {};
	params.adv_int_min = BLE_ADV_INTERVAL;
	params.adv_int_max = BLE_ADV_INTERVAL;
	params.adv_type = ADV_TYPE_IND;
	params.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
	params.channel_map = ADV_CHNL_ALL;
	params.adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY;
	if (err == ESP_OK) err = esp_ble_gap_start_advertising(&params);
	if (err != ESP_OK) Serial.printf("[ble] advertising not started: %d\n", (int)err);
}

// The 13 PADS bytes for the current touch state (P5)
void buildPads(uint8_t out[badge::PADS_LEN]) {
	uint16_t raw[badge::NUM_PADS];
	uint8_t mask = 0;
	for (int i = 0; i < badge::NUM_PADS; i++) {
		raw[i] = buttons[i].raw;
		if (buttons[i].pressed) mask |= (uint8_t)(1 << i);
	}
	badge::encodePads(raw, mask, out);
}

void startBle() {
	BLEDevice::init(BT_DEVICE_NAME);
	BLEDevice::setMTU(517);                       // bigger OTA chunks when the phone agrees (SPEC-OTA G9)
	BLEDevice::setCustomGapHandler(bleGapEvent);  // advertising-start results for the health check (G8)
	// No setEncryptionLevel(ESP_BLE_SEC_ENCRYPT) here: it makes the badge send a Security Request on every connect, and then Bluedroid raises no ESP_GAP_BLE_SEC_REQ_EVT, so onSecurityRequest() (the pairing gate) is never asked; without it pairing only starts when a phone touches an encrypted characteristic, which raises the event the gate answers.
	BLEDevice::setSecurityCallbacks(new BadgeSecurityCallbacks());

	bleServer = BLEDevice::createServer();
	bleServer->setCallbacks(new BadgeServerCallbacks());

	BLEService *service = bleServer->createService(BLEUUID(BLE_SERVICE_UUID), 40);  // 30 used (SPEC-PLAYER N18, SPEC-PAIR K8)

	// STATUS: plain read and notify (P3)
	bleStatusChar = service->createCharacteristic(BLE_STATUS_UUID,
		BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
	bleStatusChar->setAccessPermissions(ESP_GATT_PERM_READ);
	bleStatusChar->addDescriptor(new BLE2902());

	// SETTINGS: encrypted read and write (P4)
	bleSettingsChar = service->createCharacteristic(BLE_SETTINGS_UUID,
		BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE);
	bleSettingsChar->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED |
		ESP_GATT_PERM_WRITE_ENCRYPTED);
	bleSettingsChar->setCallbacks(new BadgeSettingsCallbacks());

	// PADS: encrypted read and notify (P5)
	blePadsChar = service->createCharacteristic(BLE_PADS_UUID,
		BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
	blePadsChar->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED);
	blePadsDesc = new BLE2902();
	blePadsDesc->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED |
		ESP_GATT_PERM_WRITE_ENCRYPTED);
	blePadsChar->addDescriptor(blePadsDesc);

	// COMMAND: encrypted write (P6)
	bleCommandChar = service->createCharacteristic(BLE_COMMAND_UUID,
		BLECharacteristic::PROPERTY_WRITE);
	bleCommandChar->setAccessPermissions(ESP_GATT_PERM_WRITE_ENCRYPTED);
	bleCommandChar->setCallbacks(new BadgeCommandCallbacks());

	// INFO, OTA_CONTROL and OTA_DATA, and the OTA task (SPEC-OTA T1)
	otasvc::begin(service);

	// PLAYER, NOW_PLAYING and LED_FRAME (SPEC-PLAYER N1)
	playersvc::begin(service, pairsvc::usable() ? player::CAPABILITIES : player::CAPABILITIES & ~player::CAP_PAIRING);

	// AUDIO_LINK (SPEC-PAIR K8)
	const uint8_t keys = pairsvc::begin(service);
	BLEDevice::setCustomGattsHandler(bleGattsEvent);

	service->start();

	// Prime the readable values so the first read is already valid
	uint8_t settingsBuf[badge::SETTINGS_LEN];
	badge::encodeSettings(settings, settingsBuf);
	bleSettingsChar->setValue(settingsBuf, badge::SETTINGS_LEN);

	uint8_t padsBuf[badge::PADS_LEN];
	buildPads(padsBuf);
	blePadsChar->setValue(padsBuf, badge::PADS_LEN);

	// Just Works bonding, keys for both sides (I11). Whether a pairing gets the audio key too is decided for each
	// one (SPEC-PAIR K2, K4).
	BLESecurity *security = new BLESecurity();
	security->setAuthenticationMode(ESP_LE_AUTH_REQ_SC_BOND);
	security->setCapability(ESP_IO_CAP_NONE);
	security->setInitEncryptionKey(keys);
	security->setRespEncryptionKey(keys);

	advertiseBle();
}

// ---------------------------------------------------------------------------
// BLE link table and loop-side handling of the callbacks (I12, I14, I17, I18)
// ---------------------------------------------------------------------------

int findBleLink(uint16_t connId) {
	for (int i = 0; i < MAX_BLE_LINKS; i++) {
		if (bleLinks[i].used && bleLinks[i].connId == connId) return i;
	}
	return -1;
}

int freeBleLink() {
	for (int i = 0; i < MAX_BLE_LINKS; i++) {
		if (!bleLinks[i].used) return i;
	}
	return -1;
}

void dropBleLink(int index) {
	uint16_t connId = bleLinks[index].connId;
	bleLinks[index].used = false;
	if (bleServer != nullptr) bleServer->disconnect(connId);
}

// Runs one COMMAND from the app (P6, I18, SPEC-PLAYER N4)
void runCommand(const player::Command &command, uint32_t now) {
	wakeLights();  // before the command, so it can start a new timer (NA9)
	switch (command.op) {
		case player::OP_RESET_SETTINGS: {
			settings = badge::defaults();
			lightsSwitchedOff = false;  // SPEC-PADS PM9
			applySettings();
			uint8_t out[badge::SETTINGS_LEN];
			badge::encodeSettings(settings, out);
			bleSettingsChar->setValue(out, badge::SETTINGS_LEN);
			markSettingsChanged(now);
			saveSettings();
			break;
		}
		case player::OP_FORGET_BONDS:
			forgetPhones(now);
			break;
		case player::OP_PLAY_PAUSE: playPause(); break;
		case player::OP_NEXT:
		case player::OP_PREVIOUS:
			// a skip can start the music (NA11)
			if (otasvc::active()) keyNotSent(command.op == player::OP_NEXT ? "next" : "previous", "update running");
			else skipTrack(command.op == player::OP_NEXT);
			break;
		case player::OP_MUTE_TOGGLE: muteOnOff(now); break;
		case player::OP_SET_VOLUME:
			setVolumeFromApp(command.arg);
			renderer.notify(ledfx::EVENT_VOLUME, now);
			break;
		case player::OP_SLEEP_START: playersvc::sleepTimer().start(command.arg, now); break;
		case player::OP_SLEEP_CANCEL: playersvc::sleepTimer().cancel(); break;
		case player::OP_AUDIO_PAGE: {  // SPEC-PAIR K10
			esp_bd_addr_t phone;
			otasvc::Gate gate;  // no update begins between the look and the call (K32)
			if (pairsvc::pageRequested(now, command.connId, gate.updating() || otasvc::restarting(), phone)) a2dp_sink.connect_to(phone);
			gate.setCalling(pairsvc::calling());
			break;
		}
		default: break;
	}
}

// Commands, the sleep timer and the player characteristics (SPEC-PLAYER)
void playerLoop(uint32_t now) {
	player::Command command;
	if (playersvc::nextCommand(now, &command)) runCommand(command, now);

	if (playersvc::sleepTimer().tick(now, isPlaying()) && a2dp_sink.is_connected()) a2dp_sink.pause();  // N14
	a2dp_sink.logKeys(now);
	const playersvc::Lights lights = { renderer.dimmedOff(), lightsSwitchedOff, padChangesShown };
	playersvc::loop(now, a2dp_sink.is_connected(), lights);
}

// "Forget all phones" (SPEC-PAIR K6): no link, then no bond, and only then may anybody connect again
void forgetLoop(uint32_t now) {
	switch (pairsvc::forgetLoop(now)) {
		case pairing::FORGET_CLOSE:
			esp_ble_gap_stop_advertising();
			a2dp_sink.set_connectable(false);
			a2dp_sink.disconnect();  // the last phone; also ends reconnecting
			if (a2dp_sink.is_connected()) esp_a2d_sink_disconnect(*a2dp_sink.get_current_peer_address());
			a2dp_sink.clean_last_connection();
			for (int i = 0; i < MAX_BLE_LINKS; i++) bleLinks[i].used = false;
			break;
		case pairing::FORGET_DONE:
			prefs.remove("forget");
			showForgetTell(forgetWatch.forgetEnded(true), now);
			a2dp_sink.set_connectable(true);
			advertiseBle();
			break;
		case pairing::FORGET_GAVE_UP:  // the note stays, so the next start tries again
			showForgetTell(forgetWatch.forgetEnded(false), now);
			a2dp_sink.set_connectable(true);
			advertiseBle();
			break;
		default: break;
	}
}

// A forget that a restart cut short goes on, but not for ever (SPEC-PAIR K24)
void resumeForget() {
	const uint8_t left = prefs.isKey("forget") ? prefs.getUChar("forget") : 0;
	if (left == 0) return;
	if (left == 1) prefs.remove("forget");
	else prefs.putUChar("forget", left - 1);
	pairsvc::startForget(millis());
}

// After a start the badge calls the phone that had audio last, as a speaker does (SPEC-PAIR K25)
void startReconnect() {
	esp_bd_addr_t phone;
	const bool known = prefs.isKey("lastphone") && prefs.getBytes("lastphone", phone, sizeof(phone)) == sizeof(phone);
	pairsvc::startReconnect(millis(), known ? phone : nullptr);
}

void reconnectLoop(uint32_t now) {
	esp_bd_addr_t phone;
	otasvc::Gate gate;  // no update begins between the look and the call or the flash write (K32)
	if (pairsvc::reconnectLoop(now, gate.updating(), phone)) a2dp_sink.connect_to(phone);
	gate.setCalling(pairsvc::calling());
	if (!gate.updating() && pairsvc::newAudioPhone(phone)) prefs.putBytes("lastphone", phone, sizeof(phone));  // K26
	pairsvc::bondLoop(now, gate.updating());  // K36, K40
}

void bleLoop(uint32_t now) {
	// A link came in: remember it and restart advertising (I10)
	bool connectPending;
	uint16_t connectId;
	esp_bd_addr_t connectAddr;
	portENTER_CRITICAL(&bleMux);
	connectPending = bleConnectPending;
	bleConnectPending = false;
	connectId = bleConnectConnId;
	memcpy(connectAddr, bleConnectAddr, ESP_BD_ADDR_LEN);
	portEXIT_CRITICAL(&bleMux);

	if (connectPending) {
		int slot = freeBleLink();
		if (slot >= 0) {
			bleLinks[slot].used = true;
			bleLinks[slot].connId = connectId;
			memcpy(bleLinks[slot].addr, connectAddr, ESP_BD_ADDR_LEN);
			bleLinks[slot].connectedAt = now;
			bleLinks[slot].encrypted = false;
		}
		advertiseBle();
	}

	// A link went away: forget it and restart advertising (I10)
	bool disconnectPending;
	uint16_t disconnectId;
	portENTER_CRITICAL(&bleMux);
	disconnectPending = bleDisconnectPending;
	bleDisconnectPending = false;
	disconnectId = bleDisconnectConnId;
	portEXIT_CRITICAL(&bleMux);

	if (disconnectPending) {
		int index = findBleLink(disconnectId);
		if (index >= 0) bleLinks[index].used = false;
		advertiseBle();
	}

	// Authentication result: mark the matching link encrypted (I12)
	bool authPending;
	bool authSuccess;
	esp_bd_addr_t authAddr;
	portENTER_CRITICAL(&bleMux);
	authPending = bleAuthPending;
	bleAuthPending = false;
	authSuccess = bleAuthSuccess;
	memcpy(authAddr, bleAuthAddr, ESP_BD_ADDR_LEN);
	portEXIT_CRITICAL(&bleMux);

	if (authPending) {
		const badge::AuthActions todo = badge::authActions(authSuccess, pairingGate.isOpen(now));
		for (int i = 0; i < MAX_BLE_LINKS; i++) {
			if (bleLinks[i].used &&
					memcmp(bleLinks[i].addr, authAddr, ESP_BD_ADDR_LEN) == 0) {
				bleLinks[i].encrypted = todo.encrypted;
			}
		}
		// Only the dimming: a phone that reconnects by itself does not end the sleep timer (SPEC-V3 VA11)
		if (todo.wakeLights) renderer.wake();
		// A pairing completed while the gate was open: close the gate and
		// show the bonded overlay
		if (todo.bonded) {
			pairingGate.close();
			pairingOpen = false;
			renderer.notify(ledfx::EVENT_BONDED, now);
		}
	}

	// SETTINGS write from the app (P4, I15)
	bool settingsPending;
	uint8_t settingsBuf[badge::SETTINGS_LEN];
	size_t settingsLen;
	portENTER_CRITICAL(&bleMux);
	settingsPending = bleSettingsPending;
	bleSettingsPending = false;
	settingsLen = bleSettingsLen;
	memcpy(settingsBuf, bleSettingsBuf, badge::SETTINGS_LEN);
	portEXIT_CRITICAL(&bleMux);

	if (settingsPending) {
		badge::Settings decoded;
		// Fields an older app does not know keep their values (SPEC-V3 V3)
		if (badge::mergeSettings(settingsBuf, settingsLen, settings, &decoded) == badge::DECODE_OK) {
			settings = decoded;
			wakeLights();
			lightsSwitchedOff = false;  // SPEC-PADS PM9
			applySettings();
			markSettingsChanged(now);
			// Echo the clamped values back so the app sees what was accepted
			uint8_t out[badge::SETTINGS_LEN];
			badge::encodeSettings(settings, out);
			bleSettingsChar->setValue(out, badge::SETTINGS_LEN);
		}
	}

	// Save the settings SETTINGS_SAVE_MS after the last change (I16)
	if (settingsDirty && (uint32_t)(now - settingsChangedAt) >= SETTINGS_SAVE_MS) {
		saveSettings();
	}

	// A link still unencrypted after LINK_ENCRYPT_MS loses its slot (I12)
	for (int i = 0; i < MAX_BLE_LINKS; i++) {
		if (bleLinks[i].used && !bleLinks[i].encrypted &&
				(uint32_t)(now - bleLinks[i].connectedAt) >= LINK_ENCRYPT_MS) {
			dropBleLink(i);
		}
	}

	// The renderer's pairing flag follows the pairing gate (I13)
	bool gateOpen = pairingGate.isOpen(now);
	pairingOpen = gateOpen;
	renderer.setPairing(gateOpen);

	// STATUS and PADS refresh (I17)
	static uint32_t lastRefresh = 0;
	static bool refreshed = false;
	static uint8_t lastStatus[badge::STATUS_LEN] = {};
	if (refreshed && (uint32_t)(now - lastRefresh) < STATUS_REFRESH_MS) return;
	lastRefresh = now;
	refreshed = true;

	badge::Status st;
	st.mode = settings.mode;
	st.connected = a2dp_sink.is_connected();
	st.playing = isPlaying();
	st.muted = muted;
	st.volume = (uint8_t)currentVolume();
	st.pairingSecondsLeft = pairingGate.secondsLeft(now);
	st.idleAnim = (uint8_t)renderer.idleAnim();   // SPEC-IDLE Q2
	uint8_t statusBuf[badge::STATUS_LEN];
	badge::encodeStatus(st, statusBuf);
	// The SETTINGS value can also change from a pad, and any write replaces it. Otherwise it is left alone: setting it
	// between the end of a write and onWrite() would lose that write (SPEC-V3 VA1).
	static uint8_t lastSettings[badge::SETTINGS_LEN] = {};
	uint8_t settingsOut[badge::SETTINGS_LEN];
	badge::encodeSettings(settings, settingsOut);
	portENTER_CRITICAL(&bleMux);
	bool settingsTouched = bleSettingsTouched && !bleSettingsPending;
	if (settingsTouched) bleSettingsTouched = false;
	portEXIT_CRITICAL(&bleMux);
	if (settingsTouched || memcmp(settingsOut, lastSettings, badge::SETTINGS_LEN) != 0) {
		memcpy(lastSettings, settingsOut, badge::SETTINGS_LEN);
		bleSettingsChar->setValue(settingsOut, badge::SETTINGS_LEN);
	}
	padChangesShown = padChanges;

	bool statusChanged = memcmp(statusBuf, lastStatus, badge::STATUS_LEN) != 0;
	memcpy(lastStatus, statusBuf, badge::STATUS_LEN);
	bleStatusChar->setValue(statusBuf, badge::STATUS_LEN);

	bool subscribed = bleServer != nullptr && bleServer->getConnectedCount() > 0;
	if (statusChanged && subscribed) bleStatusChar->notify();

	uint8_t padsBuf[badge::PADS_LEN];
	buildPads(padsBuf);
	blePadsChar->setValue(padsBuf, badge::PADS_LEN);
	if (subscribed) blePadsChar->notify();
}


// ---------------------------------------------------------------------------
// LEDs
// ---------------------------------------------------------------------------

// Analyses at most one block of audio per call, so loop() stays responsive (Y14)
void analyseBands() {
	const int waiting = bandQueue.waiting();
	if (waiting > bandsMostWaiting) bandsMostWaiting = waiting;
	const bands::Block *block;
	while ((block = bandQueue.front()) != nullptr) {
		if (!bandsWanted || block->generation != bandsGeneration) {
			bandQueue.pop();  // audio from before a restart
			continue;
		}
		const uint32_t generation = block->generation;
		uint8_t levels[bands::NUM_BANDS];
		bandAnalyzer.sync(generation, block->rate);
		const uint32_t startedAt = micros();
		const bool tick = bandAnalyzer.analyse(block->mono, levels);
		const uint32_t tookUs = micros() - startedAt;
		bandQueue.pop();
		if (tookUs > bandsMaxUs) bandsMaxUs = tookUs;
		bandsSumUs += tookUs;
		bandsBlocks++;
		if (!tick) return;
		const bool merge = bandsFresh && bandsTag == generation;
		for (int i = 0; i < bands::NUM_BANDS; i++) {
			if (!merge || levels[i] > bandLevels[i]) bandLevels[i] = levels[i];
		}
		bandsFresh = true;
		bandsTag = generation;
		return;
	}
}

void updateLeds(uint32_t now) {
	portENTER_CRITICAL(&audioPeakMux);
	uint16_t peak = audioPeak;
	uint16_t bassPeak = audioBassPeak;
	audioPeak = 0;
	audioBassPeak = 0;
	portEXIT_CRITICAL(&audioPeakMux);

	ledfx::Inputs in;
	in.nowMs = now;
	in.peak = peak;
	in.bassPeak = bassPeak;
	in.connected = a2dp_sink.is_connected();
	in.playing = isPlaying();
	in.muted = muted;
	in.volume = (uint8_t)currentVolume();

	// Switch the band analysis on and off with what is shown (I20, Y11)
	static bands::Hold bandHold;
	const bool wantBands = ledfx::modeUsesBands(renderer.mode()) && in.connected && in.playing && !in.muted;
	if (wantBands != bandsWanted) {
		if (wantBands) bandsGeneration++;  // before bandsWanted, so the callback sees both
		bandsWanted = wantBands;
	}
	bandHold.update(bandsFresh && wantBands, bandsTag, bandsGeneration, bandLevels, now, in.bands);
	bandsFresh = false;

	ledfx::Rgb frame[ledfx::NUM_LEDS];
	renderer.render(in, frame);
	if (renderer.forgetShown()) {
		// Nothing covers or darkens the two-pad hold (SPEC-PADS PF8)
	} else if (otasvc::picture(now, frame)) {
		// An update's progress picture replaces everything else (SPEC-OTA U3); C2 brightness still applies
		for (int i = 0; i < ledfx::NUM_LEDS; i++) {
			frame[i].r = (uint8_t)((uint32_t)frame[i].r * settings.brightness / 255);
			frame[i].g = (uint8_t)((uint32_t)frame[i].g * settings.brightness / 255);
			frame[i].b = (uint8_t)((uint32_t)frame[i].b * settings.brightness / 255);
		}
	} else {
		// The sleep timer's fade (SPEC-PLAYER N16), and lights switched off with a pad (SPEC-PADS PM9)
		uint32_t scale = lightsSwitchedOff ? 0 : playersvc::sleepTimer().scale(now);
		for (int i = 0; scale < 255 && i < ledfx::NUM_LEDS; i++) {
			frame[i].r = (uint8_t)(frame[i].r * scale / 255);
			frame[i].g = (uint8_t)(frame[i].g * scale / 255);
			frame[i].b = (uint8_t)(frame[i].b * scale / 255);
		}
	}
	playersvc::frameShown(now, frame, otasvc::active());  // the app's live meter (SPEC-PLAYER N13)

	// The sticks are wired in parallel, so pixel i goes to the far end first
	bool changed = false;
	for (int i = 0; i < ledfx::NUM_LEDS; i++) {
		uint32_t color = pixels.Color(frame[i].r, frame[i].g, frame[i].b);
		if (color != shownFrame[i]) changed = true;
		shownFrame[i] = color;
		pixels.setPixelColor(NUMPIXELS - 1 - i, color);
	}
	if (!changed) return;
	pixels.show();
}


// ---------------------------------------------------------------------------
// Cassette SAO
// ---------------------------------------------------------------------------

void cassetteStep(bool reverse) {
	digitalWrite(cassettePins[cassetteIndex], LOW);
	cassetteIndex = (cassetteIndex + (reverse ? 2 : 1)) % 3;
	digitalWrite(cassettePins[cassetteIndex], HIGH);
}

void cassetteSAOPlay(uint32_t now) {
	static uint32_t lastStep = 0;
	if (now - lastStep >= CASSETTE_PLAY_MS && isPlaying()) {
		cassetteStep(false);
		lastStep = now;
	}
}

// WIP rewind animation (reels spin backwards, faster). Is there something to
// key on in the a2dp_sink library for rewind state - challenge anyone?
void cassetteSAORewind(uint32_t now) {
	static uint32_t lastStep = 0;
	if (now - lastStep >= CASSETTE_REWIND_MS) {
		cassetteStep(true);
		lastStep = now;
	}
}


// ---------------------------------------------------------------------------
// Debug
// ---------------------------------------------------------------------------

void debug(uint32_t now) {
#if DEBUG_SERIAL
	static uint32_t lastPrint = 0, droppedBefore = 0;
	if (now - lastPrint < DEBUG_INTERVAL_MS) return;
	lastPrint = now;

	// Audio callback and band analysis cost since the last line (Y17)
	portENTER_CRITICAL(&audioPeakMux);
	const uint32_t dropped = bandQueue.dropped();
	uint32_t cbUs = audioCbMaxUs, cbSum = audioCbSumUs, cbBytes = audioCbMaxBytes, cbCount = audioCbCount;
	audioCbMaxUs = audioCbSumUs = audioCbMaxBytes = audioCbCount = 0;
	portEXIT_CRITICAL(&audioPeakMux);

	esp_power_level_t txMin = ESP_PWR_LVL_N12, txMax = ESP_PWR_LVL_N12;
	bool txKnown = esp_bredr_tx_power_get(&txMin, &txMax) == ESP_OK;

	Serial.printf("BT:%s audioState:%d playStatus:%d vol:%d%s tx:%d-%d%s | ",
		a2dp_sink.is_connected() ? "connected" : "waiting",
		(int)a2dp_sink.get_audio_state(), avrcPlayStatus.load(),
		currentVolume(), muted ? " (muted)" : (volumeSet ? "" : " (unset)"),
		(int)txMin, (int)txMax, txKnown ? "" : "?");
	for (int id = 0; id < pads::COUNT; id++) {
		Serial.printf("%s:%u%s ", buttons[id].name, buttons[id].raw,
			buttons[id].pressed ? "*" : "");
	}
	Serial.printf("| led:%d ble:%d pair:%d bonds:%d ota:%d img:%d fw:%s cb:%u/%uus/%uB x%u bands:%d an:%u/%uus x%u q:%d drop:%u\n", (int)renderer.mode(),
		bleServer != nullptr ? bleServer->getConnectedCount() : 0,
		(int)pairingGate.secondsLeft(now),
		(int)esp_ble_get_bond_device_num(), (int)otasvc::otaState(), (int)otasvc::imageState(), FW_VERSION,
		(unsigned)cbUs, (unsigned)(cbCount ? cbSum / cbCount : 0), (unsigned)cbBytes, (unsigned)cbCount,
		bandsWanted.load() ? 1 : 0,
		(unsigned)bandsMaxUs, (unsigned)(bandsBlocks ? bandsSumUs / bandsBlocks : 0), (unsigned)bandsBlocks,
		bandsMostWaiting, (unsigned)(dropped - droppedBefore));
	bandsMaxUs = bandsSumUs = bandsBlocks = 0;
	bandsMostWaiting = 0;
	droppedBefore = dropped;
#endif
}


// ---------------------------------------------------------------------------
// Setup and main loop
// ---------------------------------------------------------------------------

void setup() {
	Serial.begin(921600);
	// 1 power on, 3 restart by the firmware, 4 crash, 5..7 watchdogs, 9 brownout (esp_reset_reason_t)
	Serial.printf("\n[boot] %s, reset reason %d\n", FW_VERSION, (int)esp_reset_reason());
	randomSeed(esp_random());

	pixels.begin();
	pixels.clear();
	pixels.show();

	// Restore the settings the badge was left with (I16)
	prefs.begin("ledfx", false);
	loadSettings();
	applySettings();

	for (uint8_t pin : cassettePins) {
		pinMode(pin, OUTPUT);
		digitalWrite(pin, LOW);
	}

	// Start the controller ourselves so the TX power is set before the
	// Bluetooth profiles come up (a2dp_sink.start() reuses the running controller).
	if (!btStart() || esp_bredr_tx_power_set(BT_TX_POWER_MIN, BT_TX_POWER_MAX) != ESP_OK) {
		Serial.println("Could not set Bluetooth TX power, using the default");
	}

	i2s_pin_config_t pin_config = {
		.mck_io_num = I2S_PIN_NO_CHANGE,  // left at 0 it would put the I2S master clock on GPIO0
		.bck_io_num = I2S_BCK_PIN,
		.ws_io_num = I2S_WS_PIN,
		.data_out_num = I2S_DOUT_PIN,
		.data_in_num = I2S_PIN_NO_CHANGE
	};
	a2dp_sink.set_pin_config(pin_config);
	a2dp_sink.set_stream_reader(audioLevelReader, true);
	a2dp_sink.set_avrc_rn_playstatus_callback(playStatusChanged);
	a2dp_sink.set_on_connection_state_changed(connectionStateChanged);
	a2dp_sink.set_on_audio_state_changed(audioStateChanged);
	a2dp_sink.set_on_volumechange(remoteVolumeChanged);
	a2dp_sink.set_avrc_metadata_attribute_mask(player::ATTR_ALL);  // SPEC-PLAYER N11
	a2dp_sink.set_avrc_metadata_callback(playersvc::metadata);
	a2dp_sink.start(BT_DEVICE_NAME);
	pairsvc::takeOverClassicEvents(ccall_app_gap_callback);

	resumeForget();
	pairsvc::bondLoop(millis(), false);  // SPEC-PAIR K36

	// The BLE control channel comes up after the A2DP sink (I10)
	startBle();
	startReconnect();
}

void loop() {
	static uint32_t lastTouchScan = 0;
	static uint32_t lastLedFrame = 0;
	uint32_t now = millis();

	if (now - lastTouchScan >= TOUCH_SCAN_MS) {
		lastTouchScan = now;
		scanTouchButtons(now);
	}

	analyseBands();
	if (now - lastLedFrame >= LED_FRAME_MS) {
		lastLedFrame = now;
		updateLeds(now);
	}

	bleLoop(now);
	playerLoop(now);
	forgetLoop(now);
	reconnectLoop(now);
	if (otasvc::restarting()) pairsvc::closeForRestart();  // SPEC-PAIR K33
	if (pairsvc::loop(now)) a2dp_sink.set_connectable(true);  // SPEC-PAIR K5, K12
	otasvc::setPlaying(isPlaying() || a2dp_sink.get_audio_state() == ESP_A2D_AUDIO_STATE_STARTED);
	otasvc::healthLoop(now);
	otasvc::watchLoop(millis());  // SPEC-OTA G19

	cassetteSAOPlay(now);
	debug(now);

	delay(1);  // yield to the Bluetooth and audio tasks
}
