// HELLO timing and packet headers, mirroring the HELLO cases of WirelessCAN's
// src/core/src/gateway.rs tests.
#include <unity.h>

#include "wireless_can/announcer.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

static AnnouncerConfig config() {
  AnnouncerConfig c;
  c.networkId = 0x5EED0001;
  c.bootId = 0xBEEF;
  c.role = Role::Monitor;
  c.nodeId = 0;
  c.swMajor = 0;
  c.swMinor = 3;
  return c;
}

static Packet decoded(const uint8_t *b, size_t len) {
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(b, len, p)));
  return p;
}

static void test_says_hello_at_boot_and_every_second() {
  Announcer a;
  a.begin(config(), 5000000);
  uint8_t out[MAX_PAYLOAD];
  size_t n = a.poll(5000000, out);
  TEST_ASSERT_EQUAL_UINT(HELLO_LEN, n);
  Packet p = decoded(out, n);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Kind::Hello), static_cast<uint8_t>(p.header.kind));
  TEST_ASSERT_EQUAL_HEX32(0x5EED0001, p.header.networkId);
  TEST_ASSERT_EQUAL_HEX16(0xBEEF, p.header.bootId);
  TEST_ASSERT_EQUAL_UINT16(0, p.header.seq);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::Monitor), static_cast<uint8_t>(p.hello.role));
  TEST_ASSERT_EQUAL_UINT8(3, p.hello.swMinor);
  TEST_ASSERT_EQUAL_UINT16(MAX_PAYLOAD, p.hello.maxPayload);
  TEST_ASSERT_EQUAL_UINT32(0, p.hello.uptimeS);

  TEST_ASSERT_EQUAL_UINT(0, a.poll(5000000 + HELLO_INTERVAL_US - 1, out));
  TEST_ASSERT_EQUAL_UINT64(5000000 + HELLO_INTERVAL_US, a.nextDueUs());
  n = a.poll(5000000 + HELLO_INTERVAL_US, out);
  p = decoded(out, n);
  TEST_ASSERT_EQUAL_UINT16(1, p.header.seq);
  TEST_ASSERT_EQUAL_UINT32(1, p.hello.uptimeS);
}

static void test_answers_a_new_peer_at_once() {
  Announcer a;
  a.begin(config(), 0);
  uint8_t out[MAX_PAYLOAD];
  a.poll(0, out);
  a.helloSoon();
  TEST_ASSERT_EQUAL_UINT64(0, a.nextDueUs());
  TEST_ASSERT_EQUAL_UINT(HELLO_LEN, a.poll(500, out));
  TEST_ASSERT_EQUAL_UINT(0, a.poll(600, out));
  TEST_ASSERT_EQUAL_UINT64(500 + HELLO_INTERVAL_US, a.nextDueUs());
}

static void test_a_new_network_id_is_announced_at_once() {
  Announcer a;
  a.begin(config(), 0);
  uint8_t out[MAX_PAYLOAD];
  a.poll(0, out);
  a.setNetworkId(42);
  const size_t n = a.poll(10, out);
  TEST_ASSERT_EQUAL_UINT32(42, decoded(out, n).header.networkId);
}

static void test_one_sequence_for_every_kind() {
  Announcer a;
  a.begin(config(), 0);
  uint8_t out[MAX_PAYLOAD];
  a.poll(0, out);
  const Header h = a.nextHeader(Kind::Frames, 0x1234567890ULL);
  TEST_ASSERT_EQUAL_UINT16(1, h.seq);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Kind::Frames), static_cast<uint8_t>(h.kind));
  TEST_ASSERT_EQUAL_HEX32(0x34567890, h.timeUs);  // wraps to 32 bits
  const size_t n = a.poll(HELLO_INTERVAL_US, out);
  TEST_ASSERT_EQUAL_UINT16(2, decoded(out, n).header.seq);
}

static void test_sequence_wraps() {
  Announcer a;
  a.begin(config(), 0);
  for (unsigned i = 0; i < 0xFFFF; i++) {
    a.nextHeader(Kind::Frames, 0);
  }
  TEST_ASSERT_EQUAL_UINT16(0xFFFF, a.nextHeader(Kind::Frames, 0).seq);
  TEST_ASSERT_EQUAL_UINT16(0, a.nextHeader(Kind::Frames, 0).seq);
}

static void test_a_clock_going_backwards_sends_nothing_early() {
  Announcer a;
  a.begin(config(), 5000000);
  uint8_t out[MAX_PAYLOAD];
  a.poll(5000000, out);
  TEST_ASSERT_EQUAL_UINT(0, a.poll(1000000, out));
}

static void test_uptime_before_start_is_zero() {
  Announcer a;
  a.begin(config(), 5000000);
  uint8_t out[MAX_PAYLOAD];
  const size_t n = a.poll(1000000, out);
  TEST_ASSERT_EQUAL_UINT32(0, decoded(out, n).hello.uptimeS);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_says_hello_at_boot_and_every_second);
  RUN_TEST(test_answers_a_new_peer_at_once);
  RUN_TEST(test_a_new_network_id_is_announced_at_once);
  RUN_TEST(test_one_sequence_for_every_kind);
  RUN_TEST(test_sequence_wraps);
  RUN_TEST(test_a_clock_going_backwards_sends_nothing_early);
  RUN_TEST(test_uptime_before_start_is_zero);
  return UNITY_END();
}
