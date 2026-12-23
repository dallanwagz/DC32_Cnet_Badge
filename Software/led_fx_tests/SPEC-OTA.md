# Firmware updates over BLE from the phone app: specification (F = flash layout and versions, T = transfer
protocol, U = badge firmware, V = app, X = badgectl)

The app carries the matching badge firmware (bundled at build time) and installs it over the existing
encrypted BLE link. The new image goes to the inactive app slot; the badge only switches to it after the whole
image has been received, its SHA-256 matches, and ESP-IDF's image check passes. The new firmware must confirm
itself healthy; if it does not, the bootloader's rollback returns to the previous image. SPEC-BLE.md and
SPEC-IDLE.md stay true unless a rule here overrides them.

## F. Flash layout and versions

- F1 Partition scheme `min_spiffs` (Arduino option `PartitionScheme=min_spiffs`): nvs 0x9000 (unchanged, so
  settings and bonds survive), otadata 0xe000, app0 0x10000 and app1 0x1F0000 of 0x1E0000 bytes each, spiffs
  0x3D0000 (unused), coredump 0x3F0000. Moving to it takes one USB flash (a partition table cannot be changed
  over the air). The firmware must stay below 0x1E0000 bytes.
- F2 `fw_version.h` (generated before each build by `Software/tools/fw_version.sh`, committed default for IDE
  builds) defines `FW_BUILD` (uint32: the number of commits on the current branch, `git rev-list --count HEAD`,
  plus 1 if the working tree is dirty) and `FW_VERSION` (string, at most 31 bytes: `YYYY.MM.DD-<short sha>`
  with `+` appended when dirty). Newer firmware has a larger FW_BUILD.
- F3 The bootloader has CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE. The firmware overrides Arduino's weak
  `verifyRollbackLater()` to return true, so Arduino does not mark a new image valid by itself (U6 does).

## T. Transfer protocol (same BLE service, PROTO_VERSION stays 2)

- T1 New characteristics on service `3be38360-...`:
  - INFO `3be38365-8c57-4f88-8836-1d8f82cade6e` (read, no encryption), 40 bytes:
    `[0] PROTO_VERSION, [1..4] FW_BUILD (uint32 LE), [5] running slot (0 = app0, 1 = app1), [6] image state
    (0 = valid, 1 = pending verify, 2 = unknown), [7] OTA state (T4), [8..39] FW_VERSION, NUL-padded`.
  - OTA_CONTROL `3be38366-...` (write with response, encrypted; notify).
  - OTA_DATA `3be38367-...` (write with response, encrypted).
- T2 OTA_CONTROL writes (first byte = command; little-endian):
  - BEGIN `0x10 size(u32) sha256[32] build(u32)` (41 bytes). Refused (T4 error) when: an OTA is already
    running, audio is playing (connected && playing), size is 0 or > 0x1E0000, or the link is not encrypted.
    Otherwise erases what is needed of the inactive slot (esp_ota_begin with size) and enters RECEIVING.
  - END `0x11` (1 byte): requires received == size; the SHA-256 of the received bytes must equal BEGIN's;
    esp_ota_end must succeed (ESP-IDF image validation); then esp_ota_set_boot_partition(inactive slot), state
    DONE, and the badge restarts 1500 ms later (after the notify has gone out).
  - ABORT `0x12` (1 byte): esp_ota_abort, state IDLE. Disconnecting the link that sent BEGIN does the same.
  - Any other byte, or a wrong length: ignored (state unchanged, error E_BAD_COMMAND notified).
- T3 OTA_DATA writes: `offset(u32) payload[1..508]`. Accepted only in RECEIVING, from the link that sent BEGIN,
  when offset == bytes received so far and offset + payload <= size; the payload is written with
  esp_ota_write and hashed. Anything else is an error: the OTA is aborted (state ERROR). The write response
  is the flow control (the app sends the next chunk only after the response).
- T4 OTA status (notified on OTA_CONTROL after every command, after every 16 KiB received, and on errors;
  also readable): `[0] state (0 IDLE, 1 RECEIVING, 2 VERIFYING, 3 DONE, 4 ERROR), [1] error code, [2..5]
  bytes received (u32)`. Error codes: 0 none, 1 E_BUSY, 2 E_PLAYING, 3 E_SIZE, 4 E_BAD_COMMAND, 5 E_OFFSET,
  6 E_FLASH (an esp_ota_* call failed), 7 E_HASH, 8 E_IMAGE (esp_ota_end rejected the image), 9 E_NOT_ENCRYPTED.
  ERROR returns to IDLE on the next BEGIN.
- T5 The state machine, hashing and message parsing live in `badge_ota.h/.cpp` (pure C++11, host-testable, the
  flash calls behind a small interface the tests fake). SHA-256 on the badge uses mbedtls; the host tests use
  a bundled reference implementation with the FIPS 180-4 vectors ("abc", the empty string, 1,000,000 x 'a').

## U. Badge firmware (DC32_Cnet_Badge.ino)

- U1 The OTA characteristics per T1; INFO's value is set at boot and when the OTA state changes.
- U2 BLE callbacks hand OTA_CONTROL commands to loop() (I14). OTA_DATA writes are the one exception: the
  callback calls the OTA module (esp_ota_write) directly, so the write response is only sent after the chunk
  is in flash (T3 flow control). Nothing else in the callback.
- U3 While RECEIVING or VERIFYING the LEDs show progress: pixels 0..n-1 lit (0, 60, 120) with n = received * 8
  / size, the next pixel blinking; DONE shows all pixels (0, 120, 0) until the restart; ERROR shows all pixels
  (120, 0, 0) for 2 s. This overrides every other picture (it is a new top rule above D5.1).
- U4 Pads and audio are untouched during an OTA, but BEGIN is refused while playing (T2).
- U5 The OTA does not change settings or bonds (nvs is not touched).
- U6 Health check after an update: when the running image is PENDING_VERIFY, it is marked valid
  (esp_ota_mark_app_valid_cancel_rollback) once BLE advertising has started and loop() has run for 30 s; if
  that has not happened within 90 s of boot, the badge calls
  esp_ota_mark_app_invalid_rollback_and_reboot() (back to the previous image). A crash or watchdog reset before
  marking also rolls back (bootloader).

## V. App

- V1 Build: `Software/tools/bundle_firmware.sh` compiles the firmware (pinned toolchain, min_spiffs), and
  writes `badge_app/assets/firmware/badge.bin` plus `badge.json` `{build, version, size, sha256}`; both are
  listed in pubspec.yaml assets. The app reads them at start.
- V2 (now in the Device tab, SPEC-APP.md U2, 2026-12-22) Settings tab, "Badge firmware" section: shows the badge's version (INFO) and the bundled version. When the
  bundled build is newer, an "Update badge firmware" button; otherwise "Reinstall firmware" under an advanced
  expander. Both confirm first ("Keep the phone near the badge and the badge powered; music must be stopped;
  about 2 minutes").
- V3 The update screen: BEGIN, then OTA_DATA chunks of (MTU - 3 - 4) bytes, at most 508, each awaited; a
  progress bar from the acknowledged bytes; Cancel sends ABORT. On DONE it says the badge is restarting, waits
  for it to come back (reconnect, read INFO) and reports the new version. E_PLAYING shows "Stop the music on
  the badge first". Other errors show the code's meaning and offer Retry.
- V4 Tests with FakeBadgeLink: a fake OTA target that hashes received chunks and checks offsets; a full update
  succeeds; an offset gap aborts; E_PLAYING shows its message; Cancel sends ABORT.

## X. badgectl

- X1 `badgectl.py info` prints INFO. `badgectl.py ota FILE.bin` performs T2/T3 with progress, then waits for the
  badge to return and prints the new INFO. Refuses files larger than 0x1E0000.

## Amendments after review (G1..G12; GPT-6 review, 2026-12-22; these override anything above that disagrees)

- G1 Trust model: this unsigned design trusts every bonded updater. SHA-256 and ESP-IDF image validation catch
  corruption and malformed images, not a malicious updater (Just Works pairing has no MITM protection). Signed
  firmware would be a separate design. INFO is public and holds no credentials, bond data or unique IDs.
- G2 Flow control (replaces U2 and T3's last sentence): Arduino-ESP32 2.0.12 sends the write response before
  onWrite() runs, so write responses are not acknowledgements. OTA_DATA uses write without response. All OTA
  work (begin/erase, write, hash, end, set boot partition) runs in one dedicated OTA task; GATT callbacks only
  copy requests (with the link's conn_id and a per-connection generation number) into a bounded queue of 16
  chunks and return. The badge reports `acked` = bytes written and hashed (T4 status, notified after every 4
  chunks written and on every state change). The client keeps at most 8 chunks unacknowledged (sent - acked <=
  8 chunks); a queue overflow aborts with E_OVERFLOW (14). No flash call or blocking wait in a BLE callback or
  portMUX section.
- G3 States (replaces T4's list): 0 IDLE, 1 RECEIVING, 2 VERIFYING, 3 DONE, 4 ERROR, 5 PREPARING. BEGIN, once
  admitted, enters PREPARING; the task runs esp_ota_begin(target, size) (erases the rounded-up size) and enters
  RECEIVING on success. The client waits for RECEIVING (timeout 60 s) before sending DATA. Status is notified on
  every transition and is readable (a fresh 6-byte snapshot, never the last command). Errors add E_NOT_READY
  10, E_STATE 11, E_TIMEOUT 12, E_NOT_BONDED 13, E_OVERFLOW 14; only ESP_ERR_OTA_VALIDATE_FAILED maps to E_IMAGE,
  other esp_ota failures to E_FLASH. A RECEIVING session with no accepted owner traffic for 60 s aborts
  (E_TIMEOUT). ERROR keeps its code until the owner's ABORT or an admitted BEGIN.
- G4 Ownership: the owner is the link (conn_id + generation) that sent the admitted BEGIN. Only the owner may
  send DATA, END, ABORT; others get E_BUSY without affecting the owner's transfer. Owner DATA needs RECEIVING,
  payload 1..508, offset == received and payload <= size - received; otherwise the transfer aborts with
  E_OFFSET/E_SIZE. No resume across disconnects or resets: retry starts at offset 0.
- G5 Commit point (replaces END/ABORT): END needs the owner, RECEIVING and received == size. VERIFYING: transfer
  hash == BEGIN's SHA-256, esp_ota_end succeeds, then the stored target bytes are re-read and hashed, and must
  match too; only then esp_ota_set_boot_partition. That call is the commit: DONE, then restart 1500 ms later
  whatever happens to notifications, links or ABORT; further commands get E_STATE until the restart. Before
  the commit, owner disconnect or ABORT cancels without changing the boot selection. ABORT in IDLE is an OK
  no-op. esp_ota_abort only on a live handle (esp_ota_end consumes it even on failure).
- G6 Audio: BEGIN is refused while the A2DP stream is started or AVRCP reports playing (E_PLAYING). During
  PREPARING/RECEIVING/VERIFYING the Play pad does not start playback; if audio starts anyway before the commit,
  the transfer aborts with E_PLAYING. Settings saves are deferred and FORGET_BONDS is refused while an OTA is
  active.
- G7 Baseline: the USB-installed firmware boots with otadata from boot_app0.bin (image state not VALID). When the
  running image's state is anything but VALID or PENDING_VERIFY (a USB install), it marks itself valid once
  local readiness (G8) is reached. BEGIN requires esp_ota_get_state_partition(running) == VALID (else
  E_NOT_READY, nothing erased) and a target partition different from the running one.
- G8 Health check (replaces U6): local readiness = BLE service and characteristics created, the advertising
  start completion event reported success (retries allowed, no reboot), and loop() ran 30 s in a row with its
  heartbeat. A PENDING_VERIFY image is marked valid only after local readiness AND an encrypted OTA_CONTROL
  CONFIRM `0x13` from a bonded link, which the updater sends after reconnecting, discovering the OTA
  characteristics, reading SETTINGS and INFO (whose build must be the expected one). No local readiness within
  90 s of boot, or no CONFIRM within 10 minutes of boot: esp_ota_mark_app_invalid_rollback_and_reboot(). The
  task watchdog covers loop(). Every rollback/validity call's result is checked; if rollback fails, INFO shows
  it and OTA stays available. The app reports success only when INFO says VALID with the expected build.
- G9 Chunks: plain Write Requests and Write Commands only (no prepared/long writes for OTA attributes). Needs ATT
  MTU >= 44 for BEGIN. DATA payload <= min(508, MTU - 7). Retry after an unclear failure means disconnect and
  start again; never blind-resend a chunk. The confirm dialog says "Keep the phone near the powered badge and
  the app open; stop music. Updating may take several minutes." and the screen shows throughput and time left.
- G10 GATT cache: adding characteristics changes the GATT table. The firmware enables the Service Changed
  characteristic (Bluedroid sends it to bonded clients). If an iPhone that cached the old table still cannot
  find the OTA characteristics after reconnecting, the app explains: Settings > Bluetooth > FONY BITMAN > Forget
  This Device, hold Play on the badge for 3 s, connect again. OTA is offered only once discovery finds them.
  This must be checked on the real iPhone after the first OTA-capable USB install.
- G11 Versions (replaces F2's build number): FW_BUILD is an explicitly assigned, increasing release number kept in
  fw_version.h (bumped by the bundle script for each bundled release); FW_VERSION is `<FW_BUILD>-<short sha>`
  (+ `-dirty`). The badge allows reinstalls and downgrades; the app offers upgrades normally and equal/lower
  builds only behind an advanced, confirmed option. BEGIN's build is checked against the bundled manifest by the
  client; the badge reports its own build in INFO after the restart (G8 compares it).
- G12 Status read/notify: OTA_CONTROL has READ, WRITE and NOTIFY with encrypted permissions and CCCD; notifies go
  to the owner. INFO maps ESP_OTA_IMG_VALID -> 0, PENDING_VERIFY -> 1, anything else -> 2, refreshed after
  validation. Progress blink: 1000 ms period, on the first 500 ms; brightness (C2) applies. Release checks on the
  hardware: power cut during erase, write and pending verify; a candidate that never advertises or never sends
  CONFIRM (rolls back); BEGIN while pending (E_NOT_READY); a second phone during an update (E_BUSY); music
  started mid-update (E_PLAYING); the cached-iPhone first install; and both a USB/RTS reset and esp_restart().

## Amendment after the first hardware test (G13, 2026-12-22)

- G13 (amends G2/G12) The chunk that completes the image always triggers a status notification, even when it does
  not complete a group of 4. Reads of OTA_CONTROL return the status as of the last processed request, not only as of
  the last notification. Found on the badge: the last partial group never notified, reads returned the stale count,
  and the app timed out at 96% without sending END.
- G14 (amends G3) esp_ota_begin uses OTA_WITH_SEQUENTIAL_WRITES: each sector is erased just before it is written,
  so PREPARING is short and no single flash operation blocks Bluetooth for seconds. Found on the badge: erasing
  the whole 1.16 MB slot up front took about 3 s, and the iPhone dropped the link during it.
- G15 When a transfer starts, the badge asks the owner's link for a 15-30 ms connection interval, latency 0 and a
  6 s supervision timeout (Apple's accessory limits), and logs the result. Found on the badge: one of three full
  transfers lost its link at about 88%; flash writes can briefly stall Bluetooth, and the default iOS supervision
  timeout left too little margin.
- G16 (amends G3, G6) While the badge calls a phone over Classic (SPEC-PAIR K32), an admitted BEGIN stays in PREPARING: esp_ota_begin runs
  when the call has ended, or 16 s after BEGIN at the latest. An unanswered call takes about 5 s; both clients wait 60 s for RECEIVING. ABORT, a
  dropped link and starting audio end the update as always. Admission (BEGIN to PREPARING) happens under the lock that loop() holds while it
  begins a call. Vectors: held at +0 and at +15999 ms, no flash call; released, or +16000 ms: begin, RECEIVING; held in RECEIVING: no effect.
- G17 (amends G5) Between DONE and the restart the badge closes its Classic links (SPEC-PAIR K33). The restart comes after the same 1500 ms, whether that worked or not.
