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
#include <math.h>
#include <atomic>
#include <Adafruit_NeoPixel.h>
#include <Preferences.h>
#include "BluetoothA2DPSink.h"
#include "led_fx.h"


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
const uint32_t VOL_REPEAT_DELAY_MS = 600;  // hold volume: first repeat after...
const uint32_t VOL_REPEAT_MS       = 250;  // ...then repeat this often
const uint32_t LED_HOLD_MS         = 800;  // hold Fwd/Rwd this long to change mode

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
BluetoothA2DPSink a2dp_sink;

enum ButtonId { BTN_PLAY, BTN_RWD, BTN_FWD, BTN_VDN, BTN_VUP, BTN_MUTE, BTN_COUNT };

struct TouchButton {
	const char *name;
	uint8_t pin;
	bool repeats;           // auto-repeat while held
	bool pressed;           // debounced state
	bool touching;          // raw state from the last scan
	uint16_t raw;           // last touchRead() value
	uint32_t changedAt;     // when `touching` last flipped
	uint32_t nextRepeatAt;
	uint32_t pressedAt;     // when `pressed` went true, for the hold test
	bool holdDone;          // this hold already changed the mode
};

#define TOUCH_BUTTON(name, pin, repeats) { name, pin, repeats, false, false, 0, 0, 0, 0, false }
TouchButton buttons[BTN_COUNT] = {
	TOUCH_BUTTON("Play", PLAYPIN, false),
	TOUCH_BUTTON("Rwd",  RWDPIN,  false),
	TOUCH_BUTTON("Fwd",  FWDPIN,  false),
	TOUCH_BUTTON("VDn",  VDNPIN,  true),
	TOUCH_BUTTON("VUp",  VUPPIN,  true),
	TOUCH_BUTTON("Mute", MUTEPIN, false),
};

bool muted = false;
int volumeBeforeMute = VOL_MAX / 2;

// Written by the Bluetooth task, read by loop()
portMUX_TYPE audioPeakMux = portMUX_INITIALIZER_UNLOCKED;
uint16_t audioPeak = 0;      // guarded by audioPeakMux
uint16_t audioBassPeak = 0;  // guarded by audioPeakMux, low-passed peak
std::atomic<int> avrcPlayStatus(-1);  // esp_avrc_playback_stat_t, -1 = phone hasn't said
// Until the phone or a pad sets a volume, the library reports 0 but plays at
// full volume (its volume control is off), so track whether a volume is set.
std::atomic<bool> volumeSet(false);

ledfx::Renderer renderer(esp_random());
Preferences prefs;  // remembers the LED mode across reboots

// The mode is kept across reboots
void saveMode() {
	prefs.putUChar("mode", (uint8_t)renderer.mode());
}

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

	portENTER_CRITICAL(&audioPeakMux);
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
	}
}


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

void onButtonPress(ButtonId id, uint32_t now) {
	switch (id) {
		case BTN_VDN:
			changeVolume(-VOL_STEP);
			renderer.notify(ledfx::EVENT_VOLUME, now);
			return;
		case BTN_VUP:
			changeVolume(VOL_STEP);
			renderer.notify(ledfx::EVENT_VOLUME, now);
			return;
		case BTN_MUTE:
			toggleMute();
			renderer.notify(ledfx::EVENT_MUTE, now);
			return;
		default: break;
	}

	// Transport controls go to the phone over AVRCP
	if (!a2dp_sink.is_connected()) return;
	if (id == BTN_PLAY) {
		if (isPlaying()) a2dp_sink.pause();
		else a2dp_sink.play();
	}
}

// Fwd/Rwd skip on release, so a hold can change the mode instead
void onButtonRelease(ButtonId id) {
	if (!a2dp_sink.is_connected()) return;
	switch (id) {
		case BTN_RWD: a2dp_sink.previous(); break;
		case BTN_FWD: a2dp_sink.next();     break;
		default: break;
	}
}

// Holding Fwd/Rwd changes the LED mode once per hold
void onButtonHold(ButtonId id, uint32_t now) {
	if (id == BTN_FWD) renderer.nextMode(now);
	else if (id == BTN_RWD) renderer.prevMode(now);
	else return;
	saveMode();
}

void scanTouchButtons(uint32_t now) {
	for (int id = 0; id < BTN_COUNT; id++) {
		TouchButton &b = buttons[id];
		b.raw = touchRead(b.pin);

		uint16_t limit = b.pressed ? TOUCH_THRESHOLD + TOUCH_HYSTERESIS : TOUCH_THRESHOLD;
		bool touching = b.raw < limit;
		if (touching != b.touching) {
			b.touching = touching;
			b.changedAt = now;
		}

		if (b.touching != b.pressed && now - b.changedAt >= TOUCH_DEBOUNCE_MS) {
			b.pressed = b.touching;
			if (b.pressed) {
				b.nextRepeatAt = now + VOL_REPEAT_DELAY_MS;
				b.pressedAt = now;
				b.holdDone = false;
				onButtonPress((ButtonId)id, now);
			} else {
				// A hold already acted on the press, so its release does nothing
				if (!b.holdDone) onButtonRelease((ButtonId)id);
			}
		} else if (b.pressed && b.touching && b.repeats && (int32_t)(now - b.nextRepeatAt) >= 0) {
			b.nextRepeatAt = now + VOL_REPEAT_MS;
			onButtonPress((ButtonId)id, now);
		} else if (b.pressed && b.touching && !b.repeats && !b.holdDone &&
				now - b.pressedAt >= LED_HOLD_MS) {
			b.holdDone = true;
			onButtonHold((ButtonId)id, now);
		}
	}
}


// ---------------------------------------------------------------------------
// LEDs
// ---------------------------------------------------------------------------

// is there a way to alter the LED bars behavior based on the volume - challenge anyone?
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

	ledfx::Rgb frame[ledfx::NUM_LEDS];
	renderer.render(in, frame);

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
	static uint32_t lastPrint = 0;
	if (now - lastPrint < DEBUG_INTERVAL_MS) return;
	lastPrint = now;

	esp_power_level_t txMin = ESP_PWR_LVL_N12, txMax = ESP_PWR_LVL_N12;
	bool txKnown = esp_bredr_tx_power_get(&txMin, &txMax) == ESP_OK;

	Serial.printf("BT:%s audioState:%d playStatus:%d vol:%d%s tx:%d-%d%s | ",
		a2dp_sink.is_connected() ? "connected" : "waiting",
		(int)a2dp_sink.get_audio_state(), avrcPlayStatus.load(),
		currentVolume(), muted ? " (muted)" : (volumeSet ? "" : " (unset)"),
		(int)txMin, (int)txMax, txKnown ? "" : "?");
	for (int id = 0; id < BTN_COUNT; id++) {
		Serial.printf("%s:%u%s ", buttons[id].name, buttons[id].raw,
			buttons[id].pressed ? "*" : "");
	}
	Serial.printf("| led:%d\n", (int)renderer.mode());
#endif
}


// ---------------------------------------------------------------------------
// Setup and main loop
// ---------------------------------------------------------------------------

void setup() {
	Serial.begin(921600);
	randomSeed(esp_random());

	pixels.begin();
	pixels.clear();
	pixels.show();

	// Restore the LED mode the badge was left in
	prefs.begin("ledfx", false);
	renderer.setMode(prefs.getUChar("mode", (uint8_t)ledfx::MODE_GRADIENT));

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
	a2dp_sink.set_on_volumechange(remoteVolumeChanged);
	a2dp_sink.start(BT_DEVICE_NAME);
}

void loop() {
	static uint32_t lastTouchScan = 0;
	static uint32_t lastLedFrame = 0;
	uint32_t now = millis();

	if (now - lastTouchScan >= TOUCH_SCAN_MS) {
		lastTouchScan = now;
		scanTouchButtons(now);
	}

	if (now - lastLedFrame >= LED_FRAME_MS) {
		lastLedFrame = now;
		updateLeds(now);
	}

	cassetteSAOPlay(now);
	debug(now);

	delay(1);  // yield to the Bluetooth and audio tasks
}
