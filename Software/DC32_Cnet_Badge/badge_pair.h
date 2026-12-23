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
};
Offer offerAudioKey(const OfferInputs &in);
uint8_t keysFor(Offer offer);
const char *offerText(Offer offer);

// K4: what the pinned SDK's bte_appl_cfg holds before the first security call
const size_t SDK_CONFIG_LEN = 8;
const size_t SDK_INIT_KEYS = 2, SDK_RESP_KEYS = 3;
bool knownSdkConfig(const uint8_t config[SDK_CONFIG_LEN]);

// K8
const int AUDIO_LINK_LEN = 6;
enum Key { KEY_UNKNOWN = 0, KEY_NONE, KEY_STORED };
enum Audio { AUDIO_NONE = 0, AUDIO_CONNECTING, AUDIO_THIS_PHONE, AUDIO_OTHER };
enum Page { PAGE_NONE = 0, PAGE_CALLING, PAGE_CONNECTED, PAGE_FAILED };
enum PageResult {
  RESULT_NONE = 0, RESULT_NO_ADDRESS, RESULT_AUDIO_BUSY, RESULT_TOO_SOON, RESULT_UPDATING, RESULT_NO_ANSWER,
  RESULT_NO_KEY
};
struct AudioLink {
  uint8_t key, audio, page, result, waitSeconds;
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

// K14: who started an audio connection. The stack does not say, so it is worked out from what the badge did.
const uint32_t RECONNECT_CREDIT_MS = 12000;  // the A2DP library gives a reconnect 10 s
const char *startedBy(bool paging, bool reconnected, uint32_t sinceReconnectMs);

}  // namespace pairing
