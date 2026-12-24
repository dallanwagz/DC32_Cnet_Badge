#pragma once
// Bluedroid's bond store, for what its public API cannot do (SPEC-PAIR K36, K37): copy an LE bond, put the copy back, and
// remove a bond only while it still holds the key it is to be removed for. No Arduino, no ESP headers: tests run it.
#include <stddef.h>
#include <stdint.h>

namespace bondstore {

const int MAX_LEN = 128;   // the five keys together have 119 bytes in the pinned SDK
const int LE_KEYS = 6;
const int LE_VALUES = 3;
const int KEY_LEN = 16;

struct LeBond {
  bool used;
  uint8_t addr[6];             // what the stack files it under
  bool has[LE_VALUES];
  int value[LE_VALUES];
  bool hasKey[LE_KEYS];
  uint8_t len[LE_KEYS];
  uint8_t data[MAX_LEN];
};

// Any task; reads the stack's copy in memory. False, and !out->used: no LE bond, or one that does not fit.
bool copyLe(const uint8_t addr[6], LeBond *out);
// The phone's public identity address. False: it has none.
bool identityOf(const LeBond &bond, uint8_t out[6]);
bool classicKey(const uint8_t addr[6], uint8_t out[KEY_LEN]);
bool sameLeKeys(const LeBond &a, const LeBond &b);

// loop() only: these write flash, once each. Looking and writing happen under the store's own lock, so a pairing that
// ends meanwhile is either seen or comes afterwards.
bool putBackLe(const LeBond &bond);                                      // false: there is an LE bond at that address
bool removeLe(const LeBond &bond);                                       // false: gone, or it has other keys by now
// The same; `still` is asked last of all, with the store's lock held.
bool removeClassic(const uint8_t addr[6], const uint8_t key[KEY_LEN], bool (*still)(const uint8_t addr[6]));

}  // namespace bondstore
