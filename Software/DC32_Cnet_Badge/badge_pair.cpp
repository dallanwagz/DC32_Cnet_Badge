#include "badge_pair.h"
#include <string.h>

namespace pairing {

Offer offerAudioKey(const OfferInputs &in) {
  if (!in.usable) return OFFER_OFF;
  if (!in.windowOpen) return OFFER_CLOSED;
  if (in.failed) return OFFER_FAILED;
  if (in.classicBonds != 0) return OFFER_HAS_BOND;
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
}

bool decodeAudioLink(const uint8_t *data, size_t len, AudioLink *out) {
  if (data == NULL || len < (size_t)AUDIO_LINK_LEN || data[0] == 0) return false;
  out->key = data[1] > KEY_STORED ? 0 : data[1];
  out->audio = data[2] > AUDIO_OTHER ? 0 : data[2];
  out->page = data[3] > PAGE_FAILED ? 0 : data[3];
  out->result = data[4] > RESULT_NO_KEY ? 0 : data[4];
  out->waitSeconds = data[5];
  return true;
}

bool worthNotifying(const uint8_t before[AUDIO_LINK_LEN], const uint8_t now[AUDIO_LINK_LEN]) {
  return memcmp(before, now, AUDIO_LINK_LEN - 1) != 0;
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

const char *startedBy(bool paging, bool reconnected, uint32_t sinceReconnectMs) {
  if (paging) return "badge page";
  return reconnected && sinceReconnectMs < RECONNECT_CREDIT_MS ? "badge reconnect" : "phone";
}

bool endsOffer(const uint8_t event[6], const uint8_t offeredTo[6], bool eventIsAnotherLink) {
  return !eventIsAnotherLink || memcmp(event, offeredTo, 6) == 0;
}

}  // namespace pairing
