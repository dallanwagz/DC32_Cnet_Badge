#pragma once
// One-step audio pairing (SPEC-PAIR.md): when to offer the audio key, the AUDIO_LINK value, the rules for the badge
// calling a phone. Pure C++, tested on a computer. Nothing here locks; pair_service does.
#include <stddef.h>
#include <stdint.h>

namespace pairing {

// K2, K3. Bluetooth's key distribution bits.
const uint8_t KEYS_LE = 0x03;                   // encryption and identity
const uint8_t KEYS_WITH_AUDIO = 0x0B;           // and the link key for Classic
enum Offer {
  OFFER_YES = 0,
  OFFER_OFF,          // K4: this SDK is not the one we know
  OFFER_CLOSED,       // the window is closed
  OFFER_FAILED,       // a pairing failed since the window was opened
  OFFER_HAS_BOND,     // a Classic key is stored: a derived one could replace it
  OFFER_AUDIO_BUSY    // a Classic link or an audio connection is up or being made
};
struct OfferInputs {
  bool usable;
  bool windowOpen;
  bool failed;
  int classicBonds;   // negative: could not be read
  int classicLinks;
  bool audioIdle;
  bool bondIsTheirs;  // the only Classic bond is that of the phone that asks (K38)
};
Offer offerAudioKey(const OfferInputs &in);
uint8_t keysFor(Offer offer);
const char *offerText(Offer offer);
// K39: whether failed pairings withdraw the offer. `failures`: offered ones in a row, with this one.
bool withdrawsOffer(bool keysExchanged, int failures);
// K42: esp_ble_auth_cmpl_t's fail_reason in words (F15)
const char *failText(uint8_t reason);

// K36, K38: which phone is behind an address
struct Bond {
  uint8_t addr[6];              // what the stack files it under
  bool hasIdentity;
  uint8_t identity[6];
  uint8_t irk[16];              // as the stack stores it, lowest byte first
};
typedef void (*Aes128)(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);
bool resolves(const uint8_t addr[6], const uint8_t irk[16], Aes128 aes);
int bondOf(const Bond *bonds, int count, const uint8_t addr[6], Aes128 aes);  // -1: nobody known
// K36: bond i is an older one of a phone with another bond here. Newest first; `fresh`: just paired, or NULL.
bool superseded(const Bond *bonds, int count, int i, const uint8_t *fresh);

// K5, K39: the pairing the window let in, and the offer that goes with it. Bluetooth tasks and loop() use it, each under
// the lock that also guards the table of links: what poll() sees of the links and of the pairing belongs together.
class Admission {
public:
  Admission() : granted_(false), offered_(false), keys_(false), withdrawn_(false), failures_(0), at_(0) {}
  bool granted() const { return granted_; }
  bool offered() const { return offered_; }
  bool keysCame() const { return keys_; }
  bool withdrawn() const { return withdrawn_; }
  uint32_t askedAt() const { return at_; }
  void windowOpened() { withdrawn_ = failures_ >= 2; }       // two in a row count in the next window too
  void ask(uint32_t nowMs, bool windowOpen, bool offer);     // a request, and its answer. Its link is in the table.
  void gotKeys() { keys_ = true; }
  struct End {
    bool paired;                                             // a new phone, let in by the window
    bool wasOffered;
  };
  End ended(bool success);                                   // the stack reported the end of the running pairing
  bool poll(uint32_t nowMs, bool anyLink, uint32_t limitMs); // true: an offered pairing went silent, and is over now
private:
  void offerFailed();
  bool granted_, offered_, keys_, withdrawn_;
  int failures_;
  uint32_t at_;
};

// K36, K37, K40: what is to be done about stored bonds, and when. loop() only; the caller keeps the bonds themselves.
struct CareInputs {
  bool held;         // an update or "Forget all phones" runs: flash belongs to that
  bool putBack;      // an LE bond that a failed pairing cost
  bool paired;       // a phone has just paired
  bool oldClassic;   // ...and its Classic key is from before
  bool reload;       // the stack has dropped keys from memory
  bool pairing;
  bool anyLeLink;
  bool classicBusy;  // a Classic link, audio, or a call of the badge
};
enum CareStep { CARE_NOTHING, CARE_PUT_BACK, CARE_REPLACE_LE, CARE_REPLACE_CLASSIC, CARE_RELOAD };
const uint32_t CARE_QUIET_MS = 300;                          // the stack cleans up just after a link has gone
class BondCare {
public:
  BondCare() : busyAt_(0) {}
  CareStep next(uint32_t nowMs, const CareInputs &in);       // the caller clears an input when that step is done
private:
  uint32_t busyAt_;
};

// K4: what the pinned SDK's bte_appl_cfg holds before the first security call
const size_t SDK_CONFIG_LEN = 8;
const size_t SDK_INIT_KEYS = 2, SDK_RESP_KEYS = 3;
bool knownSdkConfig(const uint8_t config[SDK_CONFIG_LEN]);

// K8
const int AUDIO_LINK_LEN = 7;
const int AUDIO_LINK_MIN = 6;                   // firmware before K25
enum Key { KEY_UNKNOWN = 0, KEY_NONE, KEY_STORED };
enum Audio { AUDIO_NONE = 0, AUDIO_CONNECTING, AUDIO_THIS_PHONE, AUDIO_OTHER };
enum Page { PAGE_NONE = 0, PAGE_CALLING, PAGE_CONNECTED, PAGE_FAILED };
enum PageResult {
  RESULT_NONE = 0, RESULT_NO_ADDRESS, RESULT_AUDIO_BUSY, RESULT_TOO_SOON, RESULT_UPDATING, RESULT_NO_ANSWER,
  RESULT_NO_KEY
};
struct AudioLink {
  uint8_t key, audio, page, result, waitSeconds;
  uint8_t reconnecting;                         // 1: the badge calls this phone by itself (K25)
};
void encodeAudioLink(const AudioLink &a, uint8_t out[AUDIO_LINK_LEN]);
bool decodeAudioLink(const uint8_t *data, size_t len, AudioLink *out);
bool worthNotifying(const uint8_t before[AUDIO_LINK_LEN], const uint8_t now[AUDIO_LINK_LEN]);  // K11
Audio audioFor(bool connected, bool connecting, bool identityKnown, const uint8_t identity[6], const uint8_t peer[6]);

// Whether a "pairing or encryption done" for `event` ends the pairing that was offered the key (K5). Not when it is about
// another phone that is connected; an address nobody has counts as the pairing's, because it can change along the way.
bool endsOffer(const uint8_t event[6], const uint8_t offeredTo[6], bool eventIsAnotherLink);

// K10
const uint32_t PAGE_GAP_MS = 30000;
const uint32_t PAGE_LIMIT_MS = 15000;
struct PageInputs {
  bool updating;
  bool audioIdle;
  bool identityKnown;
  bool keyStored;
};
class Pager {
public:
  Pager();
  // The writer of the command is on connection `connId`. RESULT_NONE: call it now.
  PageResult request(uint32_t nowMs, uint16_t connId, const PageInputs &in);
  void connected();                       // an audio connection came up
  bool ended();                           // the attempt ended without one; true if a page was running
  bool tick(uint32_t nowMs);              // true once, when a page has run out of time
  void forget(uint16_t connId);           // the link is gone; its number may be used again
  bool calling() const { return state_ == PAGE_CALLING; }
  // For the value of one connection
  void show(uint32_t nowMs, uint16_t connId, AudioLink *out) const;
private:
  bool ran_;
  bool owned_;
  uint32_t at_;
  uint16_t connId_;
  Page state_;
  PageResult result_;
};

// K6, "Forget all phones": in which order, and how long to wait. Links go first, because the stack deletes the bond of a
// connected phone only when its link is down, and keeps one record for both kinds of bond of one phone.
const uint32_t FORGET_CLOSE_LIMIT_MS = 8000;    // a phone that went away takes up to its supervision timeout
const uint32_t FORGET_CLOSE_AGAIN_MS = 1000;
const uint32_t FORGET_SETTLE_MS = 300;          // the stack cleans up just after it reports the last link gone
const uint32_t FORGET_REMOVE_LIMIT_MS = 2000;
const int FORGET_ROUNDS = 3;
enum ForgetStep {
  FORGET_NOTHING = 0,     // wait, or not running
  FORGET_CLOSE,           // end every link and answer nobody
  FORGET_REMOVE_LE,
  FORGET_REMOVE_CLASSIC,
  FORGET_DONE,            // no link and no bond is left
  FORGET_GAVE_UP
};
struct ForgetInputs {
  int leLinks;
  int classicLinks;
  bool audioIdle;
  int leBonds;            // negative: could not be read
  int classicBonds;
};
class Forgetter {
public:
  Forgetter();
  void start(uint32_t nowMs);
  bool running() const { return phase_ != IDLE; }
  ForgetStep tick(uint32_t nowMs, const ForgetInputs &in);  // each step is returned once per time it is to be done
private:
  enum Phase { IDLE, CLOSING, REMOVING_LE, REMOVING_CLASSIC };
  void enter(Phase phase, uint32_t nowMs);
  Phase phase_;
  uint32_t since_;        // when this phase began
  uint32_t closeAt_;      // the last FORGET_CLOSE
  bool asked_;            // this phase's step was returned
  bool quiet_;
  uint32_t quietAt_;      // no link since then
  int round_;
};

// K33, K35: the Classic links that are up. The caller locks.
class ClassicLinks {
public:
  static const int MAX = 4;
  ClassicLinks();
  void up(const uint8_t addr[6]);
  bool down(const uint8_t addr[6]);            // false: it was not up
  int count() const;
  bool at(int i, uint8_t addr[6]) const;       // false: slot i is empty
  bool toClose(uint8_t addr[6]);               // before a restart: every link once
private:
  struct Slot { bool used, closeAsked; uint8_t addr[6]; };
  int find(const uint8_t addr[6]) const;
  Slot slots_[MAX];
};

// K25..K27: after a start the badge calls the phone that had audio last
const int RECONNECT_CALLS = 5;
const uint32_t RECONNECT_FIRST_MS = 2000;       // the Bluetooth stack comes up in other tasks
const uint32_t RECONNECT_HELD_MS = 20000;      // K33: the phone may still hold the link from before the restart
const uint32_t RECONNECT_WINDOW_MS = 75000;     // no call begins later
enum ReconnectStep {
  RECONNECT_NOTHING = 0,
  RECONNECT_CALL,         // call the phone now
  RECONNECT_NO_ANSWER,    // that call failed; another one follows
  RECONNECT_CONNECTED,    // the rest are the end of it
  RECONNECT_GAVE_UP,
  RECONNECT_UPDATING,
  RECONNECT_REFUSED
};
struct ReconnectInputs {
  bool updating;
  bool pairing;           // a pairing was offered the audio key (K5)
  bool audioIdle;         // no audio connection, and none being made
  bool cameUp;            // audio is connected, or was since the last tick
  bool wentDown;          // "disconnected" was reported since the last tick
  bool refused;           // Classic authentication failed since the last tick
};
class Reconnector {
public:
  Reconnector();
  void start(uint32_t nowMs, bool held = false);  // held: K33
  void stop() { state_ = IDLE; }
  bool running() const { return state_ != IDLE; }
  bool calling() const { return state_ == CALLING; }
  int call() const { return calls_; }           // the number of the latest call, 1..RECONNECT_CALLS
  uint32_t pauseMs() const;                     // from its end to the next one
  ReconnectStep tick(uint32_t nowMs, const ReconnectInputs &in);
private:
  enum State { IDLE, WAITING, CALLING };
  State state_;
  int calls_;
  uint32_t firstMs_;
  uint32_t startedAt_;
  uint32_t at_;           // when the pause or the call began
};

// K14: who started an audio connection. The stack does not say, so it is worked out from what the badge did.
const char *startedBy(bool paging, bool reconnecting);

}  // namespace pairing
