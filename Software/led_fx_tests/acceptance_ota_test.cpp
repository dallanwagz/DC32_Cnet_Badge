// acceptance_ota_test.cpp
// Independent acceptance tests for SPEC-OTA.md T and G1..G12, written from the spec and header (not the code)
// by GPT-6.1 (codex), 2026-12-22,
// including the coordinator's takeRejection/status amendment.
// Build:
// clang++ -std=c++11 -I../DC32_Cnet_Badge acceptance_ota_test.cpp \
//   ../DC32_Cnet_Badge/badge_ota.cpp
//
// Requires the amended public Updater API:
// bool takeRejection(Link &who, Error &error);

#include "badge_ota.h"
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

namespace {

int g_passed = 0;
int g_failed = 0;
const char *g_testName = NULL;
bool g_testFailed = false;
char g_failDetail[512];

void beginTest(const char *name) {
  g_testName = name;
  g_testFailed = false;
  g_failDetail[0] = '\0';
}

void recordFail(const char *file, int line, const char *expr) {
  if (!g_testFailed) {
    g_testFailed = true;
    snprintf(g_failDetail, sizeof(g_failDetail), "%s:%d: %s",
             file, line, expr);
  }
}

#define CHECK(cond) \
  do { \
    if (!(cond)) recordFail(__FILE__, __LINE__, #cond); \
  } while (0)

void endTest() {
  if (g_testFailed) {
    ++g_failed;
    printf("FAIL %s: %s\n", g_testName, g_failDetail);
  } else {
    ++g_passed;
    printf("PASS %s\n", g_testName);
  }
}

enum FlashCall { F_BEGIN, F_WRITE, F_END, F_READ, F_BOOT, F_ABORT };

class FakeFlash : public ota::OtaFlash {
public:
  std::vector<uint8_t> bytes;
  std::vector<FlashCall> calls;
  std::vector<unsigned> readsPerByte;
  unsigned validCalls, beginCalls, writeCalls, endCalls;
  unsigned readCalls, bootCalls, abortCalls, misuse;
  uint32_t begunSize;
  bool valid, failBegin, failWrite, failRead, failBoot;
  int endResult;                 // 0 success, 1 validation, 2 other failure.
  bool corruptOnEnd;
  size_t corruptOffset;
  bool live, ended;

  FakeFlash()
      : validCalls(0), beginCalls(0), writeCalls(0), endCalls(0),
        readCalls(0), bootCalls(0), abortCalls(0), misuse(0),
        begunSize(0), valid(true), failBegin(false), failWrite(false),
        failRead(false), failBoot(false), endResult(0),
        corruptOnEnd(false), corruptOffset(0), live(false), ended(false) {}

  bool runningImageValid() override {
    ++validCalls;
    return valid;
  }

  int begin(uint32_t size) override {
    ++beginCalls;
    calls.push_back(F_BEGIN);
    if (live) ++misuse;
    begunSize = size;
    ended = false;
    if (failBegin) return 2;
    bytes.clear();
    readsPerByte.clear();
    live = true;
    return 0;
  }

  int write(const uint8_t *data, size_t len) override {
    ++writeCalls;
    calls.push_back(F_WRITE);
    if (!live || data == NULL || len == 0 ||
        bytes.size() + len > begunSize) {
      ++misuse;
      return 2;
    }
    if (failWrite) return 2;
    bytes.insert(bytes.end(), data, data + len);
    return 0;
  }

  int end() override {
    ++endCalls;
    calls.push_back(F_END);
    if (!live) ++misuse;
    live = false;               // Consumed even when end() fails.
    ended = true;
    readsPerByte.assign(bytes.size(), 0);
    if (corruptOnEnd && corruptOffset < bytes.size())
      bytes[corruptOffset] ^= 0x80;
    return endResult;
  }

  int readBack(uint32_t offset, uint8_t *buf, size_t len) override {
    ++readCalls;
    calls.push_back(F_READ);
    if (!ended || live || buf == NULL ||
        size_t(offset) > bytes.size() ||
        len > bytes.size() - size_t(offset)) {
      ++misuse;
      return 2;
    }
    if (failRead) return 2;
    for (size_t i = 0; i < len; ++i) {
      buf[i] = bytes[size_t(offset) + i];
      ++readsPerByte[size_t(offset) + i];
    }
    return 0;
  }

  int setBootPartition() override {
    ++bootCalls;
    calls.push_back(F_BOOT);
    if (!ended || live || readCalls == 0) ++misuse;
    return failBoot ? 2 : 0;
  }

  void abort() override {
    ++abortCalls;
    calls.push_back(F_ABORT);
    if (!live) ++misuse;
    live = false;
  }

  void corruptStoredByte(size_t offset) {
    if (offset < bytes.size()) bytes[offset] ^= 0x01;
  }
};

const ota::Link OWNER = {0x1234, 7, true};
const ota::Link OTHER = {0x5678, 7, true};
const ota::Link REUSED_ID = {0x1234, 8, true};
const ota::Link CLEAR_LINK = {0x9012, 9, false};

const char *const ABC_SHA =
    "ba7816bf8f01cfea414140de5dae2223b0"
    "0361a396177a9cb410ff61f20015ad";
const char *const EMPTY_SHA =
    "e3b0c44298fc1c149afbf4c8996fb92427"
    "ae41e4649b934ca495991b7852b855";
const char *const MILLION_A_SHA =
    "cdc76e5c9914fb9281a1c7e284d73e67"
    "f1809a48a497200e046d39ccc7112cd0";

unsigned hexNibble(char c) {
  return c >= '0' && c <= '9' ? unsigned(c - '0')
                             : unsigned(c - 'a' + 10);
}

void decodeDigest(const char *hex, uint8_t out[32]) {
  for (size_t i = 0; i < 32; ++i)
    out[i] = uint8_t((hexNibble(hex[2 * i]) << 4) |
                    hexNibble(hex[2 * i + 1]));
}

std::string digestHex(const uint8_t digest[32]) {
  const char digits[] = "0123456789abcdef";
  std::string out;
  for (size_t i = 0; i < 32; ++i) {
    out += digits[digest[i] >> 4];
    out += digits[digest[i] & 15];
  }
  return out;
}

void put32(uint8_t *p, uint32_t value) {
  p[0] = uint8_t(value);
  p[1] = uint8_t(value >> 8);
  p[2] = uint8_t(value >> 16);
  p[3] = uint8_t(value >> 24);
}

std::vector<uint8_t> beginPacket(uint32_t size,
                                 const char *hash = ABC_SHA,
                                 uint32_t build = 0x12345678u) {
  std::vector<uint8_t> p(41, 0);
  p[0] = 0x10;
  put32(&p[1], size);
  decodeDigest(hash, &p[5]);
  put32(&p[37], build);
  return p;
}

void sendBegin(ota::Updater &u, uint32_t size = 3,
               uint32_t now = 100, const ota::Link &link = OWNER,
               bool playing = false, const char *hash = ABC_SHA) {
  const std::vector<uint8_t> p = beginPacket(size, hash);
  u.control(link, &p[0], p.size(), playing, now);
}

void command(ota::Updater &u, uint8_t cmd, uint32_t now = 100,
             const ota::Link &link = OWNER) {
  u.control(link, &cmd, 1, false, now);
}

void sendData(ota::Updater &u, uint32_t offset,
              const uint8_t *payload, size_t len, uint32_t now = 102,
              const ota::Link &link = OWNER) {
  std::vector<uint8_t> p(4 + len);
  put32(&p[0], offset);
  for (size_t i = 0; i < len; ++i) p[4 + i] = payload[i];
  u.data(link, &p[0], p.size(), now);
}

void sendAbc(ota::Updater &u, uint32_t now = 102) {
  const uint8_t abc[] = {'a', 'b', 'c'};
  sendData(u, 0, abc, sizeof(abc), now);
}

bool sameStatus(const ota::Status &a, const ota::Status &b) {
  return a.state == b.state && a.error == b.error &&
         a.received == b.received;
}

void checkStatus(const ota::Updater &u, ota::State state,
                  ota::Error error, uint32_t received) {
  const ota::Status s = u.status();
  CHECK(s.state == state);
  CHECK(s.error == error);
  CHECK(s.received == received);
}

void checkError(const ota::Updater &u, ota::Error error) {
  CHECK(u.status().state == ota::ERROR);
  CHECK(u.status().error == error);
  CHECK(!u.active());
}

void checkNotify(ota::Updater &u) {
  CHECK(u.takeNotify());
  CHECK(!u.takeNotify());
}

void checkRejection(ota::Updater &u, const ota::Link &expected) {
  ota::Link who = {0, 0, false};
  ota::Error error = ota::E_NONE;
  CHECK(u.takeRejection(who, error));
  CHECK(who.connId == expected.connId);
  CHECK(who.generation == expected.generation);
  CHECK(who.encrypted == expected.encrypted);
  CHECK(error == ota::E_BUSY);
  CHECK(!u.takeRejection(who, error));
}

void prepare(ota::Updater &u, FakeFlash &f, uint32_t size = 3,
             uint32_t base = 100, const char *hash = ABC_SHA) {
  sendBegin(u, size, base, OWNER, false, hash);
  checkStatus(u, ota::PREPARING, ota::E_NONE, 0);
  CHECK(u.active());
  CHECK(u.owner(OWNER));
  CHECK(f.beginCalls == 0);
  u.tick(false, base + 1u);
  checkStatus(u, ota::RECEIVING, ota::E_NONE, 0);
  CHECK(f.beginCalls == 1);
  CHECK(f.begunSize == size);
}

void verifyReady(ota::Updater &u, FakeFlash &f) {
  prepare(u, f);
  sendAbc(u);
  command(u, 0x11, 103);
  checkStatus(u, ota::VERIFYING, ota::E_NONE, 3);
  CHECK(u.active());
  CHECK(f.endCalls == 0);
}

void checkNoCommit(const FakeFlash &f) {
  CHECK(f.bootCalls == 0);
  CHECK(f.misuse == 0);
}

// T5 / FIPS 180-4: literal independent digest oracles.
void test_sha256() {
  const char *names[] = {
    "T5_FIPS180_4_empty",
    "T5_FIPS180_4_abc",
    "T5_FIPS180_4_million_a"
  };
  const char *expected[] = {EMPTY_SHA, ABC_SHA, MILLION_A_SHA};
  for (unsigned v = 0; v < 3; ++v) {
    beginTest(names[v]);
    std::vector<uint8_t> input;
    if (v == 1) {
      input.push_back('a'); input.push_back('b'); input.push_back('c');
    } else if (v == 2) {
      input.assign(1000000, uint8_t('a'));
    }
    const uint8_t dummy = 0;
    const uint8_t *p = input.empty() ? &dummy : &input[0];
    ota::Sha256 sha;
    uint8_t whole[32], pieces[32], reset[32];
    sha.update(p, input.size());
    sha.finish(whole);
    CHECK(digestHex(whole) == expected[v]);

    sha.reset();
    const size_t odd[] = {1, 3, 7, 63, 65, 127, 509};
    size_t offset = 0, piece = 0;
    sha.update(&dummy, 0);
    while (offset < input.size()) {
      size_t n = odd[piece++ % (sizeof(odd) / sizeof(odd[0]))];
      if (n > input.size() - offset) n = input.size() - offset;
      sha.update(p + offset, n);
      offset += n;
    }
    sha.finish(pieces);
    CHECK(digestHex(pieces) == expected[v]);
    CHECK(memcmp(whole, pieces, 32) == 0);

    sha.reset();
    sha.update(reinterpret_cast<const uint8_t *>("abc"), 3);
    sha.finish(reset);
    CHECK(digestHex(reset) == ABC_SHA);
    endTest();
  }
}

void test_layouts() {
  beginTest("T4_G3_exact_status_layout_and_numeric_codes");
  CHECK(ota::STATUS_LEN == 6);
  CHECK(ota::IDLE == 0 && ota::RECEIVING == 1 && ota::VERIFYING == 2);
  CHECK(ota::DONE == 3 && ota::ERROR == 4 && ota::PREPARING == 5);
  const ota::Error codes[] = {
    ota::E_NONE, ota::E_BUSY, ota::E_PLAYING, ota::E_SIZE,
    ota::E_BAD_COMMAND, ota::E_OFFSET, ota::E_FLASH, ota::E_HASH,
    ota::E_IMAGE, ota::E_NOT_ENCRYPTED, ota::E_NOT_READY,
    ota::E_STATE, ota::E_TIMEOUT, ota::E_NOT_BONDED, ota::E_OVERFLOW
  };
  for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i)
    CHECK(unsigned(codes[i]) == i);
  ota::Status s = {5, 14, 0x78563412u};
  uint8_t guarded[8];
  memset(guarded, 0xAA, sizeof(guarded));
  ota::encodeStatus(s, guarded + 1);
  const uint8_t expected[] = {0xAA, 5, 14, 0x12, 0x34, 0x56, 0x78, 0xAA};
  CHECK(memcmp(guarded, expected, sizeof(expected)) == 0);
  endTest();

  beginTest("T1_exact_info_layout_NUL_padding_and_31_byte_version");
  CHECK(ota::INFO_LEN == 40);
  uint8_t out[42], expectedInfo[42];
  memset(out, 0xAA, sizeof(out));
  memset(expectedInfo, 0, sizeof(expectedInfo));
  expectedInfo[0] = expectedInfo[41] = 0xAA;
  const uint8_t prefix[] = {2, 0x12, 0x34, 0x56, 0x78, 1, 2, 5};
  memcpy(expectedInfo + 1, prefix, sizeof(prefix));
  memcpy(expectedInfo + 9, "42-abc", 6);
  ota::encodeInfo(2, 0x78563412u, 1, 2, 5, "42-abc", out + 1);
  CHECK(memcmp(out, expectedInfo, sizeof(out)) == 0);

  const char version[] = "1234567890123456789012345678901";
  memset(out, 0xAA, sizeof(out));
  ota::encodeInfo(2, 7, 0, 0, 3, version, out + 1);
  CHECK(memcmp(out + 9, version, 31) == 0);
  CHECK(out[40] == 0);
  CHECK(out[0] == 0xAA && out[41] == 0xAA);
  memset(out, 0xAA, sizeof(out));
  ota::encodeInfo(2, 0, 0, 1, 0, "", out + 1);
  for (size_t i = 9; i <= 40; ++i) CHECK(out[i] == 0);
  endTest();
}

void happySequence(uint32_t base) {
  FakeFlash f;
  ota::Updater u(f);
  checkStatus(u, ota::IDLE, ota::E_NONE, 0);
  CHECK(!u.active());
  CHECK(!u.owner(OWNER));
  CHECK(!u.confirmed());
  CHECK(!u.restartDue(base));
  u.takeNotify();               // Initial notification is unspecified.
  CHECK(!u.takeNotify());

  sendBegin(u, 3, base);
  checkStatus(u, ota::PREPARING, ota::E_NONE, 0);
  checkNotify(u);
  CHECK(f.beginCalls == 0);
  CHECK(u.owner(OWNER));
  u.tick(false, base + 1u);
  checkStatus(u, ota::RECEIVING, ota::E_NONE, 0);
  checkNotify(u);
  CHECK(f.beginCalls == 1 && f.begunSize == 3);
  u.tick(false, base + 2u);
  CHECK(f.beginCalls == 1);
  CHECK(!u.takeNotify());

  const uint8_t abc[] = {'a', 'b', 'c'};
  for (uint32_t i = 0; i < 3; ++i) {
    sendData(u, i, abc + i, 1, base + 3u + i);
    checkStatus(u, ota::RECEIVING, ota::E_NONE, i + 1);
    // G13 (from the first hardware test): the image's last chunk always notifies.
    if (i == 2) checkNotify(u);
    else CHECK(!u.takeNotify());
  }
  CHECK(f.bytes == std::vector<uint8_t>(abc, abc + 3));
  CHECK(f.writeCalls == 3);
  command(u, 0x11, base + 6u);
  checkStatus(u, ota::VERIFYING, ota::E_NONE, 3);
  checkNotify(u);
  CHECK(f.endCalls == 0 && f.bootCalls == 0);
  CHECK(!u.restartDue(base + 6u));

  u.tick(false, base + 7u);
  checkStatus(u, ota::DONE, ota::E_NONE, 3);
  checkNotify(u);
  CHECK(!u.active());
  CHECK(f.endCalls == 1 && f.readCalls > 0 && f.bootCalls == 1);
  CHECK(f.abortCalls == 0 && f.misuse == 0);
  CHECK(f.readsPerByte.size() == 3);
  for (size_t i = 0; i < f.readsPerByte.size(); ++i)
    CHECK(f.readsPerByte[i] > 0);
  CHECK(!f.calls.empty() && f.calls.back() == F_BOOT);
  CHECK(!u.restartDue(base + 7u));
  CHECK(!u.restartDue(base + 1506u));
  CHECK(u.restartDue(base + 1507u));
  CHECK(u.restartDue(base + 1508u));
  u.tick(true, base + 1508u);
  CHECK(f.endCalls == 1 && f.bootCalls == 1);
  CHECK(!u.takeNotify());
}

void test_happy_and_wrap() {
  beginTest("T2_G3_G5_happy_path_and_exact_restart_boundary");
  happySequence(100);
  endTest();
  beginTest("G3_G5_time_wrap_happy_path_offset_2pow32_minus_8");
  happySequence(UINT32_C(0xFFFFFFF8));
  endTest();
}

void test_refusals() {
  const char *names[] = {
    "T2_G6_playing_refusal_erases_nothing",
    "T2_zero_size_refusal_erases_nothing",
    "T2_oversize_refusal_erases_nothing",
    "T2_unencrypted_refusal_erases_nothing",
    "G7_not_ready_refusal_erases_nothing",
    "T2_short_BEGIN_refusal_erases_nothing",
    "T2_long_BEGIN_refusal_erases_nothing"
  };
  const ota::Error errors[] = {
    ota::E_PLAYING, ota::E_SIZE, ota::E_SIZE, ota::E_NOT_ENCRYPTED,
    ota::E_NOT_READY, ota::E_BAD_COMMAND, ota::E_BAD_COMMAND
  };
  for (unsigned i = 0; i < 7; ++i) {
    beginTest(names[i]);
    FakeFlash f;
    ota::Updater u(f);
    std::vector<uint8_t> p = beginPacket(
        i == 1 ? 0 : i == 2 ? ota::SLOT_SIZE + 1u : 3);
    if (i == 4) f.valid = false;
    if (i == 5) p.resize(40);
    if (i == 6) p.push_back(0);
    u.takeNotify();
    u.control(i == 3 ? CLEAR_LINK : OWNER, &p[0], p.size(),
              i == 0, 100);
    checkError(u, errors[i]);
    CHECK(u.status().received == 0);
    checkNotify(u);
    u.tick(false, 101);
    checkError(u, errors[i]);
    CHECK(f.beginCalls == 0 && f.writeCalls == 0);
    CHECK(f.endCalls == 0 && f.readCalls == 0);
    CHECK(f.abortCalls == 0);
    checkNoCommit(f);
    endTest();
  }

  beginTest("T2_SLOT_SIZE_is_admitted_exactly");
  FakeFlash f;
  ota::Updater u(f);
  prepare(u, f, ota::SLOT_SIZE);
  command(u, 0x12);
  CHECK(f.abortCalls == 1);
  CHECK(f.misuse == 0);
  endTest();
}

void test_ownership() {
  for (unsigned phase = 0; phase < 3; ++phase) {
    for (unsigned peer = 0; peer < 2; ++peer) {
      char name[128];
      snprintf(name, sizeof(name),
               "G4_coordinator_nonowner_all_requests_phase_%u_%s",
               phase, peer == 0 ? "other_conn" : "reused_conn_generation");
      beginTest(name);
      FakeFlash f;
      ota::Updater u(f);
      sendBegin(u);
      if (phase >= 1) {
        u.tick(false, 101);
        sendAbc(u);
      }
      if (phase == 2) command(u, 0x11, 103);
      const ota::Link &intruder = peer == 0 ? OTHER : REUSED_ID;
      const ota::Status before = u.status();
      const std::vector<FlashCall> calls = f.calls;
      const std::vector<uint8_t> bytes = f.bytes;
      ota::Link who = {0, 0, false};
      ota::Error error = ota::E_NONE;
      CHECK(!u.takeRejection(who, error));
      CHECK(!u.owner(intruder));

      for (unsigned request = 0; request < 4; ++request) {
        if (request == 0) sendBegin(u, 3, 104, intruder);
        if (request == 1) {
          const uint8_t byte = 'x';
          sendData(u, before.received, &byte, 1, 105, intruder);
        }
        if (request == 2) command(u, 0x11, 106, intruder);
        if (request == 3) command(u, 0x12, 107, intruder);
        checkRejection(u, intruder);
        CHECK(sameStatus(u.status(), before));
        CHECK(u.owner(OWNER));
        CHECK(u.active());
        CHECK(f.calls == calls);
        CHECK(f.bytes == bytes);
      }
      u.linkDropped(intruder);
      CHECK(sameStatus(u.status(), before));
      CHECK(f.calls == calls);
      command(u, 0x12, 108);
      checkStatus(u, ota::IDLE, ota::E_NONE, 0);
      CHECK(f.abortCalls == (phase == 0 ? 0u : 1u));
      checkNoCommit(f);
      endTest();
    }
  }
}

void test_data_rules() {
  const char *names[] = {
    "T3_G4_offset_gap_aborts_E_OFFSET",
    "T3_G4_duplicate_offset_aborts_E_OFFSET",
    "T3_G4_zero_payload_aborts_E_SIZE",
    "T3_G4_509_byte_payload_aborts_E_SIZE",
    "T3_G4_payload_beyond_declared_size_aborts_E_SIZE",
    "T3_G4_large_offset_aborts_E_OFFSET"
  };
  for (unsigned i = 0; i < 6; ++i) {
    beginTest(names[i]);
    FakeFlash f;
    ota::Updater u(f);
    prepare(u, f, i == 3 ? 600 : 3);
    uint8_t payload[509];
    memset(payload, 'a', sizeof(payload));
    if (i == 1) sendData(u, 0, payload, 1);
    const unsigned writes = f.writeCalls;
    const size_t stored = f.bytes.size();
    uint32_t offset = i == 0 ? 1u : i == 5 ? UINT32_MAX : 0u;
    const size_t len = i == 2 ? 0 : i == 3 ? 509 : i == 4 ? 4 : 1;
    sendData(u, offset, payload, len, 103);
    checkError(u, i == 0 || i == 1 || i == 5
                      ? ota::E_OFFSET : ota::E_SIZE);
    CHECK(f.writeCalls == writes);
    CHECK(f.bytes.size() == stored);
    CHECK(f.abortCalls == 1);
    CHECK(!f.live);
    checkNoCommit(f);
    endTest();
  }

  for (unsigned preparing = 0; preparing < 2; ++preparing) {
    beginTest(preparing ? "G3_DATA_in_PREPARING_E_STATE_no_write"
                        : "T3_DATA_in_IDLE_E_STATE_no_write");
    FakeFlash f;
    ota::Updater u(f);
    if (preparing) sendBegin(u);
    const uint8_t a = 'a';
    sendData(u, 0, &a, 1);
    checkError(u, ota::E_STATE);
    u.tick(false, 103);
    CHECK(f.beginCalls == 0 && f.writeCalls == 0);
    CHECK(f.abortCalls == 0);
    checkNoCommit(f);
    endTest();
  }
}

void test_flash_and_verify_errors() {
  beginTest("G3_flash_begin_failure_E_FLASH_without_live_abort");
  {
    FakeFlash f;
    ota::Updater u(f);
    f.failBegin = true;
    sendBegin(u);
    u.tick(false, 101);
    checkError(u, ota::E_FLASH);
    CHECK(f.beginCalls == 1 && f.abortCalls == 0);
    command(u, 0x12);
    checkStatus(u, ota::IDLE, ota::E_NONE, 0);
    CHECK(f.abortCalls == 0);
    checkNoCommit(f);
  }
  endTest();

  beginTest("T3_flash_write_failure_E_FLASH_aborts_live_handle");
  {
    FakeFlash f;
    ota::Updater u(f);
    prepare(u, f);
    f.failWrite = true;
    sendAbc(u);
    checkError(u, ota::E_FLASH);
    CHECK(f.writeCalls == 1 && f.abortCalls == 1);
    CHECK(f.bytes.empty());
    CHECK(u.status().received == 0);
    checkNoCommit(f);
  }
  endTest();

  beginTest("G5_END_before_full_size_E_SIZE");
  {
    FakeFlash f;
    ota::Updater u(f);
    prepare(u, f);
    const uint8_t a = 'a';
    sendData(u, 0, &a, 1);
    command(u, 0x11, 103);
    checkError(u, ota::E_SIZE);
    CHECK(f.endCalls == 0 && f.abortCalls == 1);
    checkNoCommit(f);
  }
  endTest();

  beginTest("G5_transfer_hash_mismatch_E_HASH_before_end");
  {
    FakeFlash f;
    ota::Updater u(f);
    prepare(u, f);
    const uint8_t wrong[] = {'a', 'b', 'd'};
    sendData(u, 0, wrong, 3);
    command(u, 0x11, 103);
    u.tick(false, 104);
    checkError(u, ota::E_HASH);
    CHECK(f.endCalls == 0 && f.abortCalls == 1);
    CHECK(f.readCalls == 0);
    checkNoCommit(f);
  }
  endTest();

  const char *names[] = {
    "G3_G5_end_validate_failure_E_IMAGE_consumes_handle",
    "G3_G5_end_other_failure_E_FLASH_consumes_handle",
    "G5_readBack_failure_E_FLASH_no_boot",
    "G5_stored_byte_corruption_E_HASH_no_boot",
    "G5_setBootPartition_failure_E_FLASH_no_DONE"
  };
  for (unsigned i = 0; i < 5; ++i) {
    beginTest(names[i]);
    FakeFlash f;
    ota::Updater u(f);
    verifyReady(u, f);
    if (i == 0) f.endResult = 1;
    if (i == 1) f.endResult = 2;
    if (i == 2) f.failRead = true;
    if (i == 3) {
      f.corruptOnEnd = true;
      f.corruptOffset = 1;
    }
    if (i == 4) f.failBoot = true;
    u.tick(false, 104);
    checkError(u, i == 0 ? ota::E_IMAGE :
                  i == 3 ? ota::E_HASH : ota::E_FLASH);
    CHECK(f.endCalls == 1);
    CHECK(f.abortCalls == 0);   // end() already consumed the handle.
    CHECK(!f.live);
    CHECK(f.bootCalls == (i == 4 ? 1u : 0u));
    if (i < 2) CHECK(f.readCalls == 0);
    else CHECK(f.readCalls > 0);
    CHECK(!u.restartDue(100000));
    command(u, 0x12, 105);
    checkStatus(u, ota::IDLE, ota::E_NONE, 0);
    CHECK(f.abortCalls == 0);
    CHECK(f.misuse == 0);
    endTest();
  }
}

void test_cancel_and_disconnect() {
  for (unsigned dropped = 0; dropped < 2; ++dropped) {
    for (unsigned phase = 0; phase < 3; ++phase) {
      char name[100];
      snprintf(name, sizeof(name), "G5_%s_before_commit_phase_%u",
               dropped ? "owner_disconnect" : "owner_ABORT", phase);
      beginTest(name);
      FakeFlash f;
      ota::Updater u(f);
      sendBegin(u);
      if (phase >= 1) {
        u.tick(false, 101);
        sendAbc(u);
      }
      if (phase == 2) command(u, 0x11, 103);
      u.takeNotify();
      if (dropped) u.linkDropped(OWNER);
      else command(u, 0x12, 104);
      checkStatus(u, ota::IDLE, ota::E_NONE, 0);
      checkNotify(u);
      CHECK(!u.active());
      CHECK(!u.owner(OWNER));
      CHECK(f.abortCalls == (phase == 0 ? 0u : 1u));
      CHECK(f.endCalls == 0);
      u.tick(false, 105);
      CHECK(f.beginCalls == (phase == 0 ? 0u : 1u));
      checkNoCommit(f);
      // A new owner starts at zero after cancellation.
      sendBegin(u, 3, 106, OTHER);
      checkStatus(u, ota::PREPARING, ota::E_NONE, 0);
      CHECK(u.owner(OTHER));
      command(u, 0x12, 107, OTHER);
      endTest();
    }
  }

  beginTest("G5_ABORT_in_IDLE_is_OK_noop");
  FakeFlash f;
  ota::Updater u(f);
  command(u, 0x12);
  checkStatus(u, ota::IDLE, ota::E_NONE, 0);
  CHECK(f.abortCalls == 0 && f.beginCalls == 0);
  checkNoCommit(f);
  endTest();
}

void test_done_is_committed() {
  beginTest("G5_DONE_survives_commands_disconnect_overflow_and_audio");
  FakeFlash f;
  ota::Updater u(f);
  verifyReady(u, f);
  u.tick(false, 104);
  checkStatus(u, ota::DONE, ota::E_NONE, 3);
  const std::vector<FlashCall> calls = f.calls;

  const uint8_t commands[] = {0x11, 0x12, 0x13, 0xFF};
  for (size_t i = 0; i < sizeof(commands); ++i) {
    command(u, commands[i], 105 + uint32_t(i));
    checkStatus(u, ota::DONE, ota::E_STATE, 3);
    CHECK(f.calls == calls);
  }
  sendBegin(u, 3, 110);
  checkStatus(u, ota::DONE, ota::E_STATE, 3);
  sendAbc(u, 111);
  checkStatus(u, ota::DONE, ota::E_STATE, 3);
  u.linkDropped(OWNER);
  u.linkDropped(OTHER);
  u.overflow(OWNER);
  u.tick(true, 112);
  CHECK(u.status().state == ota::DONE);
  CHECK(u.status().received == 3);
  CHECK(f.calls == calls);
  CHECK(!u.restartDue(1603));
  CHECK(u.restartDue(1604));
  CHECK(u.restartDue(1605));
  CHECK(f.abortCalls == 0 && f.misuse == 0);
  endTest();
}

void test_audio_and_overflow() {
  for (unsigned phase = 0; phase < 3; ++phase) {
    char name[96];
    snprintf(name, sizeof(name), "G6_audio_starts_before_commit_phase_%u", phase);
    beginTest(name);
    FakeFlash f;
    ota::Updater u(f);
    sendBegin(u);
    if (phase >= 1) {
      u.tick(false, 101);
      sendAbc(u);
    }
    if (phase == 2) command(u, 0x11, 103);
    u.takeNotify();
    u.tick(true, 104);
    checkError(u, ota::E_PLAYING);
    checkNotify(u);
    CHECK(f.abortCalls == (phase == 0 ? 0u : 1u));
    CHECK(f.beginCalls == (phase == 0 ? 0u : 1u));
    CHECK(f.endCalls == 0);
    checkNoCommit(f);
    endTest();
  }

  beginTest("G2_owner_queue_overflow_E_OVERFLOW");
  FakeFlash f;
  ota::Updater u(f);
  prepare(u, f);
  u.takeNotify();
  u.overflow(OWNER);
  checkError(u, ota::E_OVERFLOW);
  checkNotify(u);
  CHECK(f.abortCalls == 1);
  checkNoCommit(f);
  endTest();
}

void timeoutSequence(uint32_t base) {
  {
    FakeFlash f;
    ota::Updater u(f);
    prepare(u, f, 3, base);
    // Accepted DATA establishes an unambiguous last-traffic timestamp.
    const uint8_t a = 'a';
    sendData(u, 0, &a, 1, base + 10u);
    u.tick(false, base + 60009u);
    checkStatus(u, ota::RECEIVING, ota::E_NONE, 1);
    CHECK(f.abortCalls == 0);
    u.tick(false, base + 60010u);
    checkError(u, ota::E_TIMEOUT);
    CHECK(f.abortCalls == 1);
    u.tick(false, base + 60011u);
    CHECK(f.abortCalls == 1);
    checkNoCommit(f);
  }
  {
    FakeFlash f;
    ota::Updater u(f);
    prepare(u, f, 3, base);
    const uint8_t a = 'a', b = 'b';
    sendData(u, 0, &a, 1, base + 10u);
    sendData(u, 1, &b, 1, base + 60009u);
    u.tick(false, base + 60010u);
    checkStatus(u, ota::RECEIVING, ota::E_NONE, 2);
    u.tick(false, base + 120008u);
    checkStatus(u, ota::RECEIVING, ota::E_NONE, 2);
    u.tick(false, base + 120009u);
    checkError(u, ota::E_TIMEOUT);
    CHECK(f.abortCalls == 1);
    checkNoCommit(f);
  }
  {
    FakeFlash f;
    ota::Updater u(f);
    prepare(u, f, 3, base);
    const uint8_t a = 'a';
    sendData(u, 0, &a, 1, base + 10u);
    command(u, 0x11, base + 60009u, OTHER);
    checkRejection(u, OTHER);
    checkStatus(u, ota::RECEIVING, ota::E_NONE, 1);
    u.tick(false, base + 60010u);
    checkError(u, ota::E_TIMEOUT);
    CHECK(f.abortCalls == 1);
    checkNoCommit(f);
  }
}

void test_timeout_and_wrap() {
  CHECK(ota::RECEIVE_TIMEOUT_MS == 60000);
  CHECK(ota::RESTART_DELAY_MS == 1500);
  beginTest("G3_exact_timeout_owner_traffic_reset_nonowner_cannot_extend");
  timeoutSequence(100);
  endTest();
  beginTest("G3_timeout_and_traffic_reset_across_uint32_wrap");
  timeoutSequence(UINT32_C(0xFFFF8AD0));
  endTest();
}

void test_error_lifetime() {
  beginTest("G3_ERROR_code_persists_until_owner_ABORT");
  {
    FakeFlash f;
    ota::Updater u(f);
    prepare(u, f);
    u.overflow(OWNER);
    checkError(u, ota::E_OVERFLOW);
    u.takeNotify();
    u.tick(false, 100000);
    command(u, 0x11, 100001);
    sendAbc(u, 100002);
    command(u, 0xFF, 100003);
    checkError(u, ota::E_OVERFLOW);
    CHECK(f.abortCalls == 1);
    command(u, 0x12, 100004);
    checkStatus(u, ota::IDLE, ota::E_NONE, 0);
    checkNotify(u);
    CHECK(f.abortCalls == 1);
    checkNoCommit(f);
  }
  endTest();

  beginTest("G3_admitted_BEGIN_clears_ERROR_and_received");
  {
    FakeFlash f;
    ota::Updater u(f);
    prepare(u, f);
    const uint8_t a = 'a';
    sendData(u, 0, &a, 1);
    sendData(u, 0, &a, 1, 103);
    checkError(u, ota::E_OFFSET);
    sendBegin(u, 3, 104, OTHER);
    checkStatus(u, ota::PREPARING, ota::E_NONE, 0);
    CHECK(u.owner(OTHER));
    CHECK(!u.owner(OWNER));
    CHECK(f.beginCalls == 1);
    u.tick(false, 105);
    checkStatus(u, ota::RECEIVING, ota::E_NONE, 0);
    CHECK(f.beginCalls == 2);
    CHECK(f.bytes.empty());
    command(u, 0x12, 106, OTHER);
    CHECK(f.abortCalls == 2);
    checkNoCommit(f);
  }
  endTest();

  beginTest("T2_coordinator_refusal_from_ERROR_erases_nothing");
  {
    FakeFlash f;
    ota::Updater u(f);
    sendBegin(u, 3, 100, OWNER, true);
    checkError(u, ota::E_PLAYING);
    // Repeating the same refusal also exercises admission from ERROR.
    sendBegin(u, 3, 101, OWNER, true);
    checkError(u, ota::E_PLAYING);
    u.tick(false, 102);
    CHECK(f.beginCalls == 0 && f.abortCalls == 0);
    checkNoCommit(f);
  }
  endTest();
}

void test_confirm_and_bad_control() {
  beginTest("G8_encrypted_CONFIRM_sets_confirmed_unencrypted_does_not");
  {
    FakeFlash f;
    ota::Updater u(f);
    CHECK(!u.confirmed());
    command(u, 0x13, 100, CLEAR_LINK);
    CHECK(!u.confirmed());
    command(u, 0x13, 101, OTHER);
    CHECK(u.confirmed());
    command(u, 0x13, 102, CLEAR_LINK);
    CHECK(u.confirmed());
    CHECK(f.beginCalls == 0 && f.writeCalls == 0);
    CHECK(f.endCalls == 0 && f.abortCalls == 0);
    checkNoCommit(f);
  }
  endTest();

  const char *names[] = {
    "T2_empty_control_E_BAD_COMMAND",
    "T2_unknown_control_E_BAD_COMMAND",
    "T2_wrong_END_length_E_BAD_COMMAND",
    "T2_wrong_ABORT_length_E_BAD_COMMAND",
    "T2_G8_wrong_CONFIRM_length_E_BAD_COMMAND"
  };
  for (unsigned i = 0; i < 5; ++i) {
    beginTest(names[i]);
    FakeFlash f;
    ota::Updater u(f);
    uint8_t p[] = {0xFF, 0};
    if (i == 2) p[0] = 0x11;
    if (i == 3) p[0] = 0x12;
    if (i == 4) p[0] = 0x13;
    const size_t len = i == 0 ? 0 : i == 1 ? 1 : 2;
    u.control(OWNER, p, len, false, 100);
    checkError(u, ota::E_BAD_COMMAND);
    CHECK(!u.confirmed());
    u.tick(false, 101);
    CHECK(f.beginCalls == 0 && f.abortCalls == 0);
    checkNoCommit(f);
    endTest();
  }
}

void test_notifications() {
  beginTest("G2_G3_notify_each_transition_and_every_four_DATA_chunks");
  CHECK(ota::NOTIFY_EVERY_CHUNKS == 4);
  FakeFlash f;
  ota::Updater u(f);
  u.takeNotify();
  CHECK(!u.takeNotify());
  sendBegin(u, 12);
  checkNotify(u);
  u.tick(false, 101);
  checkNotify(u);
  u.tick(false, 102);
  CHECK(!u.takeNotify());

  const uint8_t a = 'a';
  for (uint32_t i = 0; i < 8; ++i) {
    sendData(u, i, &a, 1, 103 + i);
    CHECK(u.status().received == i + 1);
    if ((i + 1) % 4 == 0) checkNotify(u);
    else CHECK(!u.takeNotify());
  }
  sendData(u, 8, &a, 1, 111);
  CHECK(!u.takeNotify());
  command(u, 0x12, 112);
  checkStatus(u, ota::IDLE, ota::E_NONE, 0);
  checkNotify(u);

  // Admission resets the partial four-chunk notification count.
  sendBegin(u, 12, 113);
  checkNotify(u);
  u.tick(false, 114);
  checkNotify(u);
  for (uint32_t i = 0; i < 4; ++i) {
    sendData(u, i, &a, 1, 115 + i);
    if (i == 3) checkNotify(u);
    else CHECK(!u.takeNotify());
  }
  u.overflow(OWNER);
  checkError(u, ota::E_OVERFLOW);
  checkNotify(u);
  u.tick(false, 200);
  CHECK(!u.takeNotify());
  CHECK(f.abortCalls == 2);
  checkNoCommit(f);
  endTest();
}

// Added after the first hardware test (2026-12-22): the last chunk always notifies, even when it does not complete
// a group of NOTIFY_EVERY_CHUNKS, so the client sees 100% and sends END.
void test_last_chunk_notifies() {
  beginTest("G2_last_chunk_of_the_image_always_notifies");
  FakeFlash f;
  ota::Updater u(f);
  prepare(u, f, 6);
  u.takeNotify();
  const uint8_t a = 'a';
  for (uint32_t i = 0; i < 6; ++i) {
    sendData(u, i, &a, 1, 103 + i);
    if (i == 3 || i == 5) checkNotify(u);   // after the 4th chunk, and after the last (6th)
    else CHECK(!u.takeNotify());
  }
  CHECK(u.status().received == 6);
  endTest();
}

void test_large_transfer() {
  beginTest("T3_G4_G5_508_byte_chunks_full_readback_literal_million_a_hash");
  CHECK(ota::MAX_PAYLOAD == 508);
  CHECK(ota::SLOT_SIZE == 0x1E0000u);
  FakeFlash f;
  ota::Updater u(f);
  const uint32_t size = 1000000;
  prepare(u, f, size, 100, MILLION_A_SHA);
  uint8_t payload[508];
  memset(payload, 'a', sizeof(payload));
  uint32_t offset = 0;
  unsigned chunks = 0;
  while (offset < size) {
    size_t n = sizeof(payload);
    if (n > size - offset) n = size - offset;
    sendData(u, offset, payload, n, 102u + chunks);
    offset += uint32_t(n);
    ++chunks;
    checkStatus(u, ota::RECEIVING, ota::E_NONE, offset);
  }
  CHECK(f.writeCalls == chunks);
  CHECK(f.bytes.size() == size);
  for (size_t i = 0; i < f.bytes.size(); ++i) CHECK(f.bytes[i] == 'a');
  command(u, 0x11, 102u + chunks);
  checkStatus(u, ota::VERIFYING, ota::E_NONE, size);
  u.tick(false, 103u + chunks);
  checkStatus(u, ota::DONE, ota::E_NONE, size);
  CHECK(f.endCalls == 1 && f.bootCalls == 1);
  CHECK(f.abortCalls == 0 && f.misuse == 0);
  CHECK(f.readsPerByte.size() == size);
  for (size_t i = 0; i < f.readsPerByte.size(); ++i)
    CHECK(f.readsPerByte[i] > 0);
  endTest();
}

void test_waits_for_a_call() {
  beginTest("G16_waits_for_the_end_of_a_call");
  const uint32_t starts[] = {100u, 0xFFFFF000u};  // the second one wraps during the wait
  for (int i = 0; i < 2; ++i) {
    const uint32_t base = starts[i];
    for (int ends = 0; ends < 2; ++ends) {  // 1: the call ends; 0: it never does
      FakeFlash f;
      ota::Updater u(f);
      sendBegin(u, 3, base);
      u.takeNotify();
      u.tick(false, base, true);
      u.tick(false, base + 15999u, true);
      checkStatus(u, ota::PREPARING, ota::E_NONE, 0);
      CHECK(u.active() && f.beginCalls == 0 && !u.takeNotify());
      u.tick(false, base + (ends ? 5000u : 16000u), !ends);
      checkStatus(u, ota::RECEIVING, ota::E_NONE, 0);
      checkNotify(u);
      CHECK(f.beginCalls == 1);
      u.tick(false, base + 16001u, true);  // only PREPARING waits
      const uint8_t x = 'x';
      sendData(u, 0, &x, 1, base + 16002u);
      checkStatus(u, ota::RECEIVING, ota::E_NONE, 1);
    }
    for (int what = 0; what < 3; ++what) {  // nothing is lost while it waits
      FakeFlash f;
      ota::Updater u(f);
      sendBegin(u, 3, base);
      u.tick(false, base, true);
      if (what == 0) command(u, 0x12, base + 1u);
      if (what == 1) u.linkDropped(OWNER);
      if (what == 2) u.tick(true, base + 1u, true);
      checkStatus(u, what == 2 ? ota::ERROR : ota::IDLE, what == 2 ? ota::E_PLAYING : ota::E_NONE, 0);
      u.tick(false, base + 2u, false);
      CHECK(!u.active() && f.beginCalls == 0 && f.abortCalls == 0);
    }
  }
  endTest();
}

// G18: a transfer cut by its link leaves nothing behind, and the next one starts at 0 on the new link.
void test_starts_over_after_a_drop() {
  beginTest("G18_OV1_drop_discards_the_image_and_a_new_link_starts_at_0");
  FakeFlash f;
  ota::Updater u(f);
  prepare(u, f, 3);
  const ota::Link before = OWNER;
  ota::Link after = OWNER;
  after.generation = before.generation + 1;
  const uint8_t abc[3] = { 'a', 'b', 'c' };
  sendData(u, 0, abc, 2, 103);
  checkStatus(u, ota::RECEIVING, ota::E_NONE, 2);

  // The phone is back before the badge has noticed the end of the old link: refused, and nothing changes
  uint8_t begin[41] = { 0x10, 3 };
  decodeDigest("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", begin + 5);
  u.control(after, begin, sizeof(begin), false, 104);
  checkRejection(u, after);
  checkStatus(u, ota::RECEIVING, ota::E_NONE, 2);

  u.linkDropped(before);
  checkStatus(u, ota::IDLE, ota::E_NONE, 0);
  CHECK(f.abortCalls == 1 && f.bootCalls == 0 && !u.active());

  u.control(after, begin, sizeof(begin), false, 105);
  u.tick(false, 106);
  checkStatus(u, ota::RECEIVING, ota::E_NONE, 0);
  uint8_t chunk[7] = { 0, 0, 0, 0, 'a', 'b', 'c' };
  u.data(after, chunk, sizeof(chunk), 107);
  u.linkDropped(before);  // late news of the old link
  checkStatus(u, ota::RECEIVING, ota::E_NONE, 3);
  const uint8_t end = 0x11;
  u.control(after, &end, 1, false, 108);
  u.tick(false, 109);
  checkStatus(u, ota::DONE, ota::E_NONE, 3);
  CHECK(f.beginCalls == 2 && f.bootCalls == 1 && f.misuse == 0);
  endTest();
}

void test_quiet_watch() {
  beginTest("G19_OV4_one_line_per_second_of_quiet");
  const uint32_t starts[2] = { 5000u, 0xFFFFFF00u };
  for (int i = 0; i < 2; ++i) {
    const uint32_t t = starts[i];
    ota::QuietWatch w;
    w.begin(t);
    CHECK(!w.look(t, t) && !w.look(t, t + 999u));
    CHECK(w.look(t, t + 1000u) && !w.look(t, t + 1001u) && !w.look(t, t + 1999u));
    CHECK(w.look(t, t + 2000u) && w.longestMs() == 2000u);
    CHECK(!w.look(t + 2500u, t + 2500u) && w.longestMs() == 2500u && w.lastMs() == t + 2500u);
    CHECK(!w.look(t + 2600u, t + 2599u));               // arrived after the clock was read
    CHECK(!w.look(t + 2600u, t + 3599u) && w.look(t + 2600u, t + 3600u));
    CHECK(w.look(t + 2600u, t + 8700u) && !w.look(t + 2600u, t + 8701u));  // loop() was late: one line, not six
    CHECK(w.longestMs() == 6101u);
    w.begin(t + 9000u);
    CHECK(w.longestMs() == 0 && !w.look(t + 2600u, t + 9001u));
  }
  endTest();
}

// The badge as the wait sees it: a clock, a link, packets that the phone acknowledges at a given time, and Bluedroid's
// task, which answers in order after a while
struct FakeSends : public ota::SendSource {
  struct Coming { uint32_t at; ota::SendLook look; };
  uint32_t now = 0xFFFFFFF0u;     // the clock wraps during the test
  uint32_t start = now;
  uint32_t ackedAt = 0;           // ms after start; until then one packet is under way
  uint32_t stuckFrom = NEVER;     // requests from then on get no answer
  uint32_t answerMs = 0;
  uint32_t dropAt = NEVER;        // the link of `conn` goes down
  uint16_t dropConn = 0;
  uint16_t inHost = 9;
  int asked = 0;
  ota::LinkTable links;
  ota::Link owner = { 0, 1, true };
  std::vector<Coming> coming;
  static const uint32_t NEVER = 0xFFFFFFFFu;
  FakeSends() { links.up(0); }
  uint32_t age() const { return now - start; }
  uint16_t inController() const { return age() < ackedAt ? 9 : 10; }
  bool ask(uint32_t number) override {
    asked++;
    if (age() < stuckFrom) coming.push_back({ age() + answerMs, { number, inController(), inHost } });
    return true;
  }
  ota::SendLook answer() override {
    ota::SendLook last = {};
    for (Coming &c : coming) if (c.at <= age()) last = c.look;
    return last;
  }
  bool linkGone() override {
    if (age() >= dropAt) links.down(dropConn);
    return !links.alive(owner);
  }
  uint32_t nowMs() override { return now; }
  void pause() override { now++; }
};
const uint32_t FakeSends::NEVER;

void test_wait_before_erase() {
  beginTest("G22_OV15_which_chunk_erases");
  {
    CHECK(ota::erasesSector(0, 505) && !ota::erasesSector(505, 505) && !ota::erasesSector(3535, 505) && ota::erasesSector(4040, 505));
    CHECK(ota::erasesSector(3591, 505) && ota::erasesSector(4096, 505));
    int erases = 0;
    for (uint32_t chunk = 0; chunk < 330; ++chunk) {
      if (!ota::erasesSector(chunk * 505, 505)) continue;
      if ((erases >= 1 && erases <= 9) || erases == 37) CHECK(chunk % 4 == 0);
      if (erases >= 10 && erases <= 18) CHECK(chunk % 4 == 1);
      erases++;
    }
    CHECK(erases == 41);
  }
  endTest();

  beginTest("G22_OV16_wait_for_unsent_packets");
  {
    typedef ota::SendWait W;
    for (int host = 0; host < 2; ++host) {
      W w;
      w.look(10, 9);
      CHECK(w.answer(0) == W::GO && w.unsent() == 0);
      w.look(host ? 10 : 9, host ? 8 : 9);
      CHECK(w.unsent() == 1 && w.answer(0) == W::WAIT && w.answer(299) == W::WAIT && w.answer(300) == W::GIVE_UP);
      CHECK(w.answer(0) == W::GO);                       // lost: it does not hold back the next erase
      w.look(host ? 10 : 8, host ? 7 : 9);
      CHECK(w.unsent() == 2 && w.answer(0) == W::WAIT);
      w.look(10, 9);
      CHECK(w.answer(0) == W::GO);
      w.look(9, 9);
      CHECK(w.answer(0) == W::WAIT && w.answer(300) == W::GIVE_UP && w.answer(0) == W::GO);
    }
    W w;
    w.look(9, 9);
    CHECK(w.answer(0) == W::GO);                         // the first look finds one under way and cannot know it
    w.look(10, 9);
    w.look(9, 9);
    CHECK(w.answer(0) == W::WAIT);
  }
  {
    // A second transfer: the host lost a place with the last link. No packet, no wait.
    FakeSends s;
    ota::SendWait w;
    w.begin(s);
    s.inHost = 8;
    w.begin(s);
    CHECK(w.unsent() == 0 && w.answer(0) == ota::SendWait::GO);
    w.look(10, 7);
    CHECK(w.unsent() == 1 && w.answer(0) == ota::SendWait::WAIT);
    s.ackedAt = FakeSends::NEVER;                        // the controller's places are known since the start
    w.begin(s);
    CHECK(w.unsent() == 1 && w.answer(0) == ota::SendWait::WAIT);
    w.beforeErase(s);                                    // lost in the transfer before, on the same link: one wait, not two
    w.beforeErase(s);
    CHECK(w.tally().erases == 2 && w.tally().waits == 1 && w.tally().givenUp == 1 && w.tally().totalMs == 300);
    w.begin(s);
    CHECK(w.tally().erases == 0 && w.tally().totalMs == 0 && w.answer(0) == ota::SendWait::WAIT);
  }
  endTest();

  beginTest("G22_OV18_the_wait_always_ends");
  {
    ota::SendWait w;
    FakeSends s;
    w.begin(s);
    w.beforeErase(s);                                    // nothing under way
    CHECK(s.age() == 0 && w.tally().erases == 1 && w.tally().waits == 0 && s.asked == 2);
    s.ackedAt = 12;
    w.beforeErase(s);
    CHECK(s.age() == 12 && w.tally().waits == 1 && w.tally().totalMs == 12 && w.tally().givenUp == 0);
    s.ackedAt = 0xFFFFFFFFu;                             // never acknowledged
    w.beforeErase(s);
    CHECK(s.age() == 312 && w.tally().longestMs == 300 && w.tally().totalMs == 312 && w.tally().givenUp == 1);
    w.beforeErase(s);
    CHECK(s.age() == 312 && w.tally().erases == 4 && w.tally().waits == 2);
  }
  {
    ota::SendWait w;                                     // the link goes away during the wait
    FakeSends s;
    w.begin(s);
    s.ackedAt = 0xFFFFFFFFu;
    s.dropAt = 40;
    w.beforeErase(s);
    CHECK(s.age() == 40 && w.tally().givenUp == 0 && w.tally().longestMs == 40);
  }
  for (uint32_t from : { 0u, 100u }) {                   // Bluedroid's task does not answer, from the start or during a wait
    ota::SendWait w;
    FakeSends s;
    w.begin(s);
    s.ackedAt = 0xFFFFFFFFu;
    s.stuckFrom = from;
    w.beforeErase(s);
    CHECK(s.age() == 300 && w.tally().longestMs == 300 && w.tally().waits == 1 && w.tally().givenUp == 1);
    FakeSends stuck;
    stuck.stuckFrom = 0;
    w.begin(stuck);
    CHECK(stuck.age() == ota::SEND_FIRST_LOOK_MS);
  }
  {
    ota::SendWait w;                                     // the link goes away while Bluedroid's task does not answer
    FakeSends s;
    w.begin(s);
    s.stuckFrom = 0;
    s.dropAt = 40;
    w.beforeErase(s);
    CHECK(s.age() == 40 && w.tally().waits == 1 && w.tally().givenUp == 0);
  }
  endTest();

  beginTest("G22_OV19_only_the_answer_to_this_request_counts");
  {
    ota::SendWait w;
    FakeSends s;
    w.begin(s);
    s.answerMs = 25;                                     // later than BEGIN waits: "all free" arrives during the first erase
    w.begin(s);
    CHECK(s.age() == 20);
    s.answerMs = 10;
    s.ackedAt = 50;
    w.beforeErase(s);
    CHECK(s.age() >= 50 && s.age() <= 71 && w.tally().waits == 1 && w.tally().givenUp == 0);
  }
  endTest();

  beginTest("G22_OV20_the_link_of_this_transfer");
  {
    // The first owner's link drops, and a phone that is already connected begins. Nobody has looked in between.
    ota::SendWait w;
    FakeSends s;
    s.links.up(1);
    w.begin(s);
    s.links.down(0);
    CHECK(s.linkGone());
    s.owner = { 1, 1, true };
    w.begin(s);
    s.ackedAt = 30;
    w.beforeErase(s);
    CHECK(s.age() == 30 && w.tally().waits == 1);
  }
  {
    // The old owner's link drops during the new transfer's wait: it goes on. The new owner's drop ends it.
    for (uint16_t conn = 0; conn < 2; ++conn) {
      ota::SendWait w;
      FakeSends s;
      s.links.up(1);
      s.owner = { 1, 1, true };
      w.begin(s);
      s.ackedAt = 30;
      s.dropConn = conn;
      s.dropAt = 10;
      w.beforeErase(s);
      CHECK(s.age() == (conn ? 10u : 30u));
    }
  }
  {
    ota::LinkTable t;                                    // a conn_id that is used again is another link
    t.up(0);
    const ota::Link first = { 0, t.generation(0), true };
    CHECK(t.alive(first) && !t.alive({ 1, 0, true }));
    t.down(0);
    CHECK(!t.alive(first));
    t.up(0);
    CHECK(!t.alive(first) && t.alive({ 0, t.generation(0), true }));
  }
  endTest();
}

} // namespace

int main() {
  test_sha256();
  test_layouts();
  test_happy_and_wrap();
  test_refusals();
  test_ownership();
  test_data_rules();
  test_flash_and_verify_errors();
  test_cancel_and_disconnect();
  test_done_is_committed();
  test_audio_and_overflow();
  test_timeout_and_wrap();
  test_error_lifetime();
  test_confirm_and_bad_control();
  test_notifications();
  test_large_transfer();
  test_last_chunk_notifies();
  test_waits_for_a_call();
  test_starts_over_after_a_drop();
  test_quiet_watch();
  test_wait_before_erase();

  printf("%d passed, %d failed\n", g_passed, g_failed);
  return g_failed > 0 ? 1 : 0;
}
