#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.10"
# dependencies = ["bleak>=0.22"]
# ///
"""badgectl: change the Fony Bitman badge's settings from a computer over BLE.

    badgectl.py status                       what the badge is doing
    badgectl.py get                          every setting
    badgectl.py mode rainbow                 gradient | classic | rainbow | comets | spectrum |
                                             pulse | mirror (or 0-6)
    badgectl.py idle twinkle                 what runs with no music: rainbow | theater | wipe | scanner |
                                             twinkle | fire | breathe | comets | cycle (or 0-8)
    badgectl.py set brightness=96 fall=30    change settings (names below), then shows them
    badgectl.py pads                         live touch readings, for tuning thresholds (Ctrl-C stops)
    badgectl.py pads map                     what each pad does when tapped and when held
    badgectl.py pads set fwd.hold next-mode  change it: PAD.tap ACTION or PAD.hold ACTION, several at once if you like
    badgectl.py pads defaults                every pad does again what is printed on it
    badgectl.py reset | forget               defaults / unpair every phone, for settings and for music
                                             (asks first; --yes skips)
    badgectl.py scan                         list badges in range
    badgectl.py info                         firmware version and update state
    badgectl.py ota FILE.bin                 install firmware over BLE (stop music first; a FILE.json manifest next
                                             to it, from bundle_firmware.sh, gives the expected build)
    badgectl.py play | next | prev | mute    play/pause toggle, skip, mute toggle
    badgectl.py vol 64                       set the volume (0-127)
    badgectl.py now                          the track that is playing, if the phone says
    badgectl.py sleep 30 | off               pause and go dark after 1-240 minutes / cancel
    badgectl.py player                       what this badge supports, its sleep timer, and the sound connection
                                             with this computer
    badgectl.py page                         the badge calls this computer, once, to connect the sound (an experiment)
    badgectl.py frames                       live LED colours (Ctrl-C stops)
    badgectl.py selftest                     check the protocol code against the spec's vectors (no badge)

Settings for `set`: mode, brightness (8-255), fall (bar fall speed, px/s 5-100), peak-hold (ms 0-2000),
comet (px/s 5-60), beat (beat ratio 1.1-4.0), classic (colour period, s 0.3-10), vol-step (1-32),
hysteresis (1-20), threshold (all pads, 5-120), or one pad: play, rwd, fwd, vdn, vup, mute (5-120).
Idle (no music): idle (as above), idle-speed (0.2-4.0, x normal speed), idle-minutes (1-60, per animation
while cycling), idle-brightness (8-255).
Newer firmware: palette (1-4 colours, e.g. palette=ff0000,ffaa00, or off for the built-in ones), beat-flash (on | off),
dim-after (minutes without music or touch until the idle lights dim, 1-240, or off), dim-level (0-255, 0 = dark).

Pad actions: none, play-pause, next, prev, vol-up, vol-down, mute, next-mode, prev-mode (music), next-idle, prev-idle,
next-look, prev-look (the mode while music plays, else the idle animation), brighter, darker, lights (off / on),
sleep (30 min timer / cancel). vol-up, vol-down, brighter and darker as a tap repeat while the pad is held, so that pad
has no hold action. Holding Play for 3 s always opens pairing; its tap can be anything that does not repeat.
Holding Rwd and Mute together for 10 s makes the badge forget all phones, like `forget`, whatever the pads do (firmware 18).

The first time, pair: hold Play on the badge for 3 s (the lights pulse blue), then run any command
that reads settings; macOS pairs on its own. The protocol is SPEC-BLE.md part P, amended to v2 by
SPEC-IDLE.md part Q, to v3 by SPEC-V3.md and to v4 by SPEC-PADS.md; the sound connection is SPEC-PAIR.md. All are in Software/led_fx_tests.
"""
import argparse
import asyncio
import struct
import sys

SERVICE = "3be38360-8c57-4f88-8836-1d8f82cade6e"
STATUS = "3be38361-8c57-4f88-8836-1d8f82cade6e"
SETTINGS = "3be38362-8c57-4f88-8836-1d8f82cade6e"
PADS = "3be38363-8c57-4f88-8836-1d8f82cade6e"
COMMAND = "3be38364-8c57-4f88-8836-1d8f82cade6e"
INFO = "3be38365-8c57-4f88-8836-1d8f82cade6e"         # SPEC-OTA T1
OTA_CONTROL = "3be38366-8c57-4f88-8836-1d8f82cade6e"
OTA_DATA = "3be38367-8c57-4f88-8836-1d8f82cade6e"
PLAYER = "3be38368-8c57-4f88-8836-1d8f82cade6e"       # SPEC-PLAYER N1
NOW_PLAYING = "3be38369-8c57-4f88-8836-1d8f82cade6e"
LED_FRAME = "3be3836a-8c57-4f88-8836-1d8f82cade6e"
AUDIO_LINK = "3be3836b-8c57-4f88-8836-1d8f82cade6e"   # SPEC-PAIR K8
CAPABILITIES = ["transport", "volume", "now playing", "LED frames", "sleep timer", "palettes", "beat flash",
                "dim when idle", "one-step pairing", "page for sound",
                "pad map"]  # bits 0.. (SPEC-PLAYER N3, SPEC-V3 V8, SPEC-PAIR K9, SPEC-PADS PS4)
SLEEP_STATES = ["off", "running", "fading", "asleep"]
# command: (COMMAND byte, capability bit) (N4)
PLAYER_COMMANDS = {"play": (0x20, 0), "next": (0x21, 0), "prev": (0x22, 0), "mute": (0x23, 1), "vol": (0x24, 1),
                   "sleep": (0x25, 4)}
AUDIO_PAGE = 0x27  # SPEC-PAIR K10
AUDIO_KEYS = ["not known", "none", "stored"]
AUDIO_STATES = ["not connected", "connecting", "connected to this computer", "connected to another device"]
AUDIO_PAGES = [None, "calling", "connected", "failed"]
AUDIO_RESULTS = ["no reason given", "this computer has no public address", "audio is already connected", "too soon",
                 "an update is running", "no answer", "no audio key for this computer"]
OTA_SLOT_SIZE = 0x1E0000
OTA_STATES = ["idle", "receiving", "verifying", "done", "error", "preparing"]
OTA_ERRORS = ["none", "busy (another phone is updating)", "music is playing: stop it first", "bad size",
              "bad command", "chunk out of order", "flash write failed", "hash mismatch", "image rejected",
              "link not encrypted", "badge not ready (its current firmware is not yet confirmed)", "wrong state",
              "timed out", "not bonded", "sent too fast (queue overflow)"]
IMAGE_STATES = ["valid", "pending confirmation", "unknown"]
MODES = ["gradient", "classic", "rainbow", "comets", "spectrum", "pulse", "mirror"]
PAD_NAMES = ["play", "rwd", "fwd", "vdn", "vup", "mute"]
IDLE_ANIMS = ["rainbow", "theater", "wipe", "scanner", "twinkle", "fire", "breathe", "comets", "cycle"]
PROTO_VERSION, STATUS_LEN = 4, 10
SETTINGS_LENS = {1: 16, 2: 20, 3: 36, 4: 48}  # by version (SPEC-V3 V2, SPEC-PADS PS1)
# by code (SPEC-PADS PM1)
PAD_ACTIONS = ["none", "play-pause", "next", "prev", "vol-up", "vol-down", "mute", "next-mode", "prev-mode", "next-idle",
               "prev-idle", "next-look", "prev-look", "brighter", "darker", "lights", "sleep"]
PAD_REPEATS = {4, 5, 13, 14}  # as a tap (PM3)
PAD_PAIR = 0xFF               # Play's hold, always (PM5)
PAD_MAP_AT, PAD_MAP_BIT = 36, 10
DEFAULT_PAD_MAP = bytes.fromhex("01ff030c020b050004000600")  # PM2
# setting: capability bit (SPEC-V3 V8)
V3_SETTINGS = {"palette": 5, "beat-flash": 6, "dim-after": 7, "dim-level": 7}

# byte: (name, min, max, default) -- SPEC-BLE.md P4 + SPEC-IDLE.md Q1 + SPEC-V3.md V1 + SPEC-PADS.md PS1
FIELDS = [("version", 1, PROTO_VERSION, PROTO_VERSION), ("mode", 0, len(MODES) - 1, 0), ("brightness", 8, 255, 255), ("fallPxPerS", 5, 100, 25),
          ("peakHold10ms", 0, 200, 60), ("cometPxPerS", 5, 60, 20), ("beatRatioX10", 11, 40, 15),
          ("classicColor100ms", 3, 100, 15), ("volStep", 1, 32, 10)] + \
         [(f"touch_{p}", 5, 120, 20) for p in PAD_NAMES] + [("touchHysteresis", 1, 20, 3)] + \
         [("idleAnim", 0, 8, 8), ("idleSpeedX10", 2, 40, 10), ("idleCycleMin", 1, 60, 2), ("idleBrightness", 8, 255, 255)] + \
         [("paletteStops", 0, 4, 0)] + \
         [(f"palette{i // 3}{'rgb'[i % 3]}", 0, 255, d) for i, d in enumerate(bytes.fromhex("3a1fffc81fe0ff2e88ff9a2e"))] + \
         [("beatFlash", 0, 1, 0), ("dimAfterMin", 0, 240, 0), ("dimLevel", 0, 255, 32)] + \
         [(f"{p}.{w}", 0, 255, DEFAULT_PAD_MAP[2 * i + k]) for i, p in enumerate(PAD_NAMES) for k, w in enumerate(("tap", "hold"))]


def clamp_field(i, v):
    name, lo, hi, _ = FIELDS[i]
    if name == "mode":
        return v if lo <= v <= hi else 0
    return min(max(v, lo), hi)


def defaults():
    return [f[3] for f in FIELDS]


def encode(values):
    """The value in the version of values[0]: decode() keeps the one the badge uses, because older firmware drops
    any other (SPEC-V3 V4)."""
    return bytes(clamp_field(i, v) for i, v in enumerate(values[:SETTINGS_LENS[values[0]]]))


def decode(data):
    """-> (status, values): status 'ok' | 'badLength' | 'badVersion'. Always every field: those an older value does
    not carry are the defaults. values[0] is the version that was read."""
    if data is None or len(data) not in SETTINGS_LENS.values():
        return "badLength", None
    if SETTINGS_LENS.get(data[0]) != len(data):
        return "badVersion", None
    return "ok", [clamp_field(i, v) for i, v in enumerate(data)] + defaults()[len(data):]


def decode_status(data):
    if len(data) != STATUS_LEN:
        return None
    return dict(version=data[0], mode=data[1], connected=bool(data[2]), playing=bool(data[3]), muted=bool(data[4]),
                volume=data[5], pairing_seconds_left=data[6], modes=data[7], idle_anims=data[8], idle=data[9])


def mode_supported(mode, modes):
    """Older firmware has fewer modes (STATUS byte 7) and silently turns an unknown one into 0. Modes this tool
    does not know either are left to the usual clamping."""
    return mode >= len(MODES) or mode < modes


def decode_info(data):
    """SPEC-OTA T1: 40 bytes."""
    if len(data) != 40:
        return None
    return dict(version=data[0], build=struct.unpack("<I", bytes(data[1:5]))[0], slot=data[5], image=data[6],
                ota=data[7], fw=bytes(data[8:40]).split(b"\0")[0].decode("ascii", "replace"))


def decode_ota_status(data):
    """SPEC-OTA T4: [state, error, received u32]."""
    if len(data) != 6:
        return None
    return data[0], data[1], struct.unpack("<I", bytes(data[2:6]))[0]


def show_info(i):
    print(f"firmware {i['fw']} (build {i['build']}), running from app{i['slot']}, "
          f"image {IMAGE_STATES[min(i['image'], 2)]}, update {OTA_STATES[i['ota']] if i['ota'] < 6 else i['ota']}")


def decode_pads(data):
    if len(data) != 13:
        return None
    raw = list(struct.unpack("<6H", bytes(data[:12])))
    return raw, [bool(data[12] >> i & 1) for i in range(6)]


def player_command(cmd, value=None):
    """The COMMAND bytes for play | next | prev | mute | vol N | sleep MINUTES|off (SPEC-PLAYER N4)."""
    if cmd == "sleep" and str(value).lower() == "off":
        return bytes([0x26])
    op = PLAYER_COMMANDS[cmd][0]
    if cmd == "vol":
        return bytes([op, min(max(int(value), 0), 127)])
    if cmd == "sleep":
        return bytes([op, min(max(int(value), 1), 240)])
    return bytes([op])


def decode_player(data):
    """SPEC-PLAYER N2: 9 bytes or more -> (capability bits, sleep state, seconds left, minutes set, lights
    resting, lights switched off, settings changed with pads). Bytes 9 and 10 are SPEC-V3 VA12 and SPEC-PADS PS5; older
    firmware does not send them."""
    if len(data) < 9 or data[0] == 0:
        return None
    lights = data[9] if len(data) > 9 else 0
    return (*struct.unpack("<IBHB", bytes(data[1:9])), bool(lights & 1), bool(lights & 2), data[10] if len(data) > 10 else 0)


def decode_audio_link(data):
    """SPEC-PAIR K8 -> (key, audio, page, page result, seconds to the next page, reconnecting), or None. Unknown values read as 0."""
    if len(data) < 6 or data[0] == 0:
        return None
    sizes = (len(AUDIO_KEYS), len(AUDIO_STATES), len(AUDIO_PAGES), len(AUDIO_RESULTS))
    return (*(v if v < n else 0 for v, n in zip(data[1:5], sizes)), data[5], len(data) > 6 and data[6] == 1)


def decode_now_playing(data):
    """SPEC-PLAYER N5 -> (title, artist, album, duration ms), or None when malformed or cut short."""
    if len(data) < 8 or data[0] == 0 or len(data) < 8 + sum(data[5:8]):
        return None
    texts, at = [], 8
    for n in data[5:8]:
        texts.append(bytes(data[at:at + n]).decode("utf-8", "replace"))
        at += n
    return (*texts, struct.unpack("<I", bytes(data[1:5]))[0])


def decode_frame(data):
    """SPEC-PLAYER N7 -> [(r, g, b)], pixel 0 (the bottom of the meter) first."""
    if len(data) < 1 or data[0] == 0 or len(data) != 1 + 3 * data[0]:
        return None
    return [tuple(data[i:i + 3]) for i in range(1, len(data), 3)]


def show_now_playing(n):
    title, artist, album, ms = n
    if not (title or artist or album or ms):
        print("Nothing known about the current track.")
        return
    print(f"title     {title}\nartist    {artist}\nalbum     {album}")
    print(f"duration  {f'{ms // 60000}:{ms // 1000 % 60:02d}' if ms else 'unknown'}")


def show_player(p):
    caps, state, left, minutes, resting, switched_off, _ = p
    print("supports     " + (", ".join(c for i, c in enumerate(CAPABILITIES) if caps >> i & 1) or "nothing"))
    print(f"sleep timer  {SLEEP_STATES[state] if state < 4 else state}"
          + (f", {left // 60}:{left % 60:02d} left of {minutes} min" if state == 1 else ""))
    if switched_off:
        print("lights       switched off with a pad")
    elif resting:
        print("lights       resting (dimmed to off)")


def show_audio_link(a):
    key, audio, page, result, wait, reconnecting = a
    print(f"audio key    {AUDIO_KEYS[key]}\nsound        {AUDIO_STATES[audio]}")
    if reconnecting:
        print("reconnect    the badge is calling this device by itself")
    if page:
        print(f"page         {AUDIO_PAGES[page]}" + (f": {AUDIO_RESULTS[result]}" if page == 3 else "")
              + (f" (next one in {wait} s)" if wait else ""))


def show_settings(v):
    print(f"mode        {v[1]} ({MODES[v[1]]})")
    print(f"brightness  {v[2]}")
    print(f"fall        {v[3]} px/s")
    print(f"peak-hold   {v[4] * 10} ms")
    print(f"comet       {v[5]} px/s")
    print(f"beat        {v[6] / 10:.1f}")
    print(f"classic     {v[7] / 10:.1f} s")
    print(f"vol-step    {v[8]}")
    print("thresholds  " + "  ".join(f"{p}={v[9 + i]}" for i, p in enumerate(PAD_NAMES)))
    print(f"hysteresis  {v[15]}")
    print(f"idle        {v[16]} ({IDLE_ANIMS[v[16]]})")
    print(f"idle-speed  {v[17] / 10:.1f}x")
    print(f"idle-minutes {v[18]}")
    print(f"idle-brightness {v[19]}")
    if v[0] >= 3:
        print("palette     " + (",".join(bytes(v[21 + 3 * i:24 + 3 * i]).hex() for i in range(v[20])) or "off"))
        print(f"beat-flash  {'on' if v[33] else 'off'}")
        print(f"dim-after   {f'{v[34]} min' if v[34] else 'off'}")
        print(f"dim-level   {v[35]}")
    if v[0] >= 4:
        print("pads        `pads map` shows what they do")


def action_name(code):
    if code == PAD_PAIR:
        return "open pairing"
    return PAD_ACTIONS[code] if code < len(PAD_ACTIONS) else f"unknown ({code})"


def show_pad_map(v):
    print(f"{'pad':6}{'tap':14}hold")
    for i, p in enumerate(PAD_NAMES):
        tap, hold = v[PAD_MAP_AT + 2 * i:PAD_MAP_AT + 2 * i + 2]
        what = "(repeats the tap)" if tap in PAD_REPEATS else action_name(hold) + (" (3 s, fixed)" if i == 0 else "")
        print(f"{p:6}{action_name(tap):14}{what}")


def parse_pads(words):
    """['fwd.hold', 'next-mode', ...] -> [(byte of the pad's tap, is it the hold, action)], or exits with the reason (PA40)."""
    if not words or len(words) % 2:
        raise SystemExit("pads set takes pairs of PAD.tap or PAD.hold and an action, e.g. `pads set fwd.hold next-mode`")
    out = []
    for where, action in zip(words[::2], words[1::2]):
        pad, _, which = where.lower().partition(".")
        action = action.lower().replace("_", "-")
        if pad not in PAD_NAMES or which not in ("tap", "hold"):
            raise SystemExit(f"'{where}' is not a pad's tap or hold; pads: {', '.join(PAD_NAMES)}, e.g. fwd.hold")
        if action not in PAD_ACTIONS:
            raise SystemExit(f"unknown action '{action}'; actions: {', '.join(PAD_ACTIONS)}")
        code = PAD_ACTIONS.index(action)
        if pad == "play" and which == "hold":
            raise SystemExit("Holding Play for 3 s always opens pairing: it is the only way to pair, so it cannot be changed.")
        if pad == "play" and code in PAD_REPEATS:
            raise SystemExit(f"{action} repeats while a pad is held, and holding Play opens pairing. Choose another pad for it.")
        out.append((PAD_MAP_AT + 2 * PAD_NAMES.index(pad), which == "hold", code))
    return out


def apply_pads(v, changes):
    """Puts parse_pads()'s changes into the values; -> notes for the person. Taps first: they decide about the holds."""
    notes = []
    for at, hold, code in sorted(changes, key=lambda c: c[1]):
        pad = PAD_NAMES[(at - PAD_MAP_AT) // 2]
        if hold and code and v[at] in PAD_REPEATS:
            raise SystemExit(f"{pad}'s tap ({action_name(v[at])}) repeats while it is held, so it has no hold action.")
        v[at + hold] = code
        if not hold and code in PAD_REPEATS and v[at + 1]:
            notes.append(f"{pad}'s hold ({action_name(v[at + 1])}) is gone: {action_name(code)} repeats while the pad is held.")
            v[at + 1] = 0
    return notes


def parse_palette(text):
    """'ff0000,#00ff00' -> [[255, 0, 0], [0, 255, 0]]; 'off' -> []"""
    if text.lower() == "off":
        return []
    colours = [c.strip().lstrip("#") for c in text.split(",")]
    if not 1 <= len(colours) <= 4 or any(len(c) != 6 or set(c.lower()) - set("0123456789abcdef") for c in colours):
        raise SystemExit("palette takes 1 to 4 colours like ff0000,ffaa00, or off")
    return [list(bytes.fromhex(c)) for c in colours]


def apply_assignment(v, key, val):
    """Set one `key=value` from the command line into the list of values (before clamping)."""
    key = key.lower().replace("_", "-")
    if key == "mode":
        v[1] = MODES.index(val.lower()) if val.lower() in MODES else int(val)
    elif key == "brightness":
        v[2] = int(val)
    elif key == "fall":
        v[3] = int(val)
    elif key == "peak-hold":
        v[4] = round(int(val) / 10)
    elif key == "comet":
        v[5] = int(val)
    elif key == "beat":
        v[6] = round(float(val) * 10)
    elif key == "classic":
        v[7] = round(float(val) * 10)
    elif key == "vol-step":
        v[8] = int(val)
    elif key == "hysteresis":
        v[15] = int(val)
    elif key == "threshold":
        for i in range(6):
            v[9 + i] = int(val)
    elif key in PAD_NAMES:
        v[9 + PAD_NAMES.index(key)] = int(val)
    elif key == "idle":
        v[16] = IDLE_ANIMS.index(val.lower()) if val.lower() in IDLE_ANIMS else int(val)
    elif key == "idle-speed":
        v[17] = round(float(val) * 10)
    elif key == "idle-minutes":
        v[18] = int(val)
    elif key == "idle-brightness":
        v[19] = int(val)
    elif key == "palette":
        stops = parse_palette(val)
        v[20] = len(stops)
        for i, stop in enumerate(stops):
            v[21 + 3 * i:24 + 3 * i] = stop
    elif key == "beat-flash":
        if val.lower() not in ("on", "off"):
            raise SystemExit("beat-flash takes on or off")
        v[33] = int(val.lower() == "on")
    elif key == "dim-after":
        v[34] = 0 if val.lower() == "off" else int(val)
    elif key == "dim-level":
        v[35] = int(val)
    else:
        raise SystemExit(f"unknown setting '{key}' (see --help)")


def selftest():
    h = lambda s: bytes.fromhex(s.replace(" ", ""))
    ok = True

    def check(name, cond):
        nonlocal ok
        print(("PASS " if cond else "FAIL ") + name)
        ok &= bool(cond)

    # SPEC-IDLE Q4 (protocol v2); the P7 v1 vectors remain valid decode inputs.
    w1 = h("02 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF")
    v1 = h("01 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03")
    vv1 = h("03 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF 00 3A 1F FF C8 1F E0 FF 2E 88 FF 9A 2E 00 00 20")
    check("VV1", encode([3] + defaults()[1:]) == vv1 and decode(vv1) == ("ok", [3] + defaults()[1:]))
    check("W2", decode(v1) == ("ok", [1] + defaults()[1:]) and decode(w1) == ("ok", [2] + defaults()[1:]))
    check("W1 and V1 are written back in their own version (SPEC-V3 V4)",
          encode(decode(w1)[1]) == w1 and encode(decode(v1)[1]) == v1)
    vv2 = h("03 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 02 01 08 04 01 02 03 04 05 06 07 08 09 0A 0B FF 01 F0 FF")
    st, v = decode(h("03 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF 09 00 00 00 05 01 02 03 04 05 06 07 08 09 0A 0B FF 02"
                     " F1 FF"))
    check("VV2", st == "ok" and encode(v) == vv2)
    check("VV3", all(decode(bytes([k]) + bytes(n - 1))[0] == "badLength" for n in (15, 17, 19, 21, 35, 37, 47, 49) for k in (1, 2, 3, 4))
          and decode(b"\x02" + vv1[1:])[0] == decode(b"\x03" + w1[1:])[0] == decode(b"\x03" + v1[1:])[0] == "badVersion")
    check("VV5", encode([2] + v[1:]) == h("02 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 02 01 08"))
    check("VV6", decode_player(h("01 FF 00 00 00 00 00 00 00")) == (0xFF, 0, 0, 0, False, False, 0) and len(CAPABILITIES) == 11)
    vv8 = h("01 FF 00 00 00 00 00 00 00 01")
    check("VV8", decode_player(vv8) == (0xFF, 0, 0, 0, True, False, 0) and not decode_player(vv8[:9])[4]
          and not decode_player(vv8[:9] + b"\xFE")[4])
    v = defaults()
    for kv in (("palette", "#FF0000,00ff7f"), ("beat-flash", "on"), ("dim-after", "5"), ("dim-level", "0")):
        apply_assignment(v, *kv)
    check("v3 settings", encode([3] + v[1:]) == vv1[:20] + h("02 FF 00 00 00 FF 7F FF 2E 88 FF 9A 2E 01 05 00"))
    st, v = decode(h("02 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF 09 00 00 00"))
    check("W3", st == "ok" and encode(v) == h("02 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 02 01 08"))
    check("W4", decode(w1[:19])[0] == "badLength" and decode(w1 + b"\0")[0] == "badLength"
          and decode(b"\x01" + w1[1:])[0] == "badVersion" and decode(b"\x02" + v1[1:])[0] == "badVersion"
          and decode(b"")[0] == "badLength")
    s = decode_status(h("02 02 01 00 01 7F 3C 04 08 05"))
    check("W5", (s["mode"], s["connected"], s["playing"], s["muted"], s["volume"], s["pairing_seconds_left"],
                 s["modes"], s["idle_anims"], s["idle"]) == (2, True, False, True, 127, 60, 4, 8, 5))
    s = decode_status(h("02 02 01 00 01 7F 3C 07 08 05"))
    check("X1", s["mode"] == 2 and s["modes"] == len(MODES) == 7)
    check("old firmware", mode_supported(3, 4) and not mode_supported(4, 4) and mode_supported(6, 7))
    x2 = bytes([w1[0], 6]) + w1[2:]
    st, v = decode(x2)
    check("X2", st == "ok" and v[1] == 6 and encode(v) == x2 and decode(bytes([w1[0], 7]) + w1[2:])[1][1] == 0)
    st, v = decode(h("01 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF"))
    check("V2 as v1 input", st == "ok" and encode(v) == h("01 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14"))
    check("V4", decode_pads(h("3D 00 4B 00 39 00 E8 03 FF FF 00 00 21")) ==
          ([61, 75, 57, 1000, 65535, 0], [True, False, False, False, False, True]))
    # SPEC-PLAYER NV1..NV7
    nv1, nv2 = h("01 1F 00 00 00 00 00 00 00"), h("01 1F 00 00 00 01 08 07 1E")
    check("NV1", decode_player(nv1) == (0x1F, 0, 0, 0, False, False, 0))
    check("NV2", decode_player(nv2) == (0x1F, 1, 1800, 30, False, False, 0))
    check("NV3", decode_player(nv2 + b"\xA8") == (0x1F, 1, 1800, 30, False, False, 0) and decode_player(nv1[:8]) is None
          and decode_player(b"\0" + nv1[1:]) is None
          and decode_player(h("01 1F 00 00 80 00 00 00 00"))[0] == 0x8000001F)
    check("NV4", decode_now_playing(h("01 00 00 00 00 00 00 00")) == ("", "", "", 0))
    nv5 = h("01 60 D8 03 00 09 04 00 44 C3 A9 6A C3 A0 20 56 75 43 53 4E 59")
    check("NV5", decode_now_playing(nv5) == ("Déjà Vu", "CSNY", "", 252000)
          and decode_now_playing(nv5 + bytes(9)) == ("Déjà Vu", "CSNY", "", 252000)
          and decode_now_playing(nv5[:-1]) is None)
    nv6 = h("08 00 00 00 01 02 03 02 04 06 03 06 09 04 08 0C 05 0A 0F 06 0C 12 07 0E 15")
    check("NV6", decode_frame(nv6) == [(i, 2 * i, 3 * i) for i in range(8)] and decode_frame(nv6[:24]) is None)
    check("NV7", [player_command(*c).hex() for c in (("play",), ("next",), ("prev",), ("mute",), ("vol", 64),
          ("vol", 200), ("sleep", 30), ("sleep", 999), ("sleep", "off"))] ==
          ["20", "21", "22", "23", "2440", "247f", "251e", "25f0", "26"])
    # SPEC-PAIR KV3..KV8
    check("KV3..KV5", [decode_audio_link(h(v)) for v in ("01 02 00 00 00 00 00", "01 02 01 01 00 1E 00", "01 01 00 03 06 00 00")] ==
          [(2, 0, 0, 0, 0, False), (2, 1, 1, 0, 30, False), (1, 0, 3, 6, 0, False)])
    check("KV6", decode_audio_link(h("01 02 00 03 05 0F")) == (2, 0, 3, 5, 15, False)
          and decode_audio_link(h("01 09 09 09 09 00")) == (0, 0, 0, 0, 0, False)
          and decode_audio_link(h("01 02 00 00 00 00 01 77")) == (2, 0, 0, 0, 0, True)
          and decode_audio_link(h("00 02 00 00 00 00")) is None and decode_audio_link(h("01 02 00 00 00")) is None)
    check("KV7", decode_player(h("01 FF 07 00 00 00 00 00 00 00 00")) == (0x7FF, 0, 0, 0, False, False, 0))
    check("KV8", AUDIO_PAGE == 0x27)
    # SPEC-PADS PV1..PV6. The correction of PV3 is the badge's; this tool refuses such maps instead (PA40).
    pv1 = h("04") + vv1[1:] + DEFAULT_PAD_MAP
    check("PV1", encode(defaults()) == pv1 and all(decode(x)[1][1:] == defaults()[1:] for x in (pv1, vv1, w1, v1)))
    check("PV2", decode(b"\x03" + pv1[1:])[0] == decode(b"\x04" + vv1[1:])[0] == "badVersion")
    pv5 = pv1[:36] + h("01 FF 03 10 0D 00 05 00 00 00 06 00")
    check("PV5", encode(decode(pv5)[1]) == pv5 and encode(decode(pv1[:47] + b"\x42")[1])[47] == 0x42)
    check("PV6", decode_player(h("01 FF 07 00 00 00 00 00 00 02 05")) == (0x7FF, 0, 0, 0, False, True, 5))
    # SPEC-OTA OV5, OV7
    class LossyBadge:
        """An older transfer still runs; then the badge answers the first chunk with an error."""
        is_connected, mtu_size = True, 517

        def __init__(self, error):
            self.error, self.status, self.commands = error, (1, 0, 10100), []

        async def read_gatt_char(self, _):
            return struct.pack("<BBI", *self.status)

        async def start_notify(self, *_):
            pass

        async def write_gatt_char(self, uuid, data, response):
            if uuid == OTA_DATA:
                self.status = (4, self.error, 0)
            else:
                self.commands.append(data[0])
                self.status = (0, 0, 0) if data[0] == 0x12 else (1, 0, 0)

    def outcome(error):
        import contextlib, io
        badge = LossyBadge(error)
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                asyncio.run(send_image(badge, bytes(6000), bytes(32), 2, set()))
        except LinkLost:
            return badge.commands, "start over"
        except SystemExit:
            return badge.commands, "failed"

    check("OV5, OV7", all(outcome(e) == ([0x12, 0x10], "start over" if e in (5, 12, 14) else "failed")
                          for e in range(1, 15)))
    # SPEC-OTA OV8, OV10: two badges in range, both named alike; the wrong one is always heard first after the start
    class Badge:
        def __init__(self, address):
            self.address, self.name, self.on = address, "FONY BITMAN", True
            self.build, self.image, self.status, self.data, self.log = 15, 0, (0, 0, 0), b"", []
            self.drop_at = self.end_error = self.restart = None
            self.bad_reads = 0      # reads of an error that lose the link

    class Client:
        mtu_size = 517

        def __init__(self, badge):
            self.badge, self.address, self.is_connected = badge, badge.address, False

        async def connect(self):
            b = self.badge
            self.is_connected = True
            b.log.append("connect")
            if b.restart:
                b.build, b.image, b.status, b.restart = b.restart, 1, (0, 0, 0), None

        async def disconnect(self):
            self.is_connected = False

        async def start_notify(self, *_):
            pass

        def need_link(self):
            if not self.is_connected:
                raise OSError("not connected")

        async def read_gatt_char(self, uuid):
            self.need_link()
            b = self.badge
            if uuid == SETTINGS:
                return encode(defaults())
            if uuid == INFO:
                return struct.pack("<BIBBB32s", 2, b.build, 0, b.image, b.status[0], b"test")
            if b.status[0] == 4 and b.bad_reads:
                b.bad_reads -= 1
                self.is_connected = False
                raise OSError("link lost")
            return struct.pack("<BBI", *b.status)

        async def write_gatt_char(self, uuid, data, response):
            self.need_link()
            b = self.badge
            if uuid == OTA_DATA:
                b.data += data[4:]
                b.status = (1, 0, len(b.data))
                if b.drop_at and len(b.data) >= b.drop_at:
                    b.drop_at, b.status, self.is_connected = None, (0, 0, 0), False
                return
            b.log.append(data[0])
            if data[0] == 0x10:
                b.data, b.status = b"", (1, 0, 0)
            elif data[0] == 0x11 and b.end_error:
                b.status, b.end_error, self.is_connected = (4, b.end_error, len(b.data)), None, False
            elif data[0] == 0x11:
                b.status, b.restart = (3, 0, len(b.data)), 16
            elif data[0] == 0x13:
                b.image = 0

    def update(leave=False, **faults):
        """Updates badge A with badge B next to it; returns both and the message of a failure."""
        import argparse, contextlib, hashlib, io, json, os, tempfile, types
        from unittest import mock
        a, b = Badge("A"), Badge("B")
        for name, value in faults.items():
            setattr(a, name, value)
        order = [a, b]

        class Scanner:
            def __init__(self, detection_callback, service_uuids):
                self.seen = detection_callback

            async def __aenter__(self):
                for badge in order:
                    if badge.on:
                        self.seen(badge, types.SimpleNamespace(service_uuids=[SERVICE], rssi=-40))
                order[:] = [b, a]
                a.on = not leave
                return self

            async def __aexit__(self, *_):
                pass

        real_sleep = asyncio.sleep
        image = bytes(range(256)) * 40
        failure = None
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "new.bin")
            with open(path, "wb") as f:
                f.write(image)
            with open(os.path.join(folder, "new.json"), "w") as f:
                json.dump(dict(sha256=hashlib.sha256(image).hexdigest(), size=len(image), build=16), f)
            with mock.patch.dict(sys.modules, bleak=types.SimpleNamespace(BleakScanner=Scanner, BleakClient=Client)), \
                    mock.patch.object(asyncio, "sleep", lambda _: real_sleep(0)), \
                    contextlib.redirect_stdout(io.StringIO()):
                try:
                    asyncio.run(run_ota(argparse.Namespace(values=[path], name=None, timeout=0.01)))
                except SystemExit as e:
                    failure = str(e)
        return a, b, failure, a.data == image

    a, b, failure, whole = update(drop_at=3000)
    check("OV10 the same badge", failure is None and whole and (a.build, a.image) == (16, 0) and not b.log
          and a.log == ["connect", 0x10, "connect", 0x10, 0x11, "connect", 0x13])
    a, b, failure, _ = update(drop_at=3000, leave=True)
    check("OV10 only another badge", "did not come back" in (failure or "") and not b.log and a.log == ["connect", 0x10])
    for error in (3, 5, 6, 7, 8, 12, 14):
        a, b, failure, _ = update(end_error=error)
        again = error in OTA_TRANSFER_ERRORS
        check(f"OV8 error {error}", a.log.count(0x10) == (2 if again else 1) and not b.log
              and (failure is None and a.build == 16 if again else OTA_ERRORS[error] in (failure or "") and a.build == 15))
    a, b, failure, _ = update(end_error=7, bad_reads=2)
    check("OV8 the link drops again", OTA_ERRORS[7] in (failure or "") and a.log.count("connect") == 4 and not b.log)
    a, b, failure, _ = update(end_error=7, bad_reads=99)
    check("OV8 it keeps dropping", "keeps dropping" in (failure or "") and a.log.count(0x10) == 1)
    # SPEC-OTA OV2
    check("OV2", all(after_drop(end, n, dict(build=b, image=img, ota=ota), 16) == want for end, n, b, img, ota, want in (
        (False, 0, 15, 0, 0, "start over"), (False, 2, 15, 0, 0, "start over"), (False, 3, 15, 0, 0, "give up"),
        (True, 0, 15, 0, 0, "start over"), (True, 3, 15, 0, 0, "give up"), (True, 0, 16, 0, 0, "start over"),
        (True, 3, 16, 1, 0, "confirm"), (True, 3, 15, 0, 3, "wait for restart"), (False, 0, 15, 0, 3, "start over"))))
    check("OV2 errors", [after_drop(True, n, dict(build=15, image=0, ota=4), 16, e) for n, e in ((0, 7), (3, 7), (0, 5), (3, 5))]
          == ["fail", "fail", "start over", "give up"])
    v = defaults()
    notes = apply_pads(v, parse_pads(["vup.hold", "none", "mute.hold", "lights", "mute.tap", "sleep", "rwd.tap", "Darker"]))
    check("pads set", bytes(v[36:]) == h("01 FF 0E 00 02 0B 05 00 04 00 10 0F") and len(notes) == 1)

    def refused(*words):
        try:
            apply_pads(defaults(), parse_pads(words))
        except SystemExit:
            return True
        return False
    check("pads refused", all(refused(*w) for w in (
        ("play.hold", "none"), ("play.tap", "vol-up"), ("vup.hold", "mute"), ("fwd.tap", "brighter", "fwd.hold", "next"),
        ("fwd", "next"), ("fwd.tap",), ("fwd.tap", "jump"), ())) and not refused("play.tap", "lights"))
    return 0 if ok else 1


# --- BLE ---------------------------------------------------------------------------------------------------

PAIR_HINT = ("The badge refused to pair. Hold Play on the badge for 3 seconds (the lights pulse blue), "
             "then run the command again within a minute.")
STALE_HINT = ("This computer still remembers an old pairing that the badge has forgotten (after `forget`, "
              "or a badge reflash). Remove it on this computer: on a Mac, open System Settings > Bluetooth, "
              "find FONY BITMAN and choose Forget This Device. Then hold Play on the badge for 3 seconds "
              "and run the command again.")


async def find_badge(timeout, name, first=False, address=None):
    """Badges heard within `timeout` seconds, strongest first. With first=True, stop at the first one heard:
    the badge advertises only every 500 ms (to leave the radio to audio), so a scan can take a few seconds. With `address` only that very badge counts, whatever its name."""
    from bleak import BleakScanner
    badges = {}
    heard = asyncio.Event()

    def seen(d, a):
        if SERVICE not in [u.lower() for u in a.service_uuids]:
            return
        if address is not None:
            if d.address != address:
                return
        elif name and (d.name or "").lower() != name.lower() and d.address != name:
            return
        badges[d.address] = (d, a)
        heard.set()

    async with BleakScanner(detection_callback=seen, service_uuids=[SERVICE]):
        if first:
            try:
                await asyncio.wait_for(heard.wait(), timeout)
            except asyncio.TimeoutError:
                pass
        else:
            await asyncio.sleep(timeout)
    return sorted(badges.values(), key=lambda da: -da[1].rssi)


async def connect(args, address=None):
    """The first badge heard that fits `--name`; with `address`, that badge and no other (SPEC-OTA G20)."""
    from bleak import BleakClient
    badges = await find_badge(args.timeout, args.name, first=True, address=address)
    if not badges:
        raise SystemExit("No badge found. Is it on and in range? (Try `scan`, or a longer --timeout.)")
    client = BleakClient(badges[0][0])
    try:
        await client.connect()
    except Exception as e:  # CoreBluetooth error 14: the badge no longer has the key this computer holds
        try:  # drop the half-open link, or macOS hides the badge from the next scan for a few seconds
            await client.disconnect()
        except Exception:
            pass
        if "Code=14" in str(e) or "removed pairing" in str(e):
            raise SystemExit(f"{STALE_HINT}\n({type(e).__name__}: {e})")
        raise
    return client


async def read_settings(client):
    try:
        data = await client.read_gatt_char(SETTINGS)
    except Exception as e:  # macOS reports a refused pairing as an authentication/encryption error
        raise SystemExit(f"{PAIR_HINT}\n({type(e).__name__}: {e})")
    st, v = decode(data)
    if st != "ok":
        raise SystemExit(f"The badge sent settings this tool does not understand ({st}).")
    return v


async def write_settings(client, v):
    try:
        await client.write_gatt_char(SETTINGS, encode(v), response=True)
    except Exception as e:
        raise SystemExit(f"{PAIR_HINT}\n({type(e).__name__}: {e})")
    await asyncio.sleep(0.4)  # the badge applies writes in its main loop and refreshes the value every 200 ms
    return await read_settings(client)


class LinkLost(Exception):
    """The link to the badge went away before the badge had the whole image (SPEC-OTA G18)."""


OTA_RESTARTS = 3    # G18
OTA_COME_BACK = 5
OTA_CALL_LIMIT = 8
OTA_STALL_LIMIT = 10
OTA_TRANSFER_ERRORS = (5, 12, 14)   # chunks got lost or late on the way


def in_time(call):
    """No BLE call may wait forever on a dead link (G18)."""
    return asyncio.wait_for(call, OTA_CALL_LIMIT)


def after_drop(end_sent, restarts, info, build, error=0):
    """What follows once the badge answers again after a lost link (G18). `error`: what ended this transfer, or 0."""
    if end_sent and info["ota"] == 3:
        return "wait for restart"
    if end_sent and build in (0, info["build"]) and info["image"] == 1:  # 0: no manifest
        return "confirm"
    if error and error not in OTA_TRANSFER_ERRORS:
        return "fail"
    return "start over" if restarts < OTA_RESTARTS else "give up"


async def send_image(client, image, digest, build, said):
    """One transfer from the first byte to the commit (G2..G5). Adds "begin" and "end" to the set `said`."""
    import time
    status = {"s": (0, 0, 0)}

    def on_status(_, data):
        d = decode_ota_status(data)
        if d:
            status["s"] = d

    async def fresh():
        d = decode_ota_status(await in_time(client.read_gatt_char(OTA_CONTROL)))
        if d:
            status["s"] = d
        return status["s"]

    def fail(where):
        st, err, got = status["s"]
        if st == 4 and err in OTA_TRANSFER_ERRORS:
            raise LinkLost(OTA_ERRORS[err])
        raise SystemExit(f"Update failed while {where}: {OTA_ERRORS[err] if err < len(OTA_ERRORS) else err} "
                         f"(state {OTA_STATES[st] if st < 6 else st}, {got} bytes accepted)")

    def check(where):
        if status["s"][0] == 4:
            fail(where)
        if not client.is_connected or status["s"][0] == 0:  # the badge drops the image with the link
            raise LinkLost()

    t0 = time.time()
    if "end" in said and (await fresh())[0] == 3:
        return
    # A transfer still runs. ABORT ends an older one of this link; the badge drops another link's with that link (G4)
    if (await fresh())[0] in (1, 2, 5):
        await in_time(client.write_gatt_char(OTA_CONTROL, bytes([0x12]), response=True))
    while (await fresh())[0] in (1, 2, 5):
        if time.time() - t0 > 10:
            raise SystemExit("Update failed: another phone is updating the badge.")
        await asyncio.sleep(0.5)
    await in_time(client.start_notify(OTA_CONTROL, on_status))
    begin = bytes([0x10]) + struct.pack("<I", len(image)) + digest + struct.pack("<I", build)
    said.add("begin")
    await in_time(client.write_gatt_char(OTA_CONTROL, begin, response=True))
    print(f"Erasing the inactive slot for {len(image)} bytes...")
    t0 = time.time()
    while True:
        st = (await fresh())[0]
        if st == 1:
            break
        if st == 4 or time.time() - t0 > 60:
            fail("preparing")
        await asyncio.sleep(0.3)
    mtu = getattr(client, "mtu_size", 23) or 23
    chunk = max(1, min(508, mtu - 7))
    print(f"Sending in {chunk}-byte chunks (MTU {mtu})")
    sent, t0, last_print, last_ack, last_ack_t = 0, time.time(), 0.0, 0, time.time()
    progress_t = time.time()
    window = 8 * chunk
    while sent < len(image):
        check("sending")
        acked = status["s"][2]
        if acked != last_ack:
            last_ack, last_ack_t = acked, time.time()
            progress_t = last_ack_t
        if sent - acked >= window:
            if time.time() - last_ack_t > 3:
                await fresh()
                check("sending")
                last_ack_t = time.time()
                if status["s"][2] == last_ack and last_ack_t - progress_t >= OTA_STALL_LIMIT:
                    raise LinkLost(f"no progress for {OTA_STALL_LIMIT} s")
            await asyncio.sleep(0.005)
            continue
        n = min(chunk, len(image) - sent)
        await in_time(client.write_gatt_char(OTA_DATA, struct.pack("<I", sent) + image[sent:sent + n], response=False))
        sent += n
        if time.time() - last_print > 1:
            rate = acked / max(time.time() - t0, 0.001)
            left = (len(image) - acked) / rate if rate > 0 else 0
            print(f"  {acked * 100 // len(image):3d}%  {rate / 1024:5.1f} KiB/s  about {left:4.0f} s left", flush=True)
            last_print = time.time()
    t1 = time.time()
    while (await fresh())[2] < len(image):
        check("finishing the transfer")
        if time.time() - t1 > OTA_STALL_LIMIT:
            raise LinkLost(f"no progress for {OTA_STALL_LIMIT} s")
        await asyncio.sleep(0.2)
    print(f"Sent {len(image)} bytes in {time.time() - t0:.0f} s; verifying...")
    said.add("end")
    await in_time(client.write_gatt_char(OTA_CONTROL, bytes([0x11]), response=True))
    t1 = time.time()
    while True:
        st = (await fresh())[0]
        if st == 3:
            break
        if st == 4 or time.time() - t1 > 60:
            fail("verifying")
        await asyncio.sleep(0.3)


async def come_back(args, address, end_sent):
    """A new, encrypted link to the same badge after a lost one, and the badge's INFO (G18)."""
    for n in range(OTA_COME_BACK):
        client = None
        await asyncio.sleep(1)
        try:
            client = await connect(args, address)
            await in_time(read_settings(client))
            return client, decode_info(await in_time(client.read_gatt_char(INFO)))
        except (Exception, SystemExit) as e:
            if client is not None:
                await hang_up(client)
            if STALE_HINT in str(e):
                raise
    raise SystemExit("The connection dropped and the badge did not come back. " +
                     ("Run `info` to see which firmware it runs." if end_sent else "It keeps its current firmware."))


async def hang_up(client):
    try:
        await asyncio.wait_for(client.disconnect(), 3)
    except Exception:
        pass


async def run_ota(args):
    """SPEC-OTA T2/T3, G2..G9, G18: install a firmware image, wait for the badge to restart, confirm it."""
    import hashlib, json, os, time
    image = open(args.values[0], "rb").read()
    if not 0 < len(image) <= OTA_SLOT_SIZE:
        raise SystemExit(f"{args.values[0]} is {len(image)} bytes; the badge takes 1..{OTA_SLOT_SIZE}")
    digest = hashlib.sha256(image).digest()
    manifest_path = os.path.splitext(args.values[0])[0] + ".json"
    build = 0
    if os.path.exists(manifest_path):
        m = json.load(open(manifest_path))
        if m.get("sha256") != digest.hex() or m.get("size") != len(image):
            raise SystemExit(f"{manifest_path} does not describe {args.values[0]} (size or SHA-256 differ)")
        build = int(m["build"])
    client = await connect(args)
    address = client.address                   # G20: from here on this badge and no other
    print(f"Updating the badge {address}")
    said, restarts, restarted = set(), 0, False    # said is never cleared: the badge may have committed after all

    try:
        await read_settings(client)            # pairs and encrypts first if needed
        show_info(decode_info(await client.read_gatt_char(INFO)))
        while True:
            try:
                await send_image(client, image, digest, build, said)
                break
            except Exception as e:             # refusals by the badge are SystemExit
                print(f"The transfer broke off ({type(e).__name__} {e}); connecting again...", flush=True)
            await hang_up(client)
            client, info = await come_back(args, address, "end" in said)
            error, polls, breaks = 0, 0, 0
            while True:
                try:
                    if "end" in said and info["ota"] in (1, 2, 5) and polls < 60:   # END may still wait in its queue
                        polls += 1
                        await asyncio.sleep(0.5)
                        info = decode_info(await in_time(client.read_gatt_char(INFO)))
                        continue
                    if "begin" in said and info["ota"] == 4:   # INFO does not say which error
                        st = decode_ota_status(await in_time(client.read_gatt_char(OTA_CONTROL)))
                        error = st[1] if st and st[0] == 4 else 0
                    break
                except Exception:
                    breaks += 1
                    if breaks == OTA_COME_BACK:
                        raise SystemExit("The connection keeps dropping. Run `info` to see which firmware the badge runs.")
                    await hang_up(client)
                    client, info = await come_back(args, address, "end" in said)
            if "end" in said and info["ota"] in (1, 2, 5):
                raise SystemExit("The badge is still busy with the new firmware. Run `info` later to see which one it runs.")
            then = after_drop("end" in said, restarts, info, build, error)
            if then == "fail":
                raise SystemExit(f"Update failed: {OTA_ERRORS[error] if error < len(OTA_ERRORS) else error}. "
                                 "The badge keeps its current firmware.")
            if then == "give up":
                raise SystemExit(f"The connection was interrupted {OTA_RESTARTS + 1} times. The badge keeps its current firmware.")
            if then != "start over":
                restarted = then == "confirm"
                break
            restarts += 1
            print(f"The update starts over, try {restarts + 1} of {OTA_RESTARTS + 1}.")
        print("Verified and committed" + ("." if restarted else "; the badge is restarting."))
    finally:
        if not restarted:
            await hang_up(client)
    if not restarted:
        # G8: reconnect, check the new firmware, then confirm it so it is kept
        await asyncio.sleep(6)
        t0 = time.time()
        while True:
            try:
                client = await connect(args, address)
                break
            except SystemExit:
                if time.time() - t0 > 120:
                    raise SystemExit("The badge did not come back within 2 minutes. If it stays away, it rolls back "
                                     "to the previous firmware by itself within 10 minutes.")
                await asyncio.sleep(3)
    try:
        await read_settings(client)
        info = decode_info(await client.read_gatt_char(INFO))
        show_info(info)
        if build and info["build"] != build:
            raise SystemExit(f"The badge runs build {info['build']}, not {build}: it has rolled back.")
        await client.write_gatt_char(OTA_CONTROL, bytes([0x13]), response=True)
        print("Confirmed; waiting for the badge to accept the new firmware (up to about 40 s)...")
        t0 = time.time()
        while time.time() - t0 < 90:
            info = decode_info(await client.read_gatt_char(INFO))
            if info["image"] == 0:
                show_info(info)
                print("Update complete.")
                return 0
            await asyncio.sleep(2)
        show_info(info)
        raise SystemExit("The badge did not report the new firmware as valid in time.")
    finally:
        if client.is_connected:
            await client.disconnect()


async def read_player(client, bit=None):
    """The PLAYER value; exits when the badge does not have capability `bit` (SPEC-PLAYER N3)."""
    p = None
    if client.services.get_characteristic(PLAYER) is not None:
        p = decode_player(await client.read_gatt_char(PLAYER))
    p = p or (0, 0, 0, 0, False, False, 0)
    if bit is not None and not p[0] >> bit & 1:
        raise SystemExit(f"This badge's firmware does not support this ({CAPABILITIES[bit]}). Update it first.")
    return p


async def run_player(client, args):
    """play | next | prev | mute | vol | sleep | now | player | frames"""
    if args.cmd == "player":
        p = await read_player(client)
        show_player(p)
        if p[0] >> 8 & 1 and client.services.get_characteristic(AUDIO_LINK) is not None:
            await read_settings(client)  # pairs first if needed
            a = decode_audio_link(await client.read_gatt_char(AUDIO_LINK))
            if a:
                show_audio_link(a)
    elif args.cmd == "page":
        await read_player(client, 9)
        await read_settings(client)
        await client.write_gatt_char(COMMAND, bytes([AUDIO_PAGE]), response=True)
        for _ in range(34):  # the badge gives it 15 s
            await asyncio.sleep(0.5)
            a = decode_audio_link(await client.read_gatt_char(AUDIO_LINK))
            if a and a[2] != 1:
                break
        if a:
            show_audio_link(a)
    elif args.cmd == "now":
        await read_player(client, 2)
        await read_settings(client)  # pairs first if needed
        n = decode_now_playing(await client.read_gatt_char(NOW_PLAYING))
        if n is None:
            raise SystemExit("The badge sent track information this tool does not understand.")
        show_now_playing(n)
    elif args.cmd == "frames":
        await read_player(client, 3)
        await read_settings(client)

        def on_frame(_, data):
            f = decode_frame(data)
            if f:
                print("  ".join(f"{r:02x}{g:02x}{b:02x}" for r, g, b in f), flush=True)

        print("bottom of the meter first; Ctrl-C stops")
        await client.start_notify(LED_FRAME, on_frame)
        while True:
            await asyncio.sleep(1)
    else:
        await read_player(client, PLAYER_COMMANDS[args.cmd][1])
        await read_settings(client)
        await client.write_gatt_char(COMMAND, player_command(args.cmd, *args.values), response=True)
        await asyncio.sleep(0.6)  # the badge runs it from its main loop, then refreshes STATUS every 200 ms
        if args.cmd == "sleep":
            show_player(await read_player(client))
        else:
            s = decode_status(await client.read_gatt_char(STATUS))
            print(f"{'playing' if s['playing'] else 'not playing'}{', muted' if s['muted'] else ''}, volume {s['volume']}")


async def run(args):
    if args.cmd == "scan":
        badges = await find_badge(args.timeout, args.name)
        for d, a in badges:
            print(f"{d.name or '?':14} {d.address}  signal {a.rssi} dBm")
        if not badges:
            print("No badge found.")
        return 0

    if args.cmd == "ota":
        return await run_ota(args)
    client = await connect(args)
    try:
        if args.cmd in PLAYER_COMMANDS or args.cmd in ("now", "player", "page", "frames"):
            await run_player(client, args)
        elif args.cmd == "info":
            show_info(decode_info(await client.read_gatt_char(INFO)))
        elif args.cmd == "status":
            s = decode_status(await client.read_gatt_char(STATUS))
            print(f"mode {s['mode']} ({MODES[s['mode']] if s['mode'] < len(MODES) else '?'}), audio {'connected' if s['connected'] else 'waiting'}"
                  f"{', playing' if s['playing'] else ''}{', muted' if s['muted'] else ''}, volume {s['volume']}")
            print(f"pairing window: {str(s['pairing_seconds_left']) + ' s left' if s['pairing_seconds_left'] else 'closed'}")
            if not (s["connected"] and s["playing"]):
                print(f"idle animation: {IDLE_ANIMS[s['idle']] if s['idle'] < 8 else '?'}")
        elif args.cmd == "get":
            show_settings(await read_settings(client))
        elif args.cmd in ("set", "mode", "idle"):
            v = await read_settings(client)
            pairs = [(args.cmd, args.values[0])] if args.cmd in ("mode", "idle") else [a.split("=", 1) for a in args.values]
            for kv in pairs:
                if len(kv) != 2:
                    raise SystemExit(f"expected name=value, got '{kv[0]}'")
                bit = V3_SETTINGS.get(kv[0].lower().replace("_", "-"))
                if bit is not None:
                    await read_player(client, bit)  # exits when this badge does not have it
                apply_assignment(v, *kv)
            if any(kv[0].lower() == "mode" for kv in pairs):
                s = decode_status(await client.read_gatt_char(STATUS))
                if s and not mode_supported(v[1], s["modes"]):
                    raise SystemExit(f"this badge's firmware has only modes 0-{s['modes'] - 1}: update it first")
            show_settings(await write_settings(client, v))
        elif args.cmd == "pads" and args.values:
            await read_player(client, PAD_MAP_BIT)
            v = await read_settings(client)
            if args.values[0] == "set":
                for note in apply_pads(v, parse_pads(args.values[1:])):
                    print(note)
            elif args.values[0] == "defaults":
                v[PAD_MAP_AT:] = DEFAULT_PAD_MAP
            if args.values[0] != "map":
                v = await write_settings(client, v)
            show_pad_map(v)
        elif args.cmd == "pads":
            await read_settings(client)  # pairs first if needed
            names = "  ".join(f"{p:>6}" for p in PAD_NAMES)
            print(f"{names}   (* = pressed; Ctrl-C stops)")

            def on_pads(_, data):
                d = decode_pads(data)
                if d:
                    raw, pressed = d
                    print("  ".join(f"{r:>5}{'*' if p else ' '}" for r, p in zip(raw, pressed)), flush=True)

            await client.start_notify(PADS, on_pads)
            while True:
                await asyncio.sleep(1)
        elif args.cmd in ("reset", "forget"):
            what = "reset every setting to its default" if args.cmd == "reset" else \
                "unpair every phone and computer, for settings and for music (each must pair again)"
            if not args.yes and input(f"This will {what}. Type yes: ").strip().lower() != "yes":
                print("Cancelled.")
                return 1
            await read_settings(client)  # pairs first if needed
            await client.write_gatt_char(COMMAND, bytes([1 if args.cmd == "reset" else 2]), response=True)
            print("Done." if args.cmd == "reset" else
                  "Done. To pair this computer again, first remove the badge from its Bluetooth settings "
                  "(on a Mac: System Settings > Bluetooth > FONY BITMAN > Forget This Device).")
            if args.cmd == "reset":
                await asyncio.sleep(0.4)
                show_settings(await read_settings(client))
    finally:
        if client.is_connected:
            await client.disconnect()
    return 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("cmd", choices=["status", "get", "set", "mode", "idle", "pads", "reset", "forget", "scan", "selftest",
                                   "info", "ota", *PLAYER_COMMANDS, "now", "player", "page", "frames"])
    p.add_argument("values", nargs="*", help="for set: name=value ...; for mode: a mode name or number; for pads: map, set, defaults")
    p.add_argument("--name", help="badge name or address, when several are in range")
    p.add_argument("--timeout", type=float, default=10.0, help="most seconds to look for the badge (default 10)")
    p.add_argument("--yes", action="store_true", help="do not ask before reset/forget")
    args = p.parse_args()
    if args.cmd == "selftest":
        return selftest()
    if args.cmd == "pads" and args.values:
        if args.values[0] == "set":
            parse_pads(args.values[1:])  # exits when something is wrong, before looking for the badge
        elif args.values not in (["map"], ["defaults"]):
            p.error("pads takes nothing (live readings), map, defaults, or set PAD.tap|PAD.hold ACTION ...")
    if args.cmd == "mode" and len(args.values) != 1:
        p.error("mode takes one value, e.g. `mode rainbow`")
    if args.cmd == "vol" and not (len(args.values) == 1 and args.values[0].isdigit()):
        p.error("vol takes a volume, 0-127, e.g. `vol 64`")
    if args.cmd == "sleep" and not (len(args.values) == 1 and (args.values[0].lower() == "off" or
                                    (args.values[0].isdigit() and int(args.values[0]) > 0))):
        p.error("sleep takes minutes (1-240) or off, e.g. `sleep 30`")
    if args.cmd in ("play", "next", "prev", "mute", "page") and args.values:
        p.error(f"{args.cmd} takes no value")
    if args.cmd == "ota" and len(args.values) != 1:
        p.error("ota takes one firmware file, e.g. `ota badge.bin`")
    if args.cmd == "idle" and len(args.values) != 1:
        p.error("idle takes one value, e.g. `idle twinkle` or `idle cycle`")
    if args.cmd == "set" and not args.values:
        p.error("set needs name=value pairs, e.g. `set brightness=96`")
    try:
        return asyncio.run(run(args))
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main())
