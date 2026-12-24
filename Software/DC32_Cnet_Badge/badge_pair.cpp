#include "badge_pair.h"
#include <string.h>

namespace pairing {

Offer offerAudioKey(const OfferInputs &in) {
  if (!in.usable) return OFFER_OFF;
  if (!in.windowOpen) return OFFER_CLOSED;
  if (in.failed) return OFFER_FAILED;
  if (in.classicBonds != 0 && !(in.classicBonds == 1 && in.bondIsTheirs)) return OFFER_HAS_BOND;
  if (in.classicLinks != 0 || !in.audioIdle) return OFFER_AUDIO_BUSY;
  return OFFER_YES;
}

uint8_t keysFor(Offer offer) { return offer == OFFER_YES ? KEYS_WITH_AUDIO : KEYS_LE; }

const char *offerText(Offer offer) {
  switch (offer) {
    case OFFER_YES: return "with the audio key";
    case OFFER_OFF: return "without the audio key: one-step pairing is off";
    case OFFER_CLOSED: return "refused: the window is closed";
    case OFFER_FAILED: return "without the audio key: a pairing failed in this window";
    case OFFER_HAS_BOND: return "without the audio key: a Classic bond is stored";
    default: return "without the audio key: a Classic link is up";
  }
}

bool withdrawsOffer(bool keysExchanged, int failures) { return keysExchanged || failures >= 2; }

const char *failText(uint8_t reason) {
  switch (reason) {
    case 0x50: return "authentication requirements";
    case 0x51: return "confirm value wrong";
    case 0x52: return "pairing not supported";
    case 0x55: return "the phone gave no reason, or a key could not be derived";
    case 0x56: return "refused, or too many attempts";
    case 0x58: return "key check wrong";
    case 0x61: return "encryption failed";
    case 0x63: return "no answer for 30 s";
    case 0x66: return "the link ended";
    default: return "other";
  }
}

bool resolves(const uint8_t addr[6], const uint8_t irk[16], Aes128 aes) {
  if ((addr[0] & 0xC0) != 0x40) return false;  // not a resolvable address
  uint8_t key[16], in[16] = {}, out[16];
  for (int i = 0; i < 16; ++i) key[i] = irk[15 - i];
  memcpy(in + 13, addr, 3);
  aes(key, in, out);
  return memcmp(out + 13, addr + 3, 3) == 0;
}

int bondOf(const Bond *bonds, int count, const uint8_t addr[6], Aes128 aes) {
  for (int i = 0; i < count; ++i) {
    if (memcmp(bonds[i].addr, addr, 6) == 0) return i;
    if (bonds[i].hasIdentity && memcmp(bonds[i].identity, addr, 6) == 0) return i;
  }
  for (int i = 0; i < count; ++i) {
    if (bonds[i].hasIdentity && resolves(addr, bonds[i].irk, aes)) return i;
  }
  return -1;
}

bool superseded(const Bond *bonds, int count, int i, const uint8_t *fresh) {
  if (!bonds[i].hasIdentity) return false;
  if (fresh != NULL && memcmp(bonds[i].addr, fresh, 6) == 0) return false;
  for (int j = 0; j < count; ++j) {
    if (j == i || !bonds[j].hasIdentity || memcmp(bonds[j].identity, bonds[i].identity, 6) != 0) continue;
    if (j < i || (fresh != NULL && memcmp(bonds[j].addr, fresh, 6) == 0)) return true;
  }
  return false;
}

void Admission::offerFailed() {
  if (withdrawsOffer(keys_, ++failures_)) withdrawn_ = true;
}

void Admission::ask(uint32_t nowMs, bool windowOpen, bool offer) {
  if (offered_) return;  // a second request during an offered pairing: that one keeps its clock and its protection (K5)
  if (granted_ && !windowOpen) return;  // somebody else's, refused
  granted_ = windowOpen;
  offered_ = windowOpen && offer;
  keys_ = false;
  at_ = nowMs;
}

Admission::End Admission::ended(bool success) {
  const End end = { success && granted_, offered_ };
  if (end.wasOffered && !success) offerFailed();
  if (granted_ && (success || !end.wasOffered)) failures_ = 0;  // it worked, or it failed without the audio key as well
  granted_ = offered_ = false;
  return end;
}

bool Admission::poll(uint32_t nowMs, bool anyLink, uint32_t limitMs) {
  const bool silent = offered_ && (!anyLink || (uint32_t)(nowMs - at_) >= limitMs);
  if (silent) offerFailed();
  if (silent || !anyLink) granted_ = offered_ = false;
  return silent;
}

CareStep BondCare::next(uint32_t nowMs, const CareInputs &in) {
  if (in.anyLeLink || in.classicBusy || in.pairing) busyAt_ = nowMs;
  if (in.held) return CARE_NOTHING;
  if (in.putBack) return CARE_PUT_BACK;
  if (in.pairing) return CARE_NOTHING;
  if (in.paired) return CARE_REPLACE_LE;
  if (in.oldClassic && !in.classicBusy) return CARE_REPLACE_CLASSIC;
  if (in.reload && (uint32_t)(nowMs - busyAt_) >= CARE_QUIET_MS) return CARE_RELOAD;
  return CARE_NOTHING;
}

bool knownSdkConfig(const uint8_t config[SDK_CONFIG_LEN]) {
  // auth SC+MITM+bond, IO keyboard+display, both key sets 0x0F, key size 16..7, no required auth, no OOB
  static const uint8_t PINNED[SDK_CONFIG_LEN] = { 0x0D, 0x04, 0x0F, 0x0F, 0x10, 0x07, 0x00, 0x00 };
  return memcmp(config, PINNED, SDK_CONFIG_LEN) == 0;
}

void encodeAudioLink(const AudioLink &a, uint8_t out[AUDIO_LINK_LEN]) {
  out[0] = 1;
  out[1] = a.key;
  out[2] = a.audio;
  out[3] = a.page;
  out[4] = a.result;
  out[5] = a.waitSeconds;
  out[6] = a.reconnecting;
}

bool decodeAudioLink(const uint8_t *data, size_t len, AudioLink *out) {
  if (data == NULL || len < (size_t)AUDIO_LINK_MIN || data[0] == 0) return false;
  out->key = data[1] > KEY_STORED ? 0 : data[1];
  out->audio = data[2] > AUDIO_OTHER ? 0 : data[2];
  out->page = data[3] > PAGE_FAILED ? 0 : data[3];
  out->result = data[4] > RESULT_NO_KEY ? 0 : data[4];
  out->waitSeconds = data[5];
  out->reconnecting = len > 6 && data[6] == 1 ? 1 : 0;
  return true;
}

bool worthNotifying(const uint8_t before[AUDIO_LINK_LEN], const uint8_t now[AUDIO_LINK_LEN]) {
  return memcmp(before, now, 5) != 0 || before[6] != now[6];  // not the seconds in between
}

Audio audioFor(bool connected, bool connecting, bool identityKnown, const uint8_t identity[6], const uint8_t peer[6]) {
  if (connecting) return AUDIO_CONNECTING;
  if (!connected) return AUDIO_NONE;
  return identityKnown && memcmp(identity, peer, 6) == 0 ? AUDIO_THIS_PHONE : AUDIO_OTHER;
}

Pager::Pager() : ran_(false), owned_(false), at_(0), connId_(0), state_(PAGE_NONE), result_(RESULT_NONE) {}

PageResult Pager::request(uint32_t nowMs, uint16_t connId, const PageInputs &in) {
  PageResult refusal = RESULT_NONE;
  if (in.updating) refusal = RESULT_UPDATING;
  else if (!in.audioIdle || state_ == PAGE_CALLING) refusal = RESULT_AUDIO_BUSY;
  else if (!in.identityKnown) refusal = RESULT_NO_ADDRESS;
  else if (!in.keyStored) refusal = RESULT_NO_KEY;
  else if (ran_ && (uint32_t)(nowMs - at_) < PAGE_GAP_MS) refusal = RESULT_TOO_SOON;
  if (state_ == PAGE_CALLING) return refusal;  // the running page keeps its owner
  owned_ = true;
  connId_ = connId;
  result_ = refusal;
  if (refusal != RESULT_NONE) {
    state_ = PAGE_FAILED;
    return refusal;
  }
  state_ = PAGE_CALLING;
  ran_ = true;
  at_ = nowMs;
  return RESULT_NONE;
}

void Pager::connected() {
  if (state_ == PAGE_CALLING) state_ = PAGE_CONNECTED;
}

bool Pager::ended() {
  if (state_ == PAGE_CONNECTED) state_ = PAGE_NONE;  // it worked, and is over
  if (state_ != PAGE_CALLING) return false;
  state_ = PAGE_FAILED;
  result_ = RESULT_NO_ANSWER;
  return true;
}

bool Pager::tick(uint32_t nowMs) {
  // The 30 s are over: say so once, before the clock can wrap around to "too soon" again
  if (ran_ && state_ != PAGE_CALLING && (uint32_t)(nowMs - at_) >= PAGE_GAP_MS) ran_ = false;
  if (state_ != PAGE_CALLING || (uint32_t)(nowMs - at_) < PAGE_LIMIT_MS) return false;
  return ended();
}

void Pager::forget(uint16_t connId) {
  if (owned_ && connId_ == connId) owned_ = false;
}

void Pager::show(uint32_t nowMs, uint16_t connId, AudioLink *out) const {
  const bool mine = owned_ && connId_ == connId;
  out->page = mine ? state_ : PAGE_NONE;
  out->result = mine && state_ == PAGE_FAILED ? result_ : RESULT_NONE;
  const uint32_t since = (uint32_t)(nowMs - at_);
  out->waitSeconds = ran_ && since < PAGE_GAP_MS ? (uint8_t)((PAGE_GAP_MS - since + 999u) / 1000u) : 0;
}

const char *startedBy(bool paging, bool reconnecting) {
  return paging ? "badge page" : reconnecting ? "badge reconnect" : "phone";
}

Reconnector::Reconnector() : state_(IDLE), calls_(0), firstMs_(RECONNECT_FIRST_MS), startedAt_(0), at_(0) {}

void Reconnector::start(uint32_t nowMs, bool held) {
  state_ = WAITING;
  firstMs_ = held ? RECONNECT_HELD_MS : RECONNECT_FIRST_MS;
  calls_ = 0;
  startedAt_ = at_ = nowMs;
}

uint32_t Reconnector::pauseMs() const {
  static const uint32_t PAUSES[RECONNECT_CALLS] = { 0, 3000, 5000, 10000, 15000 };
  return calls_ == 0 ? firstMs_ : calls_ < RECONNECT_CALLS ? PAUSES[calls_] : 0;
}

ReconnectStep Reconnector::tick(uint32_t nowMs, const ReconnectInputs &in) {
  if (state_ == IDLE) return RECONNECT_NOTHING;
  ReconnectStep end = RECONNECT_NOTHING;
  if (in.cameUp) end = RECONNECT_CONNECTED;
  else if (in.updating) end = RECONNECT_UPDATING;
  else if (in.refused && state_ == CALLING) end = RECONNECT_REFUSED;
  if (end == RECONNECT_NOTHING && state_ == CALLING) {
    if (!in.wentDown && (uint32_t)(nowMs - at_) < PAGE_LIMIT_MS) return RECONNECT_NOTHING;
    if (calls_ < RECONNECT_CALLS) {
      state_ = WAITING;
      at_ = nowMs;
      return RECONNECT_NO_ANSWER;
    }
    end = RECONNECT_GAVE_UP;
  }
  if (end == RECONNECT_NOTHING) {
    if ((uint32_t)(nowMs - startedAt_) > RECONNECT_WINDOW_MS) {
      end = RECONNECT_GAVE_UP;
    } else if ((uint32_t)(nowMs - at_) < pauseMs() || in.pairing || !in.audioIdle) {
      return RECONNECT_NOTHING;
    } else {
      state_ = CALLING;
      ++calls_;
      at_ = nowMs;
      return RECONNECT_CALL;
    }
  }
  state_ = IDLE;
  return end;
}

bool endsOffer(const uint8_t event[6], const uint8_t offeredTo[6], bool eventIsAnotherLink) {
  return !eventIsAnotherLink || memcmp(event, offeredTo, 6) == 0;
}

ClassicLinks::ClassicLinks() { memset(slots_, 0, sizeof(slots_)); }

int ClassicLinks::find(const uint8_t addr[6]) const {
  for (int i = 0; i < MAX; ++i) {
    if (slots_[i].used && memcmp(slots_[i].addr, addr, 6) == 0) return i;
  }
  return -1;
}

void ClassicLinks::up(const uint8_t addr[6]) {
  int i = find(addr);
  for (int k = 0; i < 0 && k < MAX; ++k) {
    if (!slots_[k].used) i = k;
  }
  if (i < 0) return;
  slots_[i].used = true;
  slots_[i].closeAsked = false;
  memcpy(slots_[i].addr, addr, 6);
}

bool ClassicLinks::down(const uint8_t addr[6]) {
  const int i = find(addr);
  if (i >= 0) slots_[i].used = false;
  return i >= 0;
}

int ClassicLinks::count() const {
  int n = 0;
  for (int i = 0; i < MAX; ++i) n += slots_[i].used;
  return n;
}

bool ClassicLinks::at(int i, uint8_t addr[6]) const {
  if (i < 0 || i >= MAX || !slots_[i].used) return false;
  memcpy(addr, slots_[i].addr, 6);
  return true;
}

bool ClassicLinks::toClose(uint8_t addr[6]) {
  for (int i = 0; i < MAX; ++i) {
    if (!slots_[i].used || slots_[i].closeAsked) continue;
    slots_[i].closeAsked = true;
    return at(i, addr);
  }
  return false;
}

Forgetter::Forgetter() : phase_(IDLE), since_(0), closeAt_(0), asked_(false), quiet_(false), quietAt_(0), round_(0) {}

void Forgetter::enter(Phase phase, uint32_t nowMs) {
  phase_ = phase;
  since_ = nowMs;
  asked_ = quiet_ = false;
}

void Forgetter::start(uint32_t nowMs) {
  round_ = 1;
  enter(CLOSING, nowMs);
}

ForgetStep Forgetter::tick(uint32_t nowMs, const ForgetInputs &in) {
  const bool closed = in.leLinks == 0 && in.classicLinks == 0 && in.audioIdle;
  if (phase_ == CLOSING) {
    if (!asked_ || (!closed && (uint32_t)(nowMs - closeAt_) >= FORGET_CLOSE_AGAIN_MS)) {
      asked_ = true;
      closeAt_ = nowMs;
      quiet_ = false;
      return FORGET_CLOSE;
    }
    if (closed && !quiet_) quietAt_ = nowMs;
    quiet_ = closed;
    const bool settled = quiet_ && (uint32_t)(nowMs - quietAt_) >= FORGET_SETTLE_MS;
    if (!settled && (uint32_t)(nowMs - since_) < FORGET_CLOSE_LIMIT_MS) return FORGET_NOTHING;
    enter(REMOVING_LE, nowMs);
  }
  if (phase_ == REMOVING_LE) {
    if (in.leBonds != 0) {
      if (!asked_) {
        asked_ = true;
        return FORGET_REMOVE_LE;
      }
      if ((uint32_t)(nowMs - since_) < FORGET_REMOVE_LIMIT_MS) return FORGET_NOTHING;
    }
    enter(REMOVING_CLASSIC, nowMs);
  }
  if (phase_ == REMOVING_CLASSIC) {
    if (in.classicBonds != 0) {
      if (!asked_) {
        asked_ = true;
        return FORGET_REMOVE_CLASSIC;
      }
      if ((uint32_t)(nowMs - since_) < FORGET_REMOVE_LIMIT_MS) return FORGET_NOTHING;
    }
    if (closed && in.leBonds == 0 && in.classicBonds == 0) {
      phase_ = IDLE;
      return FORGET_DONE;
    }
    if (round_ >= FORGET_ROUNDS) {
      phase_ = IDLE;
      return FORGET_GAVE_UP;
    }
    ++round_;
    enter(CLOSING, nowMs);
  }
  return FORGET_NOTHING;
}

}  // namespace pairing
