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
    badgectl.py reset | forget               defaults / unpair every phone (asks first; --yes skips)
    badgectl.py scan                         list badges in range
    badgectl.py info                         firmware version and update state
    badgectl.py ota FILE.bin                 install firmware over BLE (stop music first; a FILE.json manifest next
                                             to it, from bundle_firmware.sh, gives the expected build)
    badgectl.py selftest                     check the protocol code against the spec's vectors (no badge)

Settings for `set`: mode, brightness (8-255), fall (bar fall speed, px/s 5-100), peak-hold (ms 0-2000),
comet (px/s 5-60), beat (beat ratio 1.1-4.0), classic (colour period, s 0.3-10), vol-step (1-32),
hysteresis (1-20), threshold (all pads, 5-120), or one pad: play, rwd, fwd, vdn, vup, mute (5-120).
Idle (no music): idle (as above), idle-speed (0.2-4.0, x normal speed), idle-minutes (1-60, per animation
while cycling), idle-brightness (8-255).

The first time, pair: hold Play on the badge for 3 s (the lights pulse blue), then run any command
that reads settings; macOS pairs on its own. The protocol is SPEC-BLE.md part P, amended to v2 by
SPEC-IDLE.md part Q, in Software/led_fx_tests.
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
PROTO_VERSION, PROTO_VERSION_V1, SETTINGS_LEN, SETTINGS_LEN_V1, STATUS_LEN = 2, 1, 20, 16, 10

# byte: (name, min, max, default) -- SPEC-BLE.md P4 + SPEC-IDLE.md Q1
FIELDS = [("version", 2, 2, 2), ("mode", 0, len(MODES) - 1, 0), ("brightness", 8, 255, 255), ("fallPxPerS", 5, 100, 25),
          ("peakHold10ms", 0, 200, 60), ("cometPxPerS", 5, 60, 20), ("beatRatioX10", 11, 40, 15),
          ("classicColor100ms", 3, 100, 15), ("volStep", 1, 32, 10)] + \
         [(f"touch_{p}", 5, 120, 20) for p in PAD_NAMES] + [("touchHysteresis", 1, 20, 3)] + \
         [("idleAnim", 0, 8, 8), ("idleSpeedX10", 2, 40, 10), ("idleCycleMin", 1, 60, 2), ("idleBrightness", 8, 255, 255)]


def clamp_field(i, v):
    name, lo, hi, _ = FIELDS[i]
    if name == "mode":
        return v if lo <= v <= hi else 0
    return min(max(v, lo), hi)


def defaults():
    return [f[3] for f in FIELDS]


def encode(values):
    """Always the 20-byte v2 value (SPEC-IDLE Q1)."""
    out = [clamp_field(i, v) for i, v in enumerate(values)]
    out[0] = PROTO_VERSION
    return bytes(out)


def decode(data):
    """-> (status, values): status 'ok' | 'badLength' | 'badVersion'. A 16-byte v1 value decodes with the idle
    defaults (SPEC-IDLE Q1)."""
    if data is None or len(data) not in (SETTINGS_LEN, SETTINGS_LEN_V1):
        return "badLength", None
    v1 = len(data) == SETTINGS_LEN_V1
    if data[0] != (PROTO_VERSION_V1 if v1 else PROTO_VERSION):
        return "badVersion", None
    values = [clamp_field(i, v) for i, v in enumerate(data)] if not v1 else \
        [clamp_field(i, v) for i, v in enumerate(data)] + defaults()[SETTINGS_LEN_V1:]
    values[0] = PROTO_VERSION
    return "ok", values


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


def apply_assignment(v, key, val):
    """Set one `key=value` from the command line into the 20-value list (before clamping)."""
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
    check("W1", encode(defaults()) == w1)
    check("W2", decode(v1) == ("ok", defaults()) and decode(w1) == ("ok", defaults()))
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
    check("V2 as v1 input", st == "ok" and encode(v) == h("02 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 0A 02 FF"))
    check("V4", decode_pads(h("3D 00 4B 00 39 00 E8 03 FF FF 00 00 21")) ==
          ([61, 75, 57, 1000, 65535, 0], [True, False, False, False, False, True]))
    return 0 if ok else 1


# --- BLE ---------------------------------------------------------------------------------------------------

PAIR_HINT = ("The badge refused to pair. Hold Play on the badge for 3 seconds (the lights pulse blue), "
             "then run the command again within a minute.")
STALE_HINT = ("This computer still remembers an old pairing that the badge has forgotten (after `forget`, "
              "or a badge reflash). Remove it on this computer: on a Mac, open System Settings > Bluetooth, "
              "find FONY BITMAN and choose Forget This Device. Then hold Play on the badge for 3 seconds "
              "and run the command again.")


async def find_badge(timeout, name, first=False):
    """Badges heard within `timeout` seconds, strongest first. With first=True, stop at the first one heard:
    the badge advertises only every 500 ms (to leave the radio to audio), so a scan can take a few seconds."""
    from bleak import BleakScanner
    badges = {}
    heard = asyncio.Event()

    def seen(d, a):
        if SERVICE not in [u.lower() for u in a.service_uuids]:
            return
        if name and (d.name or "").lower() != name.lower() and d.address != name:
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


async def connect(args):
    from bleak import BleakClient
    badges = await find_badge(args.timeout, args.name, first=True)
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


async def run_ota(args):
    """SPEC-OTA T2/T3, G2..G9: install a firmware image, wait for the badge to restart, confirm it."""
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
    try:
        await read_settings(client)            # pairs and encrypts first if needed
        before = decode_info(await client.read_gatt_char(INFO))
        show_info(before)
        status = {"s": (0, 0, 0)}

        def on_status(_, data):
            d = decode_ota_status(data)
            if d:
                status["s"] = d

        async def fresh():
            d = decode_ota_status(await client.read_gatt_char(OTA_CONTROL))
            if d:
                status["s"] = d
            return status["s"]

        def fail(where):
            st, err, got = status["s"]
            raise SystemExit(f"Update failed while {where}: {OTA_ERRORS[err] if err < len(OTA_ERRORS) else err} "
                             f"(state {OTA_STATES[st] if st < 6 else st}, {got} bytes accepted)")

        await client.start_notify(OTA_CONTROL, on_status)
        begin = bytes([0x10]) + struct.pack("<I", len(image)) + digest + struct.pack("<I", build)
        await client.write_gatt_char(OTA_CONTROL, begin, response=True)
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
        window = 8 * chunk
        while sent < len(image):
            st, err, acked = status["s"]
            if st == 4:
                fail("sending")
            if acked != last_ack:
                last_ack, last_ack_t = acked, time.time()
            if sent - acked >= window:
                if time.time() - last_ack_t > 3:
                    st, err, acked = await fresh()
                    if st == 4:
                        fail("sending")
                    last_ack_t = time.time()
                await asyncio.sleep(0.005)
                continue
            n = min(chunk, len(image) - sent)
            await client.write_gatt_char(OTA_DATA, struct.pack("<I", sent) + image[sent:sent + n], response=False)
            sent += n
            if time.time() - last_print > 1:
                rate = acked / max(time.time() - t0, 0.001)
                left = (len(image) - acked) / rate if rate > 0 else 0
                print(f"  {acked * 100 // len(image):3d}%  {rate / 1024:5.1f} KiB/s  about {left:4.0f} s left", flush=True)
                last_print = time.time()
        t1 = time.time()
        while (await fresh())[2] < len(image):
            if status["s"][0] == 4 or time.time() - t1 > 20:
                fail("finishing the transfer")
            await asyncio.sleep(0.2)
        print(f"Sent {len(image)} bytes in {time.time() - t0:.0f} s; verifying...")
        await client.write_gatt_char(OTA_CONTROL, bytes([0x11]), response=True)
        t1 = time.time()
        while True:
            st = (await fresh())[0]
            if st == 3:
                break
            if st == 4 or time.time() - t1 > 60:
                fail("verifying")
            await asyncio.sleep(0.3)
        print("Verified and committed; the badge is restarting.")
    finally:
        try:
            await client.disconnect()
        except Exception:
            pass
    # G8: reconnect, check the new firmware, then confirm it so it is kept
    await asyncio.sleep(6)
    t0 = time.time()
    while True:
        try:
            client = await connect(args)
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
        if args.cmd == "info":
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
                apply_assignment(v, *kv)
            if any(kv[0].lower() == "mode" for kv in pairs):
                s = decode_status(await client.read_gatt_char(STATUS))
                if s and not mode_supported(v[1], s["modes"]):
                    raise SystemExit(f"this badge's firmware has only modes 0-{s['modes'] - 1}: update it first")
            show_settings(await write_settings(client, v))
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
                "unpair every phone and computer (each must pair again)"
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
                                   "info", "ota"])
    p.add_argument("values", nargs="*", help="for set: name=value ...; for mode: a mode name or number")
    p.add_argument("--name", help="badge name or address, when several are in range")
    p.add_argument("--timeout", type=float, default=10.0, help="most seconds to look for the badge (default 10)")
    p.add_argument("--yes", action="store_true", help="do not ask before reset/forget")
    args = p.parse_args()
    if args.cmd == "selftest":
        return selftest()
    if args.cmd == "mode" and len(args.values) != 1:
        p.error("mode takes one value, e.g. `mode rainbow`")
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
