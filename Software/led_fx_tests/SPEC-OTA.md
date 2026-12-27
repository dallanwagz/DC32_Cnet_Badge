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
  active (2026-12-26: so is the same thing started with two pads, SPEC-PADS PF7).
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
- G17 (amends G5) Between DONE and the restart the badge closes its Classic links (SPEC-PAIR K33). The restart comes after the same 1500 ms, whether that worked or not. It is not held back for the link: SPEC-PAIR K35 says why that is not
  needed, and what happens when the link does not close in time.

## Lost links during a transfer (H, G18, G19; 2026-12-22)

What the serial log of 9 transfers shows (builds 8 to 14, one badge, one iPhone next to it):

- H1 Three transfers lost the link with reason 0x08, the supervision timeout: the badge's controller received no valid packet for 6 s. Each time the chunks came steadily,
  then stopped, and the link went down 6 s after the last "received" line. The phone was back within 0 to 1 s.
- H2 Two transfers (received by builds 13 and 14) had a silence of 6 to 7 s between two "received" lines near the start and went on. The first then succeeded, the second dropped later.
  Whether the link or only the data was silent is not in the log.
- H3 The host stack cannot cause 0x08. An app that stops writing, a full queue, missing credits and a lost notification all leave the controllers exchanging empty or refused
  packets, and each of those restarts the timeout. Only the controllers or the radio can.
- H4 Not a long flash operation: the status line came every 0.5 s through all three silences, and with the cache off loop() stands still too. The controller's interrupt runs from
  IRAM (`CONFIG_BTDM_CTRL_HLI`), an erase yields every 10 ms (`CONFIG_SPI_FLASH_YIELD_DURING_ERASE`), and no chunk was left to write.
- H5 Not explained by Classic: page scan takes 11.25 ms (22.5 ms interlaced) of every 1.28 s, and a silence of 6 s is 200 connection events in a row. Two drops happened without a
  Classic link and one with a paused one; no Classic link came or went, and no pairing window was open.
- H6 Open: a fault inside the closed controller library (`libbtdm_app.a`), or the phone's radio. ESP-IDF 4.4.6 lists "Fixed instant setting for BLE LLC procedures with instants on
  ESP32"; the pinned core has 4.4.5. If one side changes the channel map or the timing at another moment than the other, both listen in the wrong place until the timeout, and a
  new link works at once, which fits H1. It is a suspicion: nothing in the log shows such a procedure.
- H7 A tenth transfer (build 14 to 15) stopped at 10100 bytes with the link up; the owner tapped retry 19 s after BEGIN. 5 s after BEGIN the log has "LE link secure ... known phone" without a
  "link down" before it. That is the same link: a second one would have its own number, and events are not kept for 8 minutes. The stack raises it whenever encryption starts, also for a
  key refresh on a running link (`btu_hcif_encryption_key_refresh_cmpl_evt`), and only the phone, as the central, can start that. A phone does so by itself, or because the badge
  refused a request as not encrypted. In that second case the badge also throws away chunks in silence, since a write without response gets no error (`gatts_process_write_req`), which would
  fit: chunks from about second 2, the app's status read 3 s after the last progress, re-encryption at second 5. Not proven; "encrypted" in G19 will tell.
- H8 The errors after the tap were made by the old app, not by the radio. It found RECEIVING from the stopped transfer, its BEGIN was refused (11, G4), it took that state for the answer to BEGIN and sent
  offset 0 to a transfer that stood at 10100: error 5.

- H9 (2026-12-22, build 15) 12 transfers of 12 dropped, all 0x08, with audio connected and stopped; then one of the same image from the same phone went through, at 6.5 KB/s instead of 13 to 20.
  All 15 drops so far follow the bytes sent since BEGIN, not the time: the last "received" lines are number 0, 1, 18, 20, 28, 36, 37, 38, 45 or 54, that is 0, 1 or 2 modulo 9, a period of about 147 KB.
  None of 4000 random sets of 15 drops fits any period from 80 to 500 KB that well, and three of the drops were only found in the log after the period had been seen in the others. The time since BEGIN has no such period.
- H10 Only one thing on the badge has that period: the progress bar lights the next LED every size / 8 = 149 KB (U3). The loss comes from about 3 KB before to 36 KB after such a step, each
  known to +-10 KB, and the blinking LED sends the same kind of frame twice a second all the time. So the step is a suspect without a mechanism; something that counts packets, in the phone or in either
  controller, fits as well (H6). Flash does not: sectors are erased one by one, every 4 KB, at any offset alike.
- H11 Page scan is out for these 12: the library switches it off while audio is connected, and the log says "Classic page scan off". LE advertising (every 500 ms) goes on during a transfer.
  Builds 14 and 15 run the same code (only the version differs), and drops began with build 11, before the Gate (K32) existed. Speed alone does not separate them either: two drops of build 11 ran at 9 to 10 KB/s.
- H12 One drop came 3 s after a chunk, with a timeout of 6 s confirmed 0.5 s after BEGIN. Not explained.
- H13 Trial 4 (2026-12-24, no modem sleep): chunks stopped at 9595 bytes, 0.6 s after BEGIN, with the link up. The badge's packets piled up as "unsent", and later transfers on the same link ran normally with 5 to 6
  still counted. LE delivers in order, so the controller lost these packets or never reported them; they stay lost until the link ends. "encrypted" was 1 throughout, which speaks against the guess in H7.
  The new "LE link secure" fits the app: it gave up, hung up and connected again, iOS had kept the link, and reading SETTINGS encrypts. It is then a result of the stall and not its cause.
- H14 Five of the 18 failures and stalls came within about 2 s of BEGIN. On a new link the parameter update of G15 falls into that time. Not so in trial 4: the link already had the parameters, and then Bluedroid sends
  nothing and only reports success (`L2CA_UpdateBleConnParams`). So the update can be the reason for four of the five at most.
- H15 After a transfer that did not install, the app reads STATUS and SETTINGS on the same link and shows "Reconnecting" until it has them. If a read gets no answer for 8 s it hangs up (reason 0x13) and connects
  again: seen once, 9 s after trial 6, on the link with the lost packets of H13.
- H16 (2026-12-26, build 17, 81 short trials with audio connected) 9 links died: chunks stopped after the 3rd or 4th of a group of 4 (after the 4th the app's window is full, so it was waiting for a status; see H21), nothing more came in, the badge's packets stayed unsent, and 5980 to 6055 ms after the last
  chunk the link was down with 0x08. So the last packet of any kind came within some 50 ms of the last chunk. All 9 fell silent within 4.0 s of BEGIN and 38 KB; none of the other links did in the rest of its 10 s (evenly spread
  losses would do that 3 times in 10000). Plain 2 of 41, early parameters 4 of 20, +9 dBm 3 of 20: no clear difference.
- H17 The parameter update is not needed for it: 11 links of build 17 without a transfer and without any logged update were lost with 0x08, 6 of them without a Classic link, 5 of them within 8 s of encryption. (Their timeout was
  720 ms, H18, so a short fade is not excluded for them.) Nor does an update miss its instant and kill the link there: 6 to 38 KB arrived after each confirmed update.
- H18 The phone's own parameters are 30 ms, latency 0 and 720 ms (seven "status 16" lines show them before the update). G15 therefore changes only the timeout, not the speed.
- H19 The RSSI is noise unless it is strong: in dead links, where nothing is received, it reads -81 to -100, and -107 in a transfer at 12 KB/s, which no receiver could decode. Only values above about -76 come from a packet of the phone.
- H20 Trials 43 to 45 are something else: the link was fine (0 unsent, RSSI -63 to -76, status reads answered). In 44 and 45 the app sent exactly one window (8 chunks, 4040 bytes), then waited 3 s for an acknowledgement and got it by
  reading. So no status notification reached the app; in 43 that began in the middle. Trial 46, 69 s later, was normal. Whether the badge had notifications switched off (it sends none then) or the phone lost them is not in the log.
- H21 (2026-12-26, build 18, 160 trials of 6 s) 68 silences, 67 of them in the group of chunks whose first one began a new flash sector: 67 of 1176 such erases, against 1 of 1495 for an erase on the 2nd to 4th chunk. The run of
  H16: 9 of 693 against 0 of 1148. The first chunk of a group comes just after a status notification (G2). 4 chunks are 2020 bytes, two groups 4040, a sector 4096: the erase falls on a first chunk in sectors 1 to 9 and again
  every 36 sectors, 147.7 KB. That is the period of H9, and all 14 drops of builds 11 to 15 with a "received" line fit. So H10 was wrong about flash, and "within 4 s of BEGIN" (H16) was the position of the erase.
- H22 In every silence of H21 and H16 whose first line came in time, one packet was unsent if the last chunk was the 3rd of its group and two if it was the 4th: the status from just before the erase never left the controller.
  In one trial the phone was heard again after 5 s; the packets stayed lost (H13).
- H23 Not proven: that the erase is the cause (no run without it yet), and how. Either the status is on its way through the controller when the flash cache goes off, or the rest of the group arrives during the erase and finds no
  room. Not explained: sector 2 (0 of 148), and why the same erase killed 1.3 % of the time in one run and 5.7 % in the other.

Rules:

- G21 Trial builds, for finding the cause; never a release. Compiled with -DOTA_TRIALS=<mask>, without it nothing changes. Bits: 1 plain, 2 still lights (one unchanging picture, no LED frames),
  4 no modem sleep, 8 no LE advertising, 16 slow (75 ms pause after each chunk), 32 early parameters, 64 LE power +9 dBm for this link (otherwise the level found at the first transfer, by default +3). Each transfer has one variant, chosen at BEGIN; the variants of the mask take turns, in an order that moves on by one each round.
  loop() prints "[ota] trial <n> begins: <variant>" and "[ota] trial <n> ended: <variant>, complete|stopped after <bytes>/<size>". When a transfer ends, sleep and advertising are as before.
  128 no request: the badge never asks for parameters, the link keeps the phone's (H18). 256 settled: like early parameters, and the data starts only when the link is 10 s old.
  A link's life is logged in trial builds: "[link] <n> +<ms since it came up>: ..." for up (with the phone's parameters), encrypted, asked (with the stack's answer), parameters (each event, also one the phone began), BEGIN, data may flow and
  down (reason, age of the last chunk). Written down where it happens, printed by loop(). In a silence a line says whether the phone has status notifications switched on (H20).
  Early parameters: the badge asks as soon as the link is encrypted, not at BEGIN, and stays in PREPARING until they have been in place for 500 ms, 5 s at most. So no update runs while data flows. If they are
  neither in place nor asked for at BEGIN, it asks then and waits the same way. The "begins" line says "asked for now", "already set" (nothing goes out, H14) or "asked for early", and the power level before and after.
  -DOTA_TRIAL_SECONDS=<n> makes short trials: n seconds after RECEIVING began, and only while chunks arrive (the last one less than 1 s ago), the badge closes the link. The client takes that for a lost link and
  starts over by itself (G18), so every trial begins on a new link. The log has "time over", reason 0x16 and G19's "lost its link"; a real loss has reason 0x08. A silence is never cut.
  The app starts over 3 times, so one tap is 4 trials; built with --dart-define=OTA_RESTARTS=80 it is 81. After each trial one line counts, for each variant, the clean trials (no silence of 1 s, no lost link) and the links lost with 0x08.
  A "no request" trial whose "begins" line says "already set" ran on a link that had the parameters from before; leave it out.
  A trial build verifies as always but never installs: the commit fails with error 6, the badge keeps its firmware and the next transfer can follow. So it is left over USB only.
  Bits for H23, all with the parameters asked for at BEGIN:
  512 erase waits: G22 below. 1024 erased ahead: the first 48 sectors (192 KB) are erased one by one in PREPARING, 10 ms apart, each after the wait of G22, once the parameters have been in place for 500 ms (5 s at most). No erase
  runs while they are written; later sectors are erased as in plain. 2048 always collide: before every erase the badge sends one more status, waits until the controller has it (20 ms at most), then 0, 5, 10 or 20 ms in turn, and erases.
  Around the erases the log has, in every trial build: at the first line of a silence, or at the loss if there was none, the last 40 events as "<name> <ms before the last chunk>/<unsent packets>": chunk (its callback ran; with the cache off that is
  later than its arrival), status (handed to the stack), erase <sector> and done (erase and write finished). At the end of a trial: the erases while data flowed, how many began with unsent packets, and what the waits cost.
- G22 (PROPOSED, not a rule yet: only trial builds with bit 512 do this; amends G14) Before a chunk that makes the badge erase a sector is written, the OTA task waits until none of the badge's LE packets is under way: none in the
  host's queues and none in the controller that the phone has not acknowledged. The wait ends after 300 ms at most; then the erase goes ahead, and the packets that were still under way count as lost (H13) until fewer are, so that one
  lost packet costs one wait and not one per sector. BEGIN forgets them. "Under way" means fewer free places than the most seen: for the controller since the start of the badge, for the host since BEGIN. The host's number has to be
  taken anew: Bluedroid counts a notification that is still queued when its link goes away as queued until the next restart, and every later transfer then waited 300 ms for a packet that did not exist (run of 2026-12-27: exactly one
  wait given up in every such trial from the 5th on, after the restart from the 12th). So a packet that the host already holds at BEGIN is noticed only once a place has become free. A lost link ends the wait. Chunks keep arriving into the queue (16 places, the window is 8). Nothing else changes: verify, commit and rollback as before.
  It becomes a rule if a run shows no losses with it and full transfers confirm that.
- G18 (amends V3, G4, G9) A link lost before the commit does not end the update. The client closes the link, waits 1 s and connects again, at most 5 times with 15 s each, reads
  SETTINGS (encrypts) and INFO, and then:
  1. END was sent, in this transfer or an earlier one. While INFO says that a transfer still runs, ask again every 0.5 s, 30 s at most: VERIFYING, or RECEIVING with END still in the badge's queue. OTA state DONE: the badge is about to restart; go on with G8.
  2. END was sent, INFO has the new build and image state 1: the badge already runs the new image; go on with CONFIRM.
  3. INFO says ERROR: INFO has no error code, so the client reads the OTA status. If the error is not one of the three below, the update ends with it. It is this update's error: BEGIN is sent only after an
     older one was cleared, and an ERROR found before the first BEGIN does not count.
  4. Otherwise the update starts over with BEGIN at offset 0, at most 3 times (4 transfers). After that it ends with a message that says so and that the badge keeps its firmware.
  A lost link is: reported by the phone, a call that fails or takes longer than 8 s, or status IDLE during the transfer. With the link up these count the same, and the client closes the link
  itself: no progress for 10 s (H2 recovered after 7), and the errors that say chunks got lost or late: 5 (offset), 12 (timeout), 14 (overflow). Every other error ends the update as before.
  If the badge reports a running transfer before BEGIN, the client sends ABORT once, which ends an older transfer of the same link (H8) and is refused for another link's (G4). Then it waits up
  to 10 s for the badge to notice the end of the old link, and reports E_BUSY after that.
  Still running after 30 s: the update ends, says that the badge is still busy, and does not say which firmware it keeps.
  Cancel works until END is sent. From then on the badge may commit before the client hears of it, so the app takes the Cancel button away, sends no ABORT and claims nothing: the update runs on to CONFIRM or
  to the badge's own error. If the transfer starts over, Cancel is back; one that was asked for in between stops it there. (An abort that says "may restart into the new firmware" was rejected: the badge would
  run an image nobody confirms and roll back 10 minutes later.) The app shows "Trying again" while it connects and then "The connection was interrupted, so the update started over. This is try 2 of 4."
  On the badge nothing changes: it discards the partial image with the link, and verify, commit, confirm and rollback are as before.
- G20 An update stays with the badge it began with. Every later connection, after a lost link and after the restart, goes to the same device id (iOS and macOS: the identifier of CoreBluetooth; Android and others:
  the address, which is public and fixed). Another badge is never taken instead, whatever its name; if the first one stays away, the update ends. The app connects by id and does not scan.
- G19 Serial diagnostics, printed only by loop(). While RECEIVING without a chunk for 1 s, and every further second: one "[ota] quiet for ..." line, one extra status notification
  (the probe) and one question for the RSSI; the RSSI is also read every 5 s. At the end or the loss of a transfer one summary line. How to read a silence:
  - "encrypted 0" (-1: not known): the badge refuses the phone's requests and drops its chunks (H7).
  - "status reads" goes up: the link lives, and the app is there but its chunks do not arrive or it does not send them.
  - no status reads, and "packets unsent" stays above 0 after the first probe: the probe did not get out, or the stack was not told that it did. With reason 0x08 after it: the link was dead (H6).
  - no status reads, 0 unsent: the phone's radio takes packets, and the app is silent.
  - "stack answered" grows beyond 1 s: the badge's Bluetooth task is stuck. If only the age of the RSSI grows (asked every second in a silence): its controller does not answer.
  - "queue" stays above 0, or "longest flash write" is above 1000 ms: the OTA task or the flash is stuck.

Vectors:

- OV1 Image of 20000 bytes, drops at 12000, 5000 and 19999 bytes: 4 BEGINs, the update succeeds. Four drops: 4 BEGINs, it ends, no commit. On the badge: BEGIN from the new link
  while the old one still owns a transfer is E_BUSY; after the drop the state is IDLE with 0 bytes, and the new BEGIN starts at 0.
- OV2 (END sent, restarts so far, INFO build, image state, OTA state; the update installs build 16): (no,0,15,0,0) and (no,2,15,0,0) start over; (no,3,15,0,0) gives up;
  (yes,0,15,0,0) starts over; (yes,3,15,0,0) gives up; (yes,0,16,0,0) starts over (a reinstall: still the old image); (yes,3,16,1,0) confirms; (yes,3,15,0,3) waits for the
  restart; (no,0,15,0,3) starts over. With OTA state ERROR after END: error 7 fails with 0 or 3 restarts; error 5 starts over with 0 and gives up with 3.
- OV3 The link drops at END: before the commit, 2 BEGINs; after it, seen while the badge verifies, before or after the restart, 1 BEGIN. All four end with CONFIRM.
- OV4 Quiet since t: a line at t+1000 and t+2000, none at t+999, t+1001 and t+1999; a chunk starts the count again; a look at t+6100 after a gap gives one line, not six; the same
  across the wrap of millis().
- OV5 Of the errors 1 to 14 only 5, 12 and 14 start over. Chunk 3 of the first transfer is lost: error 5, a new link, 2 BEGINs, the update succeeds.
- OV6 From some chunk on none arrives, the link stays up and status reads work: "Trying again" 10 to 14 s after the start of the stall, 2 BEGINs, the update succeeds. The same at the last chunk.
- OV7 RECEIVING with 10100 bytes from an older transfer of the same link: ABORT, then BEGIN, and it succeeds at once.
- OV8 The badge ends the transfer with an error at END and the link drops before the client has read it: 3, 6, 7 and 8 end the update with that error after 1 BEGIN; 5, 12 and 14 give 2 BEGINs and success. An error 7
  from before the update does not end it. If the link drops again while the error is read, the client connects again, 5 times at most.
- OV9 Cancel right after END: BEGIN, END, CONFIRM and no ABORT, and the update succeeds; with a bad image it ends with error 7. A drop at END before the commit, then Cancel in the second transfer: ABORT; and Cancel after that one lost its link too, with the badge out of reach: it ends at once.
- OV11 Mask 0x1A1: plain, early, no request, settled; early, no request, settled, plain; no request, settled, plain, early; settled, plain, early, no request; and again. Mask 1 or 0: always plain. Mask 16: always slow.
- OV15 Which sector a chunk of 505 bytes makes the badge erase: at 0: 0; at 505 to 3535: none; at 4040: 1; at 8080: 2; at 40905: 10. One that ends exactly at 4096: 1, and the one at 4096: 1 again (as esp_ota_write does). In sectors 1 to 9 it is
  the 1st chunk of a group of 4, in 10 to 18 the 2nd, in 37 the 1st again.
- OV16 G22 with 10 places in the controller and 9 in the host. All free: go. One packet in either: wait at 0 and 299 ms, give up at 300 ms. After that the same one packet: go at once; two: wait; none, then one: wait. The most
  places seen free count as all: after BEGIN one packet in the controller: wait; 8 places in the host: go, and 7 after that: wait.
- OV17 Mask 0xE01: plain, erase waits, erased ahead, always collide; the next round begins with erase waits. The pauses of "always collide" are 0, 5, 10 and 20 ms in turn.
- OV14 A link that came up at t is too young at t+9999 and old enough at t+10000, also across the wrap of millis().
- OV12 Interval 12 to 24, latency 0 and timeout 600 count as in place. In place since t+100: the wait ends at t+600. Never in place: at t+5000. In place 500 ms before BEGIN: no wait.
- OV13 10 s: no cut at 9999 ms, a cut at 10000 ms if the last chunk is 999 ms old, none if it is 1000 ms old. 0 s: never. All across the wrap of millis().
- OV10 Two badges with the same name, the wrong one heard first after the start; a drop at 3000 bytes: only the first badge gets connections and writes. If it is gone, the update ends and the other one is untouched.
