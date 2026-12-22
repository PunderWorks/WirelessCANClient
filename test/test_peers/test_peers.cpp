// The peer table, mirroring WirelessCAN's src/core/src/peers.rs tests.
#include <unity.h>

#include "wireless_can/peers.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

static Mac macOf(uint8_t a, uint8_t b) {
  Mac m;
  m.b[0] = 0x02;
  m.b[4] = a;
  m.b[5] = b;
  return m;
}

static const Mac A = macOf(0, 1);
static const Mac B = macOf(0, 2);
static Mac mac(uint8_t i) { return macOf(1, i); }

static Header header(Kind kind, uint32_t bootId, uint32_t seq) {
  Header h;
  h.kind = kind;
  h.networkId = 1;
  h.bootId = bootId;
  h.seq = seq;
  return h;
}

static Hello hello(uint8_t nodeId) {
  Hello h;
  h.nodeId = nodeId;
  h.swMinor = 1;
  return h;
}

static Announce announce(Role role, uint8_t nodeId) {
  Announce a;
  a.role = role;
  a.nodeId = nodeId;
  return a;
}

static void assertKnown(size_t index, Admit a) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Admit::Kind::Known), static_cast<uint8_t>(a.kind));
  TEST_ASSERT_EQUAL_UINT(index, a.index);
}

static void assertAdded(size_t index, Admit a) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Admit::Kind::Added), static_cast<uint8_t>(a.kind));
  TEST_ASSERT_EQUAL_UINT(index, a.index);
  TEST_ASSERT_FALSE(a.replaced);
}

static void assertReplaced(size_t index, const Mac &old, Admit a) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Admit::Kind::Added), static_cast<uint8_t>(a.kind));
  TEST_ASSERT_EQUAL_UINT(index, a.index);
  TEST_ASSERT_TRUE(a.replaced);
  TEST_ASSERT_TRUE(a.replacedMac == old);
}

static void assertFull(Admit a) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Admit::Kind::Full), static_cast<uint8_t>(a.kind));
}

static void assertKind(Verdict::Kind want, Verdict v) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(want), static_cast<uint8_t>(v.kind));
}

static void test_admits_new_peers_once() {
  PeerTable t;
  assertAdded(0, t.admit(A, 7, 0));
  assertKnown(0, t.admit(A, 8, 0));
  TEST_ASSERT_EQUAL_UINT32(7, t.get(0)->bootId);  // admit doesn't rebind
  assertAdded(1, t.admit(B, 9, 0));
  TEST_ASSERT_EQUAL_INT(1, t.find(B));
  TEST_ASSERT_EQUAL_INT(-1, t.find(macOf(9, 9)));
  TEST_ASSERT_EQUAL_UINT(2, t.count());
  TEST_ASSERT_NULL(t.get(2));
  TEST_ASSERT_FALSE(t.get(0)->hasRole);
}

static void test_a_full_table_replaces_the_peer_offline_longest_after_thirty_seconds() {
  PeerTable t;
  for (uint8_t i = 0; i < MAX_PEERS; i++) {
    t.admit(mac(i), 1, i * 1000000ULL);
  }
  // Peer 2 says HELLO late, so peer 0 (added first, never online) is offline
  // longest.
  t.onHello(2, hello(1), 10000000);
  assertFull(t.admit(A, 1, REPLACE_AFTER_US));
  assertReplaced(0, mac(0), t.admit(A, 1, REPLACE_AFTER_US + 1));
  TEST_ASSERT_EQUAL_INT(-1, t.find(mac(0)));
  TEST_ASSERT_EQUAL_INT(0, t.find(A));
  // Next in line: peer 1, added at 1 s.
  assertReplaced(1, mac(1), t.admit(B, 1, 1000000 + REPLACE_AFTER_US + 1));
  // Everyone else is too recent.
  assertFull(t.admit(mac(9), 1, 32000000));
}

static void test_a_peer_is_online_for_three_seconds_after_a_hello() {
  PeerTable t;
  t.admit(A, 1, 0);
  t.admit(B, 2, 0);
  TEST_ASSERT_EQUAL_UINT(0, t.onlineCount(0));
  t.onHello(1, hello(41), 1000000);
  TEST_ASSERT_EQUAL_UINT(1, t.onlineCount(1000000));
  TEST_ASSERT_FALSE(t.get(0)->isOnline(1000000));
  TEST_ASSERT_TRUE(t.get(1)->isOnline(1000000));
  TEST_ASSERT_EQUAL_UINT8(41, t.get(1)->nodeId);
  TEST_ASSERT_TRUE(t.get(1)->hasRole);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::Gateway),
                          static_cast<uint8_t>(t.get(1)->role));
  TEST_ASSERT_EQUAL_UINT(1, t.onlineCount(3999999));
  TEST_ASSERT_EQUAL_UINT(0, t.onlineCount(4000000));
  // A clock read just before the HELLO's time still counts as online.
  TEST_ASSERT_TRUE(t.get(1)->isOnline(999999));
}

static void test_counts_packets_losses_and_duplicates() {
  PeerTable t;
  t.admit(A, 1, 0);
  assertKind(Verdict::Kind::Fresh, t.onPacket(0, header(Kind::Frames, 1, 1), -40, 0));
  const Verdict v = t.onPacket(0, header(Kind::Frames, 1, 4), -41, 10);
  assertKind(Verdict::Kind::InOrder, v);
  TEST_ASSERT_EQUAL_UINT32(2, v.lost);
  assertKind(Verdict::Kind::Duplicate, t.onPacket(0, header(Kind::Frames, 1, 4), -42, 20));
  const Peer &p = *t.get(0);
  TEST_ASSERT_EQUAL_UINT32(2, p.stats.packetsRx);
  TEST_ASSERT_EQUAL_UINT32(2, p.stats.packetsLost);
  TEST_ASSERT_EQUAL_UINT32(1, p.stats.packetsDuplicate);
  TEST_ASSERT_EQUAL_INT8(-42, p.rssiDbm);
}

static void test_announces_bind_and_ask_for_a_hello() {
  PeerTable t;
  t.admit(A, 5, 0);
  size_t i = 99;
  TEST_ASSERT_TRUE(t.takeHello(i));  // new: answer at once
  TEST_ASSERT_EQUAL_UINT(0, i);
  TEST_ASSERT_FALSE(t.takeHello(i));
  // The same boot again: nothing to answer.
  TEST_ASSERT_TRUE(
      t.onAnnounce(0, header(Kind::Announce, 5, 0), announce(Role::AirNode, 45), -60, 1));
  TEST_ASSERT_FALSE(t.helloPending());
  const Peer &p = *t.get(0);
  TEST_ASSERT_TRUE(p.hasRole);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::AirNode), static_cast<uint8_t>(p.role));
  TEST_ASSERT_EQUAL_UINT8(45, p.nodeId);
  TEST_ASSERT_EQUAL_INT8(-60, p.rssiDbm);
  TEST_ASSERT_EQUAL_UINT16(1, p.lastHeardMs(1001));
  TEST_ASSERT_FALSE(p.isOnline(1));               // an ANNOUNCE doesn't make a peer online
  TEST_ASSERT_EQUAL_UINT32(0, p.stats.packetsRx);  // nor counts as a tracked packet
  // It restarted: rebind and answer.
  TEST_ASSERT_TRUE(
      t.onAnnounce(0, header(Kind::Announce, 6, 0), announce(Role::AirNode, 45), -60, 2));
  TEST_ASSERT_EQUAL_UINT32(6, t.get(0)->bootId);
  TEST_ASSERT_TRUE(t.takeHello(i));
  TEST_ASSERT_EQUAL_UINT(0, i);
}

static void test_a_new_boot_in_a_tracked_packet_rebinds_and_retires_the_old() {
  PeerTable t;
  size_t i = 0;
  t.admit(A, 1, 0);
  t.takeHello(i);
  t.onPacket(0, header(Kind::Hello, 1, 0), 0, 0);
  TEST_ASSERT_FALSE(t.helloPending());  // already bound to boot 1
  assertKind(Verdict::Kind::Fresh, t.onPacket(0, header(Kind::Frames, 2, 0), 0, 1));
  TEST_ASSERT_EQUAL_UINT32(2, t.get(0)->bootId);
  TEST_ASSERT_TRUE(t.takeHello(i));
  // Boot 1 is retired: its packets and its ANNOUNCEs are refused, and change
  // nothing.
  assertKind(Verdict::Kind::Retired, t.onPacket(0, header(Kind::Frames, 1, 9), 0, 2));
  TEST_ASSERT_FALSE(
      t.onAnnounce(0, header(Kind::Announce, 1, 9), announce(Role::Gateway, 1), 0, 2));
  TEST_ASSERT_EQUAL_UINT32(2, t.get(0)->bootId);
  TEST_ASSERT_EQUAL_UINT16(1, t.get(0)->lastHeardMs(1001));
  TEST_ASSERT_EQUAL_UINT32(0, t.get(0)->stats.packetsDuplicate);
  TEST_ASSERT_FALSE(t.helloPending());
}

static void test_a_duplicate_doesnt_rebind() {
  PeerTable t;
  t.admit(A, 1, 0);
  t.onPacket(0, header(Kind::Hello, 1, 5), 0, 0);
  // A stale ANNOUNCE points elsewhere; a duplicate from boot 1 doesn't point
  // it back.
  t.onAnnounce(0, header(Kind::Announce, 3, 0), announce(Role::Gateway, 1), 0, 1);
  t.onPacket(0, header(Kind::Hello, 1, 5), 0, 2);
  TEST_ASSERT_EQUAL_UINT32(3, t.get(0)->bootId);
  // A fresh one does.
  t.onPacket(0, header(Kind::Hello, 1, 6), 0, 3);
  TEST_ASSERT_EQUAL_UINT32(1, t.get(0)->bootId);
}

static void test_hello_rounds_visit_every_peer() {
  PeerTable t;
  t.admit(A, 1, 0);
  t.admit(B, 2, 0);
  size_t i = 0;
  while (t.takeHello(i)) {
  }
  t.helloAll();
  TEST_ASSERT_TRUE(t.helloPending());
  TEST_ASSERT_TRUE(t.takeHello(i));
  TEST_ASSERT_EQUAL_UINT(0, i);
  TEST_ASSERT_TRUE(t.takeHello(i));
  TEST_ASSERT_EQUAL_UINT(1, i);
  TEST_ASSERT_FALSE(t.takeHello(i));
  TEST_ASSERT_FALSE(t.helloPending());
}

static void allButSlot0SayHello(PeerTable &t, uint64_t nowUs) {
  for (size_t i = 1; i < MAX_PEERS; i++) {
    t.onHello(i, hello(1), nowUs);
  }
}

static void test_sequence_numbers_never_go_back_for_a_peer_found_again() {
  PeerTable t;
  t.admit(A, 1, 0);
  t.admit(B, 2, 0);
  TEST_ASSERT_EQUAL_UINT32(0, t.nextSeq(0));
  TEST_ASSERT_EQUAL_UINT32(1, t.nextSeq(0));
  TEST_ASSERT_EQUAL_UINT32(0, t.nextSeq(1));  // each peer has its own numbers
  TEST_ASSERT_EQUAL_UINT32(2, t.nextSeq(9));  // out of range: the floor
  // Fill the table, let A go stale and be replaced, then find it again.
  for (uint8_t i = 2; i < MAX_PEERS; i++) {
    t.admit(mac(i), 1, 0);
  }
  const uint64_t r = REPLACE_AFTER_US;
  allButSlot0SayHello(t, r);
  TEST_ASSERT_EQUAL_UINT(0, t.admit(mac(9), 1, r + 1).index);
  allButSlot0SayHello(t, 2 * r + 1);
  assertReplaced(0, mac(9), t.admit(A, 1, 2 * r + 2));
  TEST_ASSERT_EQUAL_UINT32(2, t.nextSeq(0));  // starts above what A was sent before
}

static void test_reports_how_long_ago_a_peer_was_heard() {
  PeerTable t;
  t.admit(A, 1, 0);
  TEST_ASSERT_EQUAL_UINT16(UINT16_MAX, t.get(0)->lastHeardMs(0));
  t.onPacket(0, header(Kind::Frames, 1, 1), 0, 1000);
  const Peer p = *t.get(0);
  TEST_ASSERT_EQUAL_UINT16(250, p.lastHeardMs(251000));
  TEST_ASSERT_EQUAL_UINT16(UINT16_MAX, p.lastHeardMs(1000000000));
  TEST_ASSERT_EQUAL_UINT16(0, p.lastHeardMs(500));  // a clock read just before
}

static void test_ignores_indexes_out_of_range() {
  PeerTable t;
  t.admit(A, 1, 0);
  const Header h = header(Kind::Frames, 1, 1);
  assertKind(Verdict::Kind::Duplicate, t.onPacket(3, h, 0, 0));
  assertKind(Verdict::Kind::Duplicate, t.onPacket(MAX_PEERS, h, 0, 0));
  TEST_ASSERT_FALSE(t.onAnnounce(4, h, announce(Role::Gateway, 1), 0, 0));
  t.onHello(4, hello(1), 0);
  TEST_ASSERT_EQUAL_UINT(0, t.onlineCount(0));
  TEST_ASSERT_NULL(t.get(MAX_PEERS));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_admits_new_peers_once);
  RUN_TEST(test_a_full_table_replaces_the_peer_offline_longest_after_thirty_seconds);
  RUN_TEST(test_a_peer_is_online_for_three_seconds_after_a_hello);
  RUN_TEST(test_counts_packets_losses_and_duplicates);
  RUN_TEST(test_announces_bind_and_ask_for_a_hello);
  RUN_TEST(test_a_new_boot_in_a_tracked_packet_rebinds_and_retires_the_old);
  RUN_TEST(test_a_duplicate_doesnt_rebind);
  RUN_TEST(test_hello_rounds_visit_every_peer);
  RUN_TEST(test_sequence_numbers_never_go_back_for_a_peer_found_again);
  RUN_TEST(test_reports_how_long_ago_a_peer_was_heard);
  RUN_TEST(test_ignores_indexes_out_of_range);
  return UNITY_END();
}
