# One-step audio pairing: specification (K = rules, KV = test vectors)

2026-12-22. Pairing in the app makes a Bluetooth LE bond. Music needs a second one, Classic Bluetooth (BR/EDR, A2DP),
which until now only the phone's Bluetooth settings could make. Cross-transport key derivation (CTKD) makes the Classic
key out of the LE pairing, so one pairing can serve both. **The runs on hardware (2026-12-22) are at the end**: on an iPhone the sound
comes one second after pairing. It must be harmless when it does nothing. Amends SPEC-BLE.md (I11, I18), SPEC-PLAYER.md (N1, N3, N4) and SPEC-APP.md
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
- F7 ESP32-A2DP 1.7.4 calls the last phone by itself only after `start(name, true)` or `set_auto_reconnect(true)`. This sketch uses `start(name)`, so it
  is off: nothing is called, and the last phone is not even recorded (`handle_connection_state` stores it only when it is on). Switched on, it calls
  up to 1000 times without a pause, also after a lost link, and asks nobody about updates or pairings.
- F8 A derived Classic key is stored and loaded at start exactly like a paired one (`btc_dm_auth_cmpl_evt`, `btc_in_fetch_bonded_devices`), so the badge can
  call with it.
- F9 One call takes 5.12 s when nobody answers (page timeout 8192 slots). While the badge calls, it cannot be called.
- F10 When the called phone says it has no key any more, Bluedroid drops the stored one and pairs again by itself, once, on the same link (`btm_sec_auth_complete`). If that
  fails with an authentication error, the bond is deleted.
- F11 A phone does not notice that the badge restarted. It keeps the Classic link until its supervision timeout (20 s by default) and refuses a call meanwhile with "connection already exists" (HCI 0x0B, logged as
  0x10b). L2CAP takes that for two calls that crossed: it keeps the channel, goes back to "connecting" and waits for the phone's call until its own link timer of 60 s ends
  (`l2c_csm_closed`, `l2c_link_hci_conn_comp`, `L2CAP_LINK_CONNECT_TOUT`). Only then is "disconnected" reported. Meanwhile a new `esp_a2d_connect` is ignored and a disconnect is not handled
  (`btc_av_state_opening_handler`). `BTA_AvClose` would free the memory of the service search that still runs. So nothing public shortens these 60 s.
- F12 This SDK never reports the end of a Classic link (`ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT`): `btm_acl_disconnected` first lets L2CAP remove the link's record and then looks for that record to report it. The
  serial log of builds 8 to 15 has not one "Classic link down". So the badge counted links up and never down.

- F13 Bluedroid files an LE bond under the random address the phone had when it paired, not under its identity. The same phone pairing again under another address makes a second bond in flash; nothing
  removes the first. The list is newest first, and at the start each bond is written over the one before when its address resolves with the same identity key (`btm_find_dev`, `BTM_SecAddBleDevice`,
  `BTM_SecAddBleKey`). An iPhone keeps its identity key, so **after a restart the oldest bond's keys count**. The phone uses the newest ones, and the link ends with 0x3D (MIC failure).
- F14 The stack keeps one record in memory for the LE and the Classic keys of a phone and always deletes it whole (`btm_sec_free_dev`): after a failed Classic authentication, after a failed or refused LE
  pairing, and when either bond is removed. After a failed Classic authentication the LE bond stays in flash, but the badge cannot encrypt with that phone any more until it restarts. After a failed LE
  pairing the LE bond is deleted from flash too (`btc_dm_ble_auth_cmpl_evt`), but the Classic one stays: a phone that forgot the badge and is refused once leaves a Classic bond without an LE one.
  Removing a superseded LE bond with `esp_ble_remove_bond_device` would delete the new keys from memory, because the old address resolves to the new record.
- F15 LE pairing failures are reported as 0x4D plus the SMP reason (`BTA_DM_AUTH_CONVERT_SMP_CODE`). 0x55 is 8, "unspecified reason"; 0x56 is 9, which is how the badge's own refusal shows; 0x63 is the badge's own
  limit of 30 s without an answer. Without a cancel, which this firmware never asks for, the badge makes an 8 itself only when a calculation or the derivation (F4) fails, and those do not wait.
- F16 HCI 0x04, logged as 0x104, is a page timeout: the phone did not answer the call at all. Keys are not looked at before that.

## Security

- K1 The 60 s window still decides who may pair over LE (I11). Nothing here opens it, lengthens it or answers for it.
- K2 The badge offers the link-key bit for a pairing only when all of this holds as it grants the request: the window is open,
  the feature is usable (K4), **no Classic bond is stored for any device**, no Classic link of any kind is up, no A2DP connection is up or being made,
  and K3 has not withdrawn the offer. The one exception to "no Classic bond" is K38. Otherwise it offers the same keys as before (ENC and ID), the pairing works as before, and nothing
  is derived. The peer's identity is only known after the offer, so the rule is about all Classic bonds: with none stored,
  there is none to replace (F3).
  *Cost:* a second phone, or a badge that remembers an old Classic phone, uses the manual way. "Forget all phones"
  starts afresh (K6). *Rejected:* putting the old key back afterwards (wrong for a phone that really paired again), deleting
  the bond afterwards (the old key is lost all the same), changing the SDK.
- K3 (amended by K39) A failed pairing in which keys had been exchanged withdraws the offer until the window is opened again by holding Play. A phone for which the derivation fails (F4)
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

### A phone that forgot the badge (2026-12-24, KH12)

A phone that forgot the badge must be able to pair again, with the audio key, while the window is open: without USB and without a working encrypted link.

- K36 One phone, one LE bond. After a pairing has completed in the window, the older LE bonds with the same identity address go; the one just made stays, also when it was made at an older bond's address. At the start, before anybody
  can connect, the newest of several stays, and the LE keys are loaded again. Removed from flash only (F14), and only the LE part. The look at the running pairing, the choice and the removal happen under the lock of the
  stack's bond store: a pairing that ended before is known by then, one that is running puts the removal off, and a later one can store nothing before it is done.
- K38 Exception to K2: the audio key is also offered when the only Classic bond **can be that of the phone that asks**, and only a pairing that completes replaces that bond (F3: the key is derived last). Nothing is removed first.
  "Can be" means that exactly one LE link is not encrypted yet, and either its address is that of an LE bond of the Classic bond's phone or resolves with its identity key, or that phone has no LE bond here at all. The second is what a
  refused or failed request leaves behind (F14), and then nobody can tell who asks. So in that state another phone gets the audio key too; its own key is added, and the old bond stays.
  *What is left:* who completes a pairing while the owner holds the window open can claim the identity address of the stored phone and so replace its Classic key (F3). K1 is the protection against that.
- K39 Changes K3: a pairing that failed before any key was exchanged, for example because nobody answered the phone's question, says nothing about the derivation. The first such failure keeps the offer.
  Two in a row withdraw it, also in a window opened later (each takes about 26 s, so the 60 s are over by then): the next pairing goes without the audio key. When that one is over, or any pairing works, the count starts again.
  So a phone that cannot pair with the offer still gets in, and one that can is not locked out of it.
- K40 After a failed Classic authentication the LE keys are loaded from flash again (F14), as soon as no link is up. Otherwise the phone's LE link fails until the badge restarts. The load can overlap a phone that connects:
  see K43.
- K41 *Known limits.* What K38 leaves open: while the window is open, a device that claims the identity of the stored phone can replace its Classic key. The stack deletes a known phone's LE bond after a failed or refused request (F14), also when somebody only uses its address, and a Classic bond after a failed Classic authentication (F10). Both were so before
  and are left as they are. A Classic bond that is out of date and was not replaced by K38 stays: one call with it fails, the stack removes it (F10), and K40 keeps the LE side alive.
  *Proposal, not built:* keep a copy of the LE bond and put it back after a request that failed or was refused.
- K43 K36 and K40 wait while an update or "Forget all phones" runs (also one that goes on after a restart), while a pairing runs and while any LE link is up. They run in loop() under the OTA Gate (K32). No link is closed for them.
  For K36 that is exclusive. For the load of K40 it is not: loop() looks for links and pairings first, and a phone can connect between that look and the load, or during it. For a phone that is known and has not paired anew, the same keys are
  loaded, so nothing changes. *Worst case:* a phone pairs anew during the load, and the badge has that phone's older keys in memory, so its encryption can fail until the load is repeated. When the load call returns, loop() looks
  again, and if there is a link or a pairing by then, it loads once more when all is quiet. That repairs it, because flash has the new keys. The second look does not show that the load is complete: the call only queues messages
  for the stack's thread, and a phone whose connection is reported after that look causes no repeat.
  *Proposal, not built:* post a marker to the stack's thread after the load, and look again only when it has run. The load itself should not move to that thread: it can queue up to 105 messages (15 bonds) and the queue takes 100, so the
  thread could wait for itself.
- K44 Whether a pairing runs, whether it was offered the key, and the table of links change under one lock, and loop() decides from one look at all of them. A result counts for the running pairing only if it comes from the address that
  asked, whether or not other addresses have a link: the stack uses one address for the request and for its result (`pairing_bda`).
- K45 (2026-12-26) "Forget all phones" can also be started on the badge itself: Rwd and Mute held together for 10 s (SPEC-PADS PF). It is K6 and K24 unchanged: the note in flash first, then the links, then the bonds. Both ways check for an
  update and start under the OTA Gate (K32). It is meant for a phone that cannot get an encrypted link, which 0x02 needs.
- K47 (TEST CORE ONLY: applies when the firmware is built with ESP-IDF 4.4.7 or later, core 2.0.17. Releases use 2.0.12, where nothing changes.) The stack handles bonds differently there. Read in its source:
  it removes the older LE bonds of a phone itself, at the start and just before it stores a new pairing, but only in flash; it moves the entry of a known phone to the front when that phone connects, so the list is no longer
  "newest first" but "last connected first"; and the function that loads the LE keys (K36, K40) is gone. Hence:
  1. **The place in the list removes nothing.** K36 removes a bond only when a later pairing of the same phone was seen to complete since the start. Of two bonds without such a pairing both stay.
  2. The LE keys are loaded entry by entry, under the lock of the bond store: every entry with an address for a name and a device type that includes LE. Classic keys are not loaded again.
  3. They are loaded after every LE pairing that completed, also when K36 removed nothing. K43 applies: only when no LE link is up and no update runs.
  *Limit:* the stack's own clean-up at the start goes by the place in the list. It finds something only when two bonds of one phone are left over from 2.0.12, and then the list is still in the order of 2.0.12.

## Protocol

- K8 New characteristic AUDIO_LINK `3be3836b-8c57-4f88-8836-1d8f82cade6e`: read and notify, encrypted (value and CCCD), one value per connection:
  `[0] version = 1, [1] key, [2] audio, [3] page, [4] page result, [5] seconds until the next page is allowed, [6] reconnecting`.
  Byte 6 came with K25; firmware before it sends 6 bytes.
  Later layouts only append; a decoder rejects fewer than 6 bytes or version 0, ignores extra bytes, and reads an unknown value as 0.
  - key, about this phone: 0 unknown (no public identity address known), 1 no Classic key stored, 2 a Classic key is stored.
  - audio: 0 none, 1 connecting, 2 connected to this phone, 3 connected, but not to this phone as far as the badge can tell.
  - page, the badge calling this phone (K10): 0 none, 1 calling, 2 connected, 3 failed or refused; another phone's page shows as 0.
  - page result, with page 3: 0 none, 1 no public address, 2 audio is already connected or connecting, 3 too soon, 4 firmware update running,
    5 no answer or refused by the phone, 6 no Classic key for this phone.
  - reconnecting: 1 while the badge calls this phone by itself or will do so again soon (K25), else 0. For another phone it is 0.
- K9 Capability bits (N3): 8 AUDIO_LINK exists and one-step pairing is usable, 9 the page command. `0x3FF` in this firmware, `0xFF` with K4's feature
  off (then AUDIO_LINK still answers). A client also checks that the characteristic is there, because phones keep an old service table (G10).
- K10 COMMAND `27`, one byte: the badge pages the phone that wrote it, once, to start the audio connection. The badge calls by
  itself only as K25 says. Checked in this order: update running (4), audio connected or connecting (2), no public identity address (1), no Classic key (6), less than
  30 s since the last page of any phone (3). A page that has not led to a connection in 15 s has failed (5), as has one that
  ends in "disconnected". A refusal does not restart the 30 s. Calls of K25 do not count for the 30 s. If the badge is just calling this phone by itself,
  the command takes that call over instead of being refused with (2).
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
  A2DP state with the address and who started it (`badge page`, `badge reconnect`, `phone`); page started, refused, failed; every call of K25 and how it ended; bonds removed. Addresses are printed, never keys.
- K15 Callbacks only hand over (I14); decisions, bond lookups and pages run in loop(). The exception is the grant: it is answered in the callback, so
  it uses values loop() prepared, plus the count of Classic bonds, read there.

## After a start: the badge calls the last phone

- K25 After every start the badge calls the phone that had audio last, as a speaker does. Five calls at most: the first 2 s after the start, the next ones 3, 5, 10 and 15 s after
  the end of the one before, which is about a minute when nobody answers (F9). No call begins later than 75 s after the start. The pauses let a phone call the badge.
  Only after a start, not when a link is lost (*open:* a phone that walks away and comes back still has to be asked).
- K26 The phone is recorded by the badge itself, in flash (`ledfx`/`lastphone`), when its audio connects, and only when it changed; not during an update.
  With none recorded, as at the first start with this firmware, a single stored Classic key names the phone; with several nobody is called. A phone without a stored
  Classic key is never called, so a call never begins as a new pairing. *Rejected:* the library's own reconnect (F7), because of its 1000 tries and
  because it cannot be held back for K5 and updates.
- K27 It ends for good when audio connects, whoever began it and whichever phone it is; when an update runs; when a pad opens the pairing window; with "Forget all phones", which also
  removes the recorded phone; with command 27, also a refused one; and when the phone refuses the key. A call that is under way cannot be taken back, it ends by itself. While
  another connection is being made, or during an offered pairing (K5), the next call waits.
- K28 *Known weakness, not new:* F10 means that a device which pretends to be the recorded phone and answers the call can pair without anybody's consent.
  It can do the same today by calling the badge (F6). A phone that has forgotten the badge may show a pairing question once; after a refusal it is not called again before the next start, and not then either once the stack has deleted the key.

- K31 A call that reaches the stack just after another phone connected is turned down with "disconnected" for the phone that was to be called (`btc_av_state_opened_handler`).
  That event must not touch the live connection, so the badge drops a "disconnected" that is not about the connected phone. The event handler only counts it; loop() prints it.
- K32 An update and a call exclude each other. BEGIN is admitted in the OTA task, which can interrupt loop() anywhere, so "is an update running?" and what follows from
  the answer are one step: loop() holds a lock (`otasvc::Gate`) while it looks and begins a call (K10, K25) or records the phone (K26), and the OTA task takes the same lock to
  admit a BEGIN. Whoever comes first wins: either the call is known to the update, or the update to the call. The lock is held only to hand the call to the stack, or for one
  small flash write, never for the call itself.
  - BEGIN ends the calls of K25 for good (K27), and 27 is refused (4). The phone of K26 is recorded after the update, if it did not end in a restart.
  - A call that is already running cannot be taken back: the stack ignores a disconnect while it connects (`btc_av_state_opening_handler`). So the update is admitted at once but waits in
    PREPARING until the call has ended, however it ends, and at most 16 s (SPEC-OTA G16). No flash is erased and no data flows while the badge calls.
- K33 The refusal of F11 is avoided, because it cannot be repaired. Two parts:
  - Before the restart that ends an update, in the 1.5 s after DONE (SPEC-OTA G5), the badge closes its Classic links itself (`BTA_DmCloseACL`, which only posts a message, as every `esp_` call does) and lets
    nobody connect or be called over Classic again. The restart does not wait for it. The phone then has no old link, and the first call after 2 s (K25) can connect: sound is expected about 5 s after the start.
  - Every Classic link that comes up leaves a mark in memory that survives a reset (RTC, no flash), and the last one that goes down removes it. A badge that starts with the mark, after a crash, a
    watchdog or a link that did not close in time, makes its first call after 20 s instead of 2 s. Sound then returns after about 25 s, not a minute. The mark is used once.
- K34 The retry timing after a refusal with 0x0B, should it happen all the same: the call counts as failed after 15 s, and the next one goes out when the stack has given up its wait, 60 s after the call began,
  still within the 75 s of K25. The log then says so instead of naming the pause. This remains after a power cut that is shorter than the phone's timeout (the mark is lost), after the first
  update from build 13 or older (it restarts without closing the link), with a phone whose timeout is longer than 20 s, and after a 27 sent in the first 20 s with the mark.
  *Rejected:* sending a second page by hand into the stack's wait (`btsnd_hcic_create_conn`). L2CAP would accept its result, but the function changes security-manager state that belongs to another task.
- K35 (repairs K33, K2 and K6, which count links) The badge asks for what F12 does not tell: while a Classic link is up, every 500 ms (50 ms once it closes links for a restart) it runs
  `BTM_IsAclConnectionUp` for each of them in Bluedroid's own task (`osi_thread_post`, never waits), the only place where that list may be read. A link that is gone is taken off the table, the last one removes
  the mark, and loop() prints "Classic link down". After an update the link closes within about a second (KH10), so the mark is gone when the badge restarts, and the first call goes out after 2 s.
  If the link does not close within the 1.5 s, the mark stays and the first call waits 20 s, which is then right: the phone may still hold the link.
  Side effects, all intended by the older rules: a second phone gets the audio key again after the first one's link has gone (K2), "Forget all phones" no longer waits 8 s for a link that is
  gone (K6), and a crash without a Classic link has the short wait.
  *Rejected:* holding the restart until the event arrives (it never does, so every update would wait for the limit), and marking the link as "closed by us" when closing is asked (wrong when it did not
  close, and it repairs neither K2 nor K6).

## App

- K16 (AC1, AC5) With bit 8 the sound step and the Live prompt first try by themselves, once, right after a pairing the person made in the app. The wait is
  shown ("Connecting sound…") for at most 12 s; STATUS audio ends it with success (AC3). Then the instructions of AC1/AC4 appear, unchanged.
  With key 0 or 1 on an iPhone there is no wait: nothing could come of it. Should AUDIO_LINK then say key 2 while there is no audio, the one try
  by itself is made at that moment, unless the person skipped the step or tried something else.
- K17 It does not try by itself on later connections: that would pull the sound from headphones in use. The badge's own calls after a start (K25) are the one exception,
  made by the badge, as every speaker does. The Live prompt then has a "Connect sound" button; after a failed try the instructions show, with "Try again".
- K29 One tap on either button uses every way there is, one after the other. First, with bit 9 and key 2, the badge calls this phone (27): the badge has the key, and being called by a known
  speaker is what phones expect; no system question follows. The iPhone way of K18 is only known to work on the connection that pairs (KH2, KH4), and iOS never says whether it did anything.
  If the call fails or is refused, or after 17 s, the phone's own way (K18, K19) follows at once without another tap, and only then the instructions. Two answers are different: "update running" ends the
  try and is said; "audio is being connected" waits for that connection.
- K30 The prompt says what is going on: that the badge is calling this phone by itself (byte 6; the button stays), that a sound connection is being made (audio 1), during a try whether the badge calls or
  the phone is asked, and otherwise that music needs a second connection.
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
- K20 (replaced by K29) The separate button "Let the badge call this phone" is gone; 27 is still only sent after a tap.
- K21 Without bit 8 everything is as before.
- K22 Losing the link, leaving the app or skipping ends a try. A late answer of an ended try changes nothing.

- K46 (2026-12-26) **Two failed pairings in a row** make the Connect screen say that turning Bluetooth off and on on the phone helps (KH13). It replaces the words of N6, not the buttons; the help sentence stays.
  - A pairing failed when the app asked for SETTINGS while STATUS, **read right before that**, showed at least 3 s of pairing window left, and that ended in an error of any kind (a phone reports a failed pairing as an encryption error, a lost link or not at all).
    Not when Bluetooth was switched off or the app itself ended the attempt.
    The last notification is not enough: when notifications stop, it goes on showing a window that has long closed. If STATUS cannot be read, SETTINGS is not asked for and nothing is counted.
  - A refusal with the window closed, or with less than 3 s left, is not one. It neither counts nor starts the count again, and shows its own words ("Hold Play, then try again"). Those words stay as long as the screen shows less than 3 s left.
  - The count starts again when a pairing works, when Bluetooth goes off on the phone (that was the advice) and when another badge is picked. It is not stored.
  - On an iPhone it says "in Settings": the button in Control Center does not switch Bluetooth off.

## Vectors

- KV1 key mask: offered 0x0B, not offered 0x03.
- KV2 offer (usable, window open, bonds 0, audio idle, no failure) = yes; each one changed alone = no.
- KV3 AUDIO_LINK {key 2, audio none, no page, wait 0} = `01 02 00 00 00 00 00`; reconnecting: `01 02 00 00 00 00 01`.
- KV4 {key 2, audio 1, page calling, wait 30} = `01 02 01 01 00 1E 00`.
- KV5 {key 1, page failed, result 6, wait 0} = `01 01 00 03 06 00 00`.
- KV6 decode `01 02 00 03 05 0F` (older firmware) = key 2, page failed, no answer, 15 s, not reconnecting; an eighth byte is ignored, a seventh other than 1 is 0; `01 09 09 09 09 00` = all 0; `00 02 00 00 00 00` and 5 bytes are rejected.
- KV7 PLAYER of this firmware, timer off = `01 FF 03 00 00 00 00 00 00 00`.
- KV8 command `27` is accepted, `27 00` is not.
- KV9 page at t: a second at t+29999 is refused (3), at t+30000 allowed; no connection by t+15000 = failed (5). Both also across the wrap of the clock.
- KV10 forget with 2 LE and 4 Classic bonds and links that close after 0.4 s: close, LE, Classic, once each and in that order, done within 1.5 s.
- KV11 a link that needs 6 s is waited for and asked again; one that never closes: gave up within 40 s, the bonds removed all the same.
- KV12 a bond that stays, or a count that cannot be read: three rounds, then "failed", never "done"; the other kind is still removed.
- KV13 a link that appears between the removal and the look starts another round.
- KV14 reconnect, nobody answers, each call 5.12 s: calls at 2.0, 10.1, 20.2, 35.4 and 55.5 s, then "gave up" at 60.6 s. Also across the wrap of the clock.
- KV15 a call without any answer from the stack counts as failed after 15 s; no call begins after 75 s.
- KV16 audio of any phone, an update, a refused key or a stop ends it, waiting or calling, and nothing follows; a pairing or a connection being made only delays the next call.
- KV17 BEGIN during a call: SPEC-OTA G16.
- KV18 started with the mark, nobody answers: calls at 20.0, 28.1, 38.2, 53.4 and 73.5 s, "gave up" at 78.6 s; audio that comes up before the first call ends it. A start without the mark is KV14 again.
- KV19 a call refused with 0x0B at 2.0 s: failed at 17.0 s, no call while the stack still waits, call 2 as soon as it reports "disconnected" at 62.0 s.
- KV20 the link table: up twice counts once; down counts once, unknown is ignored; before a restart each link is closed once, also one that comes up meanwhile and a new one of the same phone; a fifth link is
  ignored. No link: first call after 2 s; one link: 20 s.
- KV21 K38: one Classic bond that can be the asking phone's = yes, all other conditions as in KV2; two bonds, or one that cannot be its = no.
- KV22 K44: a second request during a pairing the window let in changes nothing and gets no audio key, whether the first was offered it or not, and whether the window is open or closed; another address's result, good or bad, never ends it, with or without the offer; its own counts once, also a success after the 35 s.
- KV23 K39: no keys, first failure = the offer stays; second = withdrawn, also in the next window; one without the offer, or one that worked = the count starts again; keys exchanged = withdrawn at once.
- KV24 bonds A1 (new), A2, B, A3 of the phones A, A, B, A: A2 and A3 go; A3 just made: A1 and A2 go. Address resolution, Bluetooth Core sample data: identity key `ec0234a357c8ad05341010a60a397d9b`, address
  `70:81:94:0d:fb:aa` = that phone; one bit changed, or an address that is not of the resolvable kind = not.
- KV25 to KV30 run the real pair_service.cpp on a fake stack (`test_bonds.cpp`, `fake_stack.h`): KV25 the start, and a forget that goes on = first the forget. KV26 a phone that forgot the badge, refused before or not = offered, both bonds
  new; a stranger = the bonds of the other phone untouched. KV27 not while a link is up or an update runs, then one write. KV28 K40: not loaded while a link is up or an update runs; a phone
  that connects during the load and is reported before the load call returns = loaded once more after it has gone. KV29 a pairing that begins, stores its bond or ends in every gap of loop() = its bond stays.
  KV30 a late result of a phone whose link is gone, or a second request = the running pairing goes on.
- KV31 K47: `test_bonds.cpp` runs a second time as ESP-IDF 4.4.7, on a stack that behaves as K47 says. All of KV25 to KV30 holds. Two bonds of phone A, the older one moved to the front by connecting, then phone B pairs: both bonds of A stay.
  A pairs at A2 and the older A1 is moved to the front: A2 stays. A pairing that leaves K36 nothing to remove = the keys are loaded once, after the link has gone, and the new key is in memory. An entry without LE = not loaded.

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
- KH4 Build 10: forgetting was complete, without a restart. Pairing gave "Classic key stored", "Classic link up" and audio, started by the phone, one second after pairing. K18 works.
- KH5 Build 11: after the restart of an update the iPhone came back over LE, but audio stayed away for at least 18 minutes, until the owner pressed a button in the app (which one is not known).
  Cause, from the sources: the badge never calls anybody after a start (F7), the iPhone does not do it either, and the app keeps out of it on purpose (K17). The forget and the derived key have no
  part in it (F8). Hence K25 to K30.
- KH6 K25 to K31 were reviewed by GPT-6 through `harness` before any hardware run. Taken: K31; command 27 ends the badge's own calls also when it is refused; a phone whose audio
  came and went at once is recorded too; the card no longer says "calling this phone" after the badge refused to.
- KH7 Build 12-3305483: after the restart of an update and after a power cycle the badge called the phone, and audio connected on call 1 of 5, 4 to 6 s after the start. K25 works.
  Not run yet: one tap after "gave up", the pairing window during the calls, and K32, which came later from a second review by GPT-6.
- KH8 Build 13-1f974ab, installed by build 12 with audio connected and paused: audio came back 63 s after the start. Call 1 failed after 2 s with 0x10b, and call 2 went out exactly 60 s after call 1 and
  connected at once. Cause: F11. Hence K33 and K34.
- KH9 K33 and K34 were reviewed by GPT-6 through `harness` before any hardware run. Taken: the links that are up are closed, not the bonded phones, and also one that comes up after DONE.
- KH10 Build 14 to 15 on the badge: the badge closed the link in the second of DONE and audio went down in the same second, but build 15 still waited 20 s before its first call. No 0x10b; audio 21 s after
  the start. Cause: F12, the mark was never removed. Hence K35, which has not run on hardware yet.
- KH11 K35 was reviewed against excerpts of the ESP-IDF sources by Claude Fable through `harness` (GPT-6 failed in its command line, Gemini was out of quota): no finding in it.
- KH12 (2026-12-23/24, firmware 16 with the trial code of PR 22, same iPhone) Two dead ends.
  - After "Connect sound" had failed, the phone asked to pair from scratch and was refused (window closed): LE bond gone, Classic bond left (F14). The next pairing got no audio key for that reason, the badge called with the
    stale key, Classic authentication failed, and from then on the LE link broke every few seconds (F14). After forgetting and pairing again there were two LE bonds for one phone (F13).
  - After a restart seven links ended with 0x3D. The refused request that followed was logged under the address of the *older* bond, which shows which record the badge used (F13). It left a Classic bond alone again, so two
    pairings were granted without the audio key. Both, and two with the audio key on an erased badge, failed 26 s after the request with 0x55 (F15); the plain ones right after those two worked.
  Hence K36 to K40. The phone sent the 0x55; why is not known. An unanswered pairing question fits (pairings that worked took 1 to 2 s), but nobody saw the screen. The bonds are not the cause: it happened
  with none stored. Nor is the audio key alone: it happened without it. The trial code did nothing during these pairings (no transfer had run since the start).
  The five calls that failed with 0x104 after the restart have nothing to do with keys (F16).
- KH13 (2026-12-24, plain firmware 16, erased badge, same iPhone) The 0x55 of KH12 came from the phone. Two more pairings with the audio key failed after 26 to 27 s, one of them without a refusal before it, no bond on the badge. The owner
  then turned Bluetooth on the iPhone off and on: the next pairing worked in 2 s, audio key and sound included, with nothing changed on the badge. So the iPhone had kept something that "Forget This Device" did not clear.
  What it was is not known. The app's pairing help says what to do. This replaces the guess in KH12 about an unanswered question.
- KH14 Three reviews of PR 23 by the coordinator (with GPT-6). First: nothing may be deleted on a claim, flash was written during updates, loop() could end a new pairing; hence K43 and K44. Second: putting lost bonds back was too much
  for this change and is out (K41), the choice and the removal of a bond are one step (K36), only the asking address ends a pairing (K44). Third: K43 says
  what the load does not exclude, and a second request never takes over a pairing (KV22). Not run on hardware yet.
