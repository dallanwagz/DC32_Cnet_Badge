# One-step audio pairing: specification (K = rules, KV = test vectors)

2026-12-22. Pairing in the app makes a Bluetooth LE bond. Music needs a second one, Classic Bluetooth (BR/EDR, A2DP),
which until now only the phone's Bluetooth settings could make. Cross-transport key derivation (CTKD) makes the Classic
key out of the LE pairing, so one pairing can serve both. **The first runs on hardware (2026-12-22) are at the end**: the key is derived, the
iPhone has not yet connected the sound with it. It must be harmless when it does nothing. Amends SPEC-BLE.md (I11, I18), SPEC-PLAYER.md (N1, N3, N4) and SPEC-APP.md
(AC1, AC4, AC5). Facts about the stack below were read in the ESP-IDF v4.4.5 source that Arduino core 2.0.12 is built from.

## Stack facts the rules rest on

- F1 CTKD is compiled in. Bluedroid derives the Classic key only when LE Secure Connections is used, both sides offered the
  link-key bit in both key distributions, and the phone sent a public identity address (or connects from a public one).
- F2 It derives after the pairing request was granted, the link is encrypted and the keys were exchanged. A refused
  pairing derives nothing.
- F3 **A derived key replaces any Classic key stored for the identity address the peer claims, without a check**
  (`btm_sec_link_key_notification`; the class of flaw known as BLURtooth, CVE-2020-15802).
- F4 **When the derivation fails, the whole LE pairing fails** (`smp_derive_link_key_from_long_term_key`).
- F5 The public API can only take bits out of the key distribution until the next restart (`&=`). What a pairing offers is read
  from the global `bte_appl_cfg` for every pairing, after the security request was answered.
- F6 Classic pairing itself is not behind the 60 s window: Bluedroid confirms Just Works by itself, and the badge is discoverable and
  connectable whenever no audio is connected. That is how "choose FONY BITMAN in Settings" works. This was so before.

## Security

- K1 The 60 s window still decides who may pair over LE (I11). Nothing here opens it, lengthens it or answers for it.
- K2 The badge offers the link-key bit for a pairing only when all of this holds as it grants the request: the window is open,
  the feature is usable (K4), **no Classic bond is stored for any device**, no Classic link of any kind is up, no A2DP connection is up or being made,
  and no pairing has failed since this window was opened (K3). Otherwise it offers the same keys as before (ENC and ID), the pairing works as before, and nothing
  is derived. The peer's identity is only known after the offer, so the rule is about all Classic bonds: with none stored,
  there is none to replace (F3).
  *Cost:* a second phone, or a badge that remembers an old Classic phone, uses the manual way. "Forget all phones"
  starts afresh (K6). *Rejected:* putting the old key back afterwards (wrong for a phone that really paired again), deleting
  the bond afterwards (the old key is lost all the same), changing the SDK.
- K3 One failed pairing withdraws the offer until the window is opened again by holding Play. A phone for which the derivation fails (F4)
  therefore pairs at the second try, as it did before; it may have to forget the badge first, because it can believe the first try worked.
  That needs a phone that offers the link-key bit without a public identity address, which contradicts what the bit is for.
- K4 The offer is made by writing the two key bytes of `bte_appl_cfg`. Before the first security call the firmware compares the
  whole struct with what the pinned SDK starts with. If it differs, it never writes, asks for ENC and ID through the public API, and the
  feature is off: no capability bit, "[pair] one-step pairing off" in the log.
- K5 Between an offer and the end of that pairing (done, failed, link lost, or 35 s) the badge does not answer Classic pages or inquiries, so no
  Classic pairing (F6) can store a key that the derivation would then replace. What is left is a page answered in the very instant of the
  grant; a known phone that comes back meanwhile does not end this, and a second request during it gets no audio key; the badge logs a Classic key that was stored in between. Changing the Classic scan mode does not touch LE advertising in this SDK.
- K6 "Forget all phones" (0x02) also removes every Classic bond, ends the audio connection and clears the address the A2DP library
  reconnects to. Otherwise a derived key would outlive the bond it came from. Phones paired in Settings must pair again.
  Order: stop advertising and Classic scans, end audio and every link, and wait until they are down (8 s at most, asked again every second)
  and 0.3 s more; remove the LE bonds; then the Classic ones; then look. With a bond or link left it starts over, three rounds in all.
  Until the end nobody may connect or pair. The reasons: Bluedroid deletes the bond of a connected phone only after its link is down, and it
  keeps one record for the LE and the Classic bond of one phone.
- K7 LE keys can also arrive without a grant: Bluedroid accepts key derivation in the other direction, from a Classic pairing with Secure
  Connections, and never asks the window. This was so before and is not changed here; the badge logs it.

- K23 Nothing that can wait for another task runs inside a critical section: no printing, no queue. A `Serial.printf` there crashed the badge in
  the middle of a forget and left the phone's LE bond in flash.
- K24 The start of a forget is noted in flash and the note is removed when no bond is left. A badge that restarts in between goes on with it
  before it advertises, at three starts at most. *Cost:* after a forget that failed, a phone paired since then is forgotten at the next start.

## Protocol

- K8 New characteristic AUDIO_LINK `3be3836b-8c57-4f88-8836-1d8f82cade6e`: read and notify, encrypted (value and CCCD), one value per connection:
  `[0] version = 1, [1] key, [2] audio, [3] page, [4] page result, [5] seconds until the next page is allowed`.
  Later layouts only append; a decoder rejects fewer than 6 bytes or version 0, ignores extra bytes, and reads an unknown value as 0.
  - key, about this phone: 0 unknown (no public identity address known), 1 no Classic key stored, 2 a Classic key is stored.
  - audio: 0 none, 1 connecting, 2 connected to this phone, 3 connected, but not to this phone as far as the badge can tell.
  - page, the badge calling this phone (K10): 0 none, 1 calling, 2 connected, 3 failed or refused; another phone's page shows as 0.
  - page result, with page 3: 0 none, 1 no public address, 2 audio is already connected or connecting, 3 too soon, 4 firmware update running,
    5 no answer or refused by the phone, 6 no Classic key for this phone.
- K9 Capability bits (N3): 8 AUDIO_LINK exists and one-step pairing is usable, 9 the page command. `0x3FF` in this firmware, `0xFF` with K4's feature
  off (then AUDIO_LINK still answers). A client also checks that the characteristic is there, because phones keep an old service table (G10).
- K10 COMMAND `27`, one byte: the badge pages the phone that wrote it, once, to start the audio connection. **Only on this command, never by
  itself.** Checked in this order: update running (4), audio connected or connecting (2), no public identity address (1), no Classic key (6), less than
  30 s since the last page of any phone (3). A page that has not led to a connection in 15 s has failed (5), as has one that
  ends in "disconnected". A refusal does not restart the 30 s.
- K11 AUDIO_LINK notifies on every change except of byte 5 alone.

## Firmware

- K12 When an LE pairing completes and no audio is connected or being connected, the badge makes itself connectable and discoverable on
  Classic again, so the phone can page it.
- K13 Advertising says what is true: the flag "BR/EDR not supported" is no longer set (flags 0x02, before 0x06). A phone that is told the badge has no
  Classic side has no reason to page it. This is a visible change for every phone, also those that never use the rest; Android then lists the badge as a dual-mode device.
  Everything else in the advertisement stays.
- K14 Log lines, prefix `[pair]`, on the debug serial: feature on or off; request granted (with or without the audio key, and why not) or refused; each key type received;
  identity address and type; LE pairing done or failed with its reason; Classic key stored, derived or paired; Classic links and authentication;
  Classic page scan and discoverable on or off, as the stack last set them; the result of each LE bond removal; the reset reason at start (`[boot]`);
  A2DP state with the address and who started it (`badge page`, `badge reconnect`, `phone`); page started, refused, failed; bonds removed. Addresses are printed, never keys.
- K15 Callbacks only hand over (I14); decisions, bond lookups and pages run in loop(). The exception is the grant: it is answered in the callback, so
  it uses values loop() prepared, plus the count of Classic bonds, read there.

## App

- K16 (AC1, AC5) With bit 8 the sound step and the Live prompt first try by themselves, once, right after a pairing the person made in the app. The wait is
  shown ("Connecting sound…") for at most 12 s; STATUS audio ends it with success (AC3). Then the instructions of AC1/AC4 appear, unchanged.
  With key 0 or 1 on an iPhone there is no wait: nothing could come of it. Should AUDIO_LINK then say key 2 while there is no audio, the one try
  by itself is made at that moment, unless the person skipped the step or tried something else.
- K17 It does not try by itself on later connections: that would pull the sound from headphones in use. The Live prompt then has a
  "Connect sound" button, which tries the same way; after a failed try the instructions show, with "Try again".
- K18 iPhone: the connection that pairs is already made with `CBConnectPeripheralOptionEnableTransportBridgingKey`: every connection from the
  Connect screen to a badge that is new to the app, or that the person chose. flutter_reactive_ble cannot pass connect options, so its iOS half is vendored with
  that one change (`badge_app/third_party`). Connections to the remembered badge do not carry it (K17). *Cost:* an iPhone that still has a Classic key
  for a badge the app does not remember may connect its sound as soon as the Connect screen looks at it.
  As a second chance, and for "Connect sound", the app asks iOS through its own `CBCentralManager`, with `CBConnectPeripheralOptionEnableTransportBridgingKey`, for the badge that is already
  connected. That connection is given back when audio is there, when the app lets the badge go (SR12), before a firmware update, on forget, and when the prompt goes.
- K19 Android: with key 2 the phone is given 6 s to connect by itself. After that, or at once without a key, only a tap goes on, because system
  questions follow (SR8): on API 37+ associate through the Companion Device Manager (needed for `connect()`), `createBond(TRANSPORT_BREDR)` if there is no
  Classic key, `connect()`. Before API 37 `createBond()`; if the phone refuses because LE is bonded already, the instructions show at once, without an association
  that would gain nothing.
- K20 With bit 9, key 2 and a failed try, a quiet button "Let the badge call this phone" sends 27. A tap, never automatic. Its failure is said in one line.
- K21 Without bit 8 everything is as before.
- K22 Losing the link, leaving the app or skipping ends a try. A late answer of an ended try changes nothing.

## Vectors

- KV1 key mask: offered 0x0B, not offered 0x03.
- KV2 offer (usable, window open, bonds 0, audio idle, no failure) = yes; each one changed alone = no.
- KV3 AUDIO_LINK {key 2, audio none, no page, wait 0} = `01 02 00 00 00 00`.
- KV4 {key 2, audio 1, page calling, wait 30} = `01 02 01 01 00 1E`.
- KV5 {key 1, page failed, result 6, wait 0} = `01 01 00 03 06 00`.
- KV6 decode `01 02 00 03 05 0F AA` = key 2, page failed, no answer, 15 s; `01 09 09 09 09 00` = all 0; `00 02 00 00 00 00` and 5 bytes are rejected.
- KV7 PLAYER of this firmware, timer off = `01 FF 03 00 00 00 00 00 00 00`.
- KV8 command `27` is accepted, `27 00` is not.
- KV9 page at t: a second at t+29999 is refused (3), at t+30000 allowed; no connection by t+15000 = failed (5). Both also across the wrap of the clock.
- KV10 forget with 2 LE and 4 Classic bonds and links that close after 0.4 s: close, LE, Classic, once each and in that order, done within 1.5 s.
- KV11 a link that needs 6 s is waited for and asked again; one that never closes: gave up within 40 s, the bonds removed all the same.
- KV12 a bond that stays, or a count that cannot be read: three rounds, then "failed", never "done"; the other kind is still removed.
- KV13 a link that appears between the removal and the look starts another round.

## Review (2026-12-22, Gemma 4 31B through `harness`; GPT-6 was out of credit and Gemini out of quota)

- KA1 Taken: logging the race of K5 was no protection. K5 now keeps Classic closed during an offered pairing, and K2 asks for no Classic link.
- KA2 Taken: values shared between tasks are atomic or copied under a lock (K15).
- KA3 Not taken, checked against the sources: "API 37 and `createBond(int)` do not exist" (both are in the SDK's android.jar, android-37.1);
  "a failed derivation does not fail the pairing" (it does, `smp_act.c`, F4); "the transport bridging option is not public" (Apple documents it).
- KA4 Not taken: a countdown for byte 5. The app only needs to know that a page was refused.
- KA5 The finished code went through the same reviewer. Nothing in it held against the sources; the author's own reading found that an offer was
  not tied to its phone (K5, the known phone that comes back).

## Hardware runs (2026-12-22, firmware 9-42757f5, iPhone 17 Pro Max, iOS 27)

- KH1 Forget: the four Classic bonds and one of two LE bonds went; the badge crashed as the iPhone's link went down (`LoadProhibited`, the serial print
  inside the lock of `onDisconnect`, older than this feature), so the iPhone's LE bond stayed. Hence K23, K24 and the order in K6.
- KH2 Pairing: the audio key was derived and stored for the iPhone's public identity address. No Classic link followed, so the iPhone never called.
  The option was then only on a second connection, made after pairing. Hence K18 and the later try in K16. Whether that is enough is not known yet.
- KH3 The fix was reviewed by GPT-6 through `harness`. Taken: Classic could be opened by one task in the instant another closed it (K5); the
  badge now looks again after opening.
