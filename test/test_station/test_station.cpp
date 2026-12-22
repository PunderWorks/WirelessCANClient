// The station in the roles a gateway doesn't cover: a monitor and an air
// node, which use it without a wire.
#include <string.h>
#include <unity.h>

#include <vector>

#include "wireless_can/station.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

static const uint32_t NET = 0x5EED0001;
static const uint32_t MY_BOOT = 0xAAAA0001;
static const uint32_t PEER_BOOT = 0xBBBB0002;

static Key key() {
  Key k;
  memset(k.b, 0x24, sizeof k.b);
  return k;
}

static Mac peerMac() {
  Mac m;
  m.b[0] = 0x02;
  m.b[5] = 9;
  return m;
}

static StationConfig config(Role role) {
  StationConfig c;
  c.networkId = NET;
  c.key = key();
  c.bootId = MY_BOOT;
  c.role = role;
  c.nodeId = role == Role::Monitor ? 0 : 45;
  c.swMajor = 1;
  c.swMinor = 3;
  return c;
}

static Receiver peerReceiver() {
  Receiver r;
  r.networkId = NET;
  r.key = key();
  r.bootId = PEER_BOOT;
  return r;
}

struct Collect : StationListener {
  std::vector<ReceivedFrame> frames;
  void onAirFrame(const ReceivedFrame &rf) override { frames.push_back(rf); }
};

// A gateway peer's packets for this station.
static uint32_t peerSeq = 0;

static void hearHello(Station &s, uint64_t now) {
  Header h;
  h.kind = Kind::Hello;
  h.networkId = NET;
  h.bootId = PEER_BOOT;
  h.seq = peerSeq++;
  Hello hello;
  hello.nodeId = 40;
  uint8_t buf[MAX_PAYLOAD];
  const size_t n = encodeHello(h, hello, key(), MY_BOOT, buf);
  s.onAirPacket(peerMac(), buf, n, -40, now);
}

static void hearFrames(Station &s, const Frame *frames, size_t count, uint64_t now) {
  Header h;
  h.networkId = NET;
  h.bootId = PEER_BOOT;
  h.seq = peerSeq++;
  h.timeUs = 777;
  uint8_t buf[MAX_PAYLOAD];
  const size_t n = encodeFrames(h, frames, count, key(), MY_BOOT, buf);
  TEST_ASSERT_TRUE(n > 0);
  s.onAirPacket(peerMac(), buf, n, -40, now);
}

static Frame frame(uint8_t tag) {
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData(0x18001000u | tag, true, &tag, 1, f));
  return f;
}

static void test_a_monitor_announces_and_says_hello_as_a_monitor() {
  Station s(config(Role::Monitor), 0, nullptr);
  uint8_t out[MAX_PAYLOAD];
  Outgoing where;
  TEST_ASSERT_TRUE(s.pollAir(0, out, where));
  TEST_ASSERT_TRUE(where.broadcast);
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(out, where.len, peerReceiver(), p)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::Monitor),
                          static_cast<uint8_t>(p.announce.role));
  TEST_ASSERT_EQUAL_UINT8(0, p.announce.nodeId);
  TEST_ASSERT_FALSE(s.pollAir(0, out, where));
  hearHello(s, 10);
  TEST_ASSERT_TRUE(s.pollAir(10, out, where));
  TEST_ASSERT_FALSE(where.broadcast);
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(out, where.len, peerReceiver(), p)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::Monitor), static_cast<uint8_t>(p.hello.role));
  TEST_ASSERT_EQUAL_UINT8(1, p.hello.swMajor);
  TEST_ASSERT_EQUAL_UINT8(3, p.hello.swMinor);
  TEST_ASSERT_EQUAL_UINT16(MAX_PAYLOAD, p.hello.maxPayload);
}

static void test_a_monitor_hands_every_frame_to_its_listener_and_sends_none() {
  peerSeq = 0;
  Collect seen;
  Station s(config(Role::Monitor), 0, &seen);
  uint8_t out[MAX_PAYLOAD];
  Outgoing where;
  while (s.pollAir(0, out, where)) {
  }
  hearHello(s, 5);
  while (s.pollAir(5, out, where)) {
  }
  const Frame two[] = {frame(1), frame(2)};
  hearFrames(s, two, 2, 100);
  TEST_ASSERT_EQUAL_UINT(2, seen.frames.size());
  const ReceivedFrame &rf = seen.frames[1];
  TEST_ASSERT_TRUE(rf.frame == frame(2));
  TEST_ASSERT_EQUAL_UINT64(100, rf.rxUs);
  TEST_ASSERT_EQUAL_UINT32(777, rf.senderTimeUs);
  TEST_ASSERT_EQUAL_UINT32(1, rf.seq);
  TEST_ASSERT_EQUAL_INT8(-40, rf.rssiDbm);
  TEST_ASSERT_EQUAL_UINT8(40, rf.peerNodeId);
  TEST_ASSERT_TRUE(rf.peer == peerMac());
  TEST_ASSERT_EQUAL_UINT32(2, s.stats().framesFromAir);
  // Nothing was queued for the air, so nothing goes but discovery.
  TEST_ASSERT_FALSE(s.pollAir(500000, out, where));
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().framesToAir);
}

static void test_an_air_node_sends_its_own_frames_and_counts_without_a_listener() {
  peerSeq = 0;
  Station s(config(Role::AirNode), 0, nullptr);
  uint8_t out[MAX_PAYLOAD];
  Outgoing where;
  while (s.pollAir(0, out, where)) {
  }
  hearHello(s, 5);
  while (s.pollAir(5, out, where)) {
  }
  s.queueForAir(frame(7), 10);
  TEST_ASSERT_EQUAL_UINT64(1010, s.nextDeadline());
  TEST_ASSERT_TRUE(s.pollAir(1010, out, where));
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(out, where.len, peerReceiver(), p)));
  TEST_ASSERT_EQUAL_UINT(1, p.frameCount);
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().framesToAir);
  const Frame one[] = {frame(3)};
  hearFrames(s, one, 1, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().framesFromAir);
}

static void test_the_next_round_comes_before_a_later_air_deadline() {
  Station s(config(Role::AirNode), 0, nullptr);
  uint8_t out[MAX_PAYLOAD];
  Outgoing where;
  while (s.pollAir(0, out, where)) {
  }
  s.queueForAir(frame(1), HELLO_INTERVAL_US - 10);  // due 990 us after the round
  TEST_ASSERT_EQUAL_UINT64(HELLO_INTERVAL_US, s.nextDeadline());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_a_monitor_announces_and_says_hello_as_a_monitor);
  RUN_TEST(test_a_monitor_hands_every_frame_to_its_listener_and_sends_none);
  RUN_TEST(test_an_air_node_sends_its_own_frames_and_counts_without_a_listener);
  RUN_TEST(test_the_next_round_comes_before_a_later_air_deadline);
  return UNITY_END();
}
