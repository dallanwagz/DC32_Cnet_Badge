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
#include "BluetoothA2DPSink.h"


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

// NeoPixel VU meter (two 8 pixel sticks)
#define LEDPIN    16
#define NUMPIXELS 16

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

// A2DP volume is 0..127 (AVRCP absolute volume)
const int VOL_MAX  = 127;
const int VOL_STEP = 10;

// Classic Bluetooth (BR/EDR) TX power range. The A2DP link is Classic BT, so
// this, not the BLE advertising power, is what affects range.
const esp_power_level_t BT_TX_POWER_MIN = ESP_PWR_LVL_N0;  //  0 dBm
const esp_power_level_t BT_TX_POWER_MAX = ESP_PWR_LVL_P9;  // +9 dBm

// VU meter
const uint32_t LED_FRAME_MS    = 20;     // 50 fps
const uint32_t VU_FALL_MS      = 40;     // bar drops one pixel per this many ms
const uint32_t VU_COLOR_MS     = 1500;   // pick a new random color this often
const float    VU_TOP_DB       = -3.0f;  // level (dBFS) that lights every pixel
const float    VU_RANGE_DB     = 36.0f;  // dB between the first and last pixel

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
};

#define TOUCH_BUTTON(name, pin, repeats) { name, pin, repeats, false, false, 0, 0, 0 }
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
uint16_t audioPeak = 0;  // guarded by audioPeakMux
std::atomic<int> avrcPlayStatus(-1);  // esp_avrc_playback_stat_t, -1 = phone hasn't said
// Until the phone or a pad sets a volume, the library reports 0 but plays at
// full volume (its volume control is off), so track whether a volume is set.
std::atomic<bool> volumeSet(false);

uint16_t vuThresholds[NUMPIXELS];  // peak needed to light 1..NUMPIXELS pixels
uint8_t vuLevel = 0;
uint32_t vuColor = 0;

const uint8_t cassettePins[] = { CASSPIN_C, CASSPIN_B, CASSPIN_A };
uint8_t cassetteIndex = 2;  // first step lights CASSPIN_C


// ---------------------------------------------------------------------------
// Bluetooth callbacks (run in the Bluetooth task: keep them short)
// ---------------------------------------------------------------------------

// Receives the decoded 16 bit stereo PCM after volume is applied, so the meter
// follows the volume and shows nothing when muted.
void audioLevelReader(const uint8_t *data, uint32_t len) {
	const int16_t *samples = (const int16_t *)data;
	uint32_t count = len / sizeof(int16_t);
	int32_t peak = 0;
	for (uint32_t i = 0; i < count; i++) {
		int32_t v = samples[i];
		if (v < 0) v = -v;
		if (v > peak) peak = v;
	}
	if (peak > 32767) peak = 32767;

	portENTER_CRITICAL(&audioPeakMux);
	if (peak > audioPeak) audioPeak = peak;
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

uint32_t colorPicker(byte colorPos) {
	colorPos = 255 - colorPos;
	if (colorPos < 85) {
		return pixels.Color(255 - colorPos * 3, 0, colorPos * 3);
	}
	if (colorPos < 170) {
		colorPos -= 85;
		return pixels.Color(0, colorPos * 3, 255 - colorPos * 3);
	}
	colorPos -= 170;
	return pixels.Color(colorPos * 3, 255 - colorPos * 3, 0);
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

void onButtonPress(ButtonId id) {
	switch (id) {
		case BTN_VDN:  changeVolume(-VOL_STEP); return;
		case BTN_VUP:  changeVolume(VOL_STEP);  return;
		case BTN_MUTE: toggleMute();            return;
		default: break;
	}

	// Transport controls go to the phone over AVRCP
	if (!a2dp_sink.is_connected()) return;
	switch (id) {
		case BTN_PLAY:
			if (isPlaying()) a2dp_sink.pause();
			else a2dp_sink.play();
			break;
		case BTN_RWD: a2dp_sink.previous(); break;
		case BTN_FWD: a2dp_sink.next();     break;
		default: break;
	}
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
				onButtonPress((ButtonId)id);
			}
		} else if (b.pressed && b.touching && b.repeats && (int32_t)(now - b.nextRepeatAt) >= 0) {
			b.nextRepeatAt = now + VOL_REPEAT_MS;
			onButtonPress((ButtonId)id);
		}
	}
}


// ---------------------------------------------------------------------------
// VU meter
// ---------------------------------------------------------------------------

void initVuThresholds() {
	for (int i = 0; i < NUMPIXELS; i++) {
		// i = 0 is the quietest pixel, i = NUMPIXELS - 1 needs VU_TOP_DB
		float db = VU_TOP_DB - VU_RANGE_DB * (NUMPIXELS - 1 - i) / (NUMPIXELS - 1);
		vuThresholds[i] = (uint16_t)(32767.0f * powf(10.0f, db / 20.0f));
	}
}

// is there a way to alter the LED bars behavior based on the volume - challenge anyone?
void updateVuMeter(uint32_t now) {
	static uint32_t lastFall = 0;
	static uint32_t lastColorChange = 0;
	static uint8_t shownLevel = 255;
	static uint32_t shownColor = 0;

	portENTER_CRITICAL(&audioPeakMux);
	uint16_t peak = audioPeak;
	audioPeak = 0;
	portEXIT_CRITICAL(&audioPeakMux);

	uint8_t target = 0;
	while (target < NUMPIXELS && peak >= vuThresholds[target]) target++;

	// Jump up at once, fall back slowly
	if (target >= vuLevel) {
		vuLevel = target;
		lastFall = now;
	} else if (now - lastFall >= VU_FALL_MS) {
		vuLevel--;
		lastFall = now;
	}

	if (vuColor == 0 || now - lastColorChange >= VU_COLOR_MS) {
		vuColor = colorPicker(random(256));
		lastColorChange = now;
	}

	if (vuLevel == shownLevel && (vuLevel == 0 || vuColor == shownColor)) return;

	// Bars fill from the last pixel down
	for (int i = 0; i < NUMPIXELS; i++) {
		pixels.setPixelColor(i, i >= NUMPIXELS - vuLevel ? vuColor : 0);
	}
	pixels.show();
	shownLevel = vuLevel;
	shownColor = vuColor;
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
	Serial.printf("| vu:%u\n", vuLevel);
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
	initVuThresholds();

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
		updateVuMeter(now);
	}

	cassetteSAOPlay(now);
	debug(now);

	delay(1);  // yield to the Bluetooth and audio tasks
}
