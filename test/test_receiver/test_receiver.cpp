// The receive pipeline, mirroring the receive cases of WirelessCAN's
// src/core/src/gateway.rs tests.
#include <string.h>
#include <unity.h>

#include "wireless_can/receiver.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

static const uint32_t NET = 0x5EED0001;

static Mac mac(uint8_t last) {
  Mac m;
  m.b[0] = 0x02;
  m.b[5] = last;
  return m;
}

static const Mac PEER = mac(1);
static const Mac OTHER_PEER = mac(2);
static const Mac STRANGER = mac(9);

struct Buf {
  uint8_t b[MAX_PAYLOAD];
  size_t len;
};

static Header header(uint16_t seq, uint16_t bootId = 7) {
  Header h;
  h.networkId = NET;
  h.bootId = bootId;
  h.seq = seq;
  h.timeUs = 1000u + seq;
  return h;
}

static Buf helloPacket(uint16_t seq, uint8_t nodeId = 40, uint16_t bootId = 7) {
  Buf p;
  Hello h;
  h.role = Role::Gateway;
  h.nodeId = nodeId;
  p.len = encodeHello(header(seq, bootId), h, p.b);
  return p;
}

static Frame ext(uint32_t id, uint8_t tag) {
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData(id, true, &tag, 1, f));
  return f;
}

static Buf framesPacket(uint16_t seq, const Frame *frames, size_t n) {
  Buf p;
  p.len = encodeFrames(header(seq), frames, n, p.b);
  TEST_ASSERT_NOT_EQUAL(0, p.len);
  return p;
}

struct Collect : FrameSink {
  ReceivedFrame got[64];
  size_t n = 0;
  void onFrame(const ReceivedFrame &f) override {
    TEST_ASSERT_TRUE(n < 64);
    got[n++] = f;
  }
};

static Receiver receiver() {
  Receiver r;
  const Mac peers[] = {PEER, OTHER_PEER};
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(r.configure(NET, peers, 2)));
  return r;
}

static uint8_t res(Receiver::Result r) { return static_cast<uint8_t>(r); }

static Receiver::Result feed(Receiver &r, const Mac &from, const Buf &p, Collect *sink = nullptr,
                             uint64_t nowUs = 0, int8_t rssi = -50) {
  return r.onPacket(from, p.b, p.len, rssi, nowUs, sink);
}

static void test_delivers_frames_with_where_they_came_from() {
  Receiver r = receiver();
  feed(r, OTHER_PEER, helloPacket(0, 41));
  const Frame frames[] = {ext(0x100, 1), ext(0x200, 2), ext(0x300, 3)};
  Collect c;
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::Accepted),
                          res(feed(r, OTHER_PEER, framesPacket(1, frames, 3), &c, 5000, -61)));
  TEST_ASSERT_EQUAL_UINT(3, c.n);
  for (size_t i = 0; i < 3; i++) {
    const ReceivedFrame &f = c.got[i];
    TEST_ASSERT_TRUE(f.frame == frames[i]);
    TEST_ASSERT_EQUAL_UINT64(5000, f.rxUs);
    TEST_ASSERT_EQUAL_UINT32(1001, f.senderTimeUs);
    TEST_ASSERT_EQUAL_UINT16(1, f.seq);
    TEST_ASSERT_EQUAL_INT8(-61, f.rssiDbm);
    TEST_ASSERT_EQUAL_UINT8(1, f.peerIndex);
    TEST_ASSERT_EQUAL_UINT8(41, f.peerNodeId);
    TEST_ASSERT_TRUE(f.peer == OTHER_PEER);
  }
  TEST_ASSERT_EQUAL_UINT32(3, r.totals().framesRx);
  TEST_ASSERT_EQUAL_UINT32(2, r.totals().packetsRx);
}

static void test_node_id_is_zero_before_a_hello() {
  Receiver r = receiver();
  const Frame f = ext(0x100, 1);
  Collect c;
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::AcceptedFresh),
                          res(feed(r, PEER, framesPacket(3, &f, 1), &c)));
  TEST_ASSERT_EQUAL_UINT(1, c.n);
  TEST_ASSERT_EQUAL_UINT8(0, c.got[0].peerNodeId);
  TEST_ASSERT_FALSE(r.peers().at(0).isOnline(0));  // frames alone don't make a peer online
}

static void test_a_hello_brings_a_peer_online() {
  Receiver r = receiver();
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::AcceptedFresh),
                          res(feed(r, PEER, helloPacket(0), nullptr, 100)));
  TEST_ASSERT_TRUE(r.peers().at(0).isOnline(100));
  TEST_ASSERT_EQUAL_UINT8(40, r.peers().at(0).nodeId);
  // Its next HELLO isn't new: no quick answer.
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::Accepted),
                          res(feed(r, PEER, helloPacket(1), nullptr, 200)));
  // A restart (new boot ID) is.
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::AcceptedFresh),
                          res(feed(r, PEER, helloPacket(0, 40, 8), nullptr, 300)));
}

static void test_drops_repeated_packets() {
  Receiver r = receiver();
  const Frame f = ext(0x100, 1);
  const Buf p = framesPacket(1, &f, 1);
  Collect c;
  feed(r, PEER, p, &c);
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::Duplicate), res(feed(r, PEER, p, &c)));
  TEST_ASSERT_EQUAL_UINT(1, c.n);
  TEST_ASSERT_EQUAL_UINT32(1, r.totals().framesRx);
  TEST_ASSERT_EQUAL_UINT32(1, r.totals().packetsDuplicate);
  TEST_ASSERT_EQUAL_UINT32(1, r.peers().at(0).stats.packetsDuplicate);
}

static void test_counts_losses_per_peer() {
  Receiver r = receiver();
  feed(r, PEER, helloPacket(0));
  feed(r, PEER, helloPacket(5));
  feed(r, OTHER_PEER, helloPacket(0));
  TEST_ASSERT_EQUAL_UINT32(4, r.peers().at(0).stats.packetsLost);
  TEST_ASSERT_EQUAL_UINT32(0, r.peers().at(1).stats.packetsLost);
}

static void test_rejects_what_isnt_for_it() {
  Receiver r = receiver();
  const uint8_t wcb[] = "wcb password and command";
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::Foreign),
                          res(r.onPacket(PEER, wcb, sizeof wcb, 0, 0, nullptr)));
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::Foreign),
                          res(r.onPacket(STRANGER, wcb, sizeof wcb, 0, 0, nullptr)));
  const uint8_t bad[] = {0xA5, 0x43, 9};
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::Rejected),
                          res(r.onPacket(PEER, bad, sizeof bad, 0, 0, nullptr)));
  Buf other = helloPacket(0);
  other.b[4] ^= 1;  // another network
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::Rejected), res(feed(r, PEER, other)));
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::Rejected),
                          res(feed(r, STRANGER, helloPacket(0))));

  const ReceiveTotals &t = r.totals();
  TEST_ASSERT_EQUAL_UINT32(2, t.packetsForeign);
  TEST_ASSERT_EQUAL_UINT32(3, t.packetsRejected);
  TEST_ASSERT_EQUAL_UINT32(0, t.packetsRx);
  // Per link: only what came from that peer.
  TEST_ASSERT_EQUAL_UINT32(1, r.peers().at(0).stats.packetsForeign);
  TEST_ASSERT_EQUAL_UINT32(2, r.peers().at(0).stats.packetsRejected);
  TEST_ASSERT_EQUAL_UINT32(0, r.peers().at(0).stats.packetsRx);
  TEST_ASSERT_EQUAL_UINT(0, r.peers().onlineCount(0));
}

static void test_a_rejected_packet_doesnt_advance_the_sequence() {
  Receiver r = receiver();
  Buf other = helloPacket(9);
  other.b[4] ^= 1;
  feed(r, PEER, other);
  // seq 9 from another network was never accepted, so 0 is Fresh, not old.
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::AcceptedFresh), res(feed(r, PEER, helloPacket(0))));
}

static void test_reconfigure_starts_over() {
  Receiver r = receiver();
  feed(r, PEER, helloPacket(0));
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(r.configure(NET + 1, &OTHER_PEER, 1)));
  TEST_ASSERT_EQUAL_UINT32(NET + 1, r.networkId());
  TEST_ASSERT_EQUAL_UINT32(0, r.totals().packetsRx);
  TEST_ASSERT_EQUAL_INT(-1, r.peers().find(PEER));
  // The old network's packets are now rejected.
  TEST_ASSERT_EQUAL_UINT8(res(Receiver::Result::Rejected), res(feed(r, OTHER_PEER, helloPacket(1))));
}

static void test_a_bad_list_changes_nothing() {
  Receiver r = receiver();
  feed(r, PEER, helloPacket(0));
  const Mac twice[] = {PEER, PEER};
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PeerListError::Duplicate),
                          static_cast<uint8_t>(r.configure(NET + 1, twice, 2)));
  TEST_ASSERT_EQUAL_UINT32(NET, r.networkId());
  TEST_ASSERT_EQUAL_UINT32(1, r.totals().packetsRx);
  TEST_ASSERT_EQUAL_UINT(2, r.peers().size());
}

static void test_counts_frames_without_a_sink() {
  Receiver r = receiver();
  const Frame frames[] = {ext(1, 1), ext(2, 2)};
  feed(r, PEER, framesPacket(0, frames, 2));
  TEST_ASSERT_EQUAL_UINT32(2, r.totals().framesRx);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_delivers_frames_with_where_they_came_from);
  RUN_TEST(test_node_id_is_zero_before_a_hello);
  RUN_TEST(test_a_hello_brings_a_peer_online);
  RUN_TEST(test_drops_repeated_packets);
  RUN_TEST(test_counts_losses_per_peer);
  RUN_TEST(test_rejects_what_isnt_for_it);
  RUN_TEST(test_a_rejected_packet_doesnt_advance_the_sequence);
  RUN_TEST(test_reconfigure_starts_over);
  RUN_TEST(test_a_bad_list_changes_nothing);
  RUN_TEST(test_counts_frames_without_a_sink);
  return UNITY_END();
}
