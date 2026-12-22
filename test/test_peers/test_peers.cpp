// The peer table, mirroring WirelessCAN's src/core/src/peers.rs tests.
#include <unity.h>

#include "wireless_can/peers.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

static Mac mac(uint8_t b0, uint8_t last) {
  Mac m;
  m.b[0] = b0;
  m.b[5] = last;
  return m;
}

static const Mac A = mac(0x02, 1);
static const Mac B = mac(0x02, 2);

static Header header(uint16_t bootId, uint16_t seq) {
  Header h;
  h.networkId = 1;
  h.bootId = bootId;
  h.seq = seq;
  return h;
}

static Hello hello(uint8_t nodeId) {
  Hello h;
  h.role = Role::Gateway;
  h.nodeId = nodeId;
  return h;
}

static PeerTable table(const Mac *macs, size_t n) {
  PeerTable t;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(t.set(macs, n)));
  return t;
}

static uint8_t setErr(PeerTable &t, const Mac *macs, size_t n) {
  return static_cast<uint8_t>(t.set(macs, n));
}

static uint8_t kind(Verdict v) { return static_cast<uint8_t>(v.kind); }

static void test_checks_the_list() {
  PeerTable t;
  const Mac ab[] = {A, B};
  TEST_ASSERT_EQUAL_UINT8(0, setErr(t, ab, 2));
  const Mac seven[] = {A, B, mac(2, 3), mac(2, 4), mac(2, 5), mac(2, 6), mac(2, 7)};
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PeerListError::TooMany), setErr(t, seven, 7));
  TEST_ASSERT_EQUAL_UINT8(0, setErr(t, seven, 6));
  const Mac aba[] = {A, B, A};
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PeerListError::Duplicate), setErr(t, aba, 3));
  Mac multicast;
  multicast.b[0] = 0x01;
  multicast.b[2] = 0x5E;
  multicast.b[5] = 1;
  Mac broadcast;
  for (uint8_t &b : broadcast.b) {
    b = 0xFF;
  }
  const Mac bad[] = {multicast, broadcast, Mac()};
  for (const Mac &m : bad) {
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PeerListError::NotUnicast), setErr(t, &m, 1));
  }
}

static void test_a_rejected_list_leaves_the_table_alone() {
  const Mac ab[] = {A, B};
  PeerTable t = table(ab, 2);
  t.onPacket(0, header(1, 1), -40, 0);
  const Mac aa[] = {A, A};
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PeerListError::Duplicate), setErr(t, aa, 2));
  TEST_ASSERT_EQUAL_UINT(2, t.size());
  TEST_ASSERT_EQUAL_UINT32(1, t.at(0).stats.packetsRx);
}

static void test_a_new_list_starts_over() {
  const Mac ab[] = {A, B};
  PeerTable t = table(ab, 2);
  t.onPacket(0, header(1, 1), -40, 0);
  t.onHello(0, hello(40), 0);
  t.set(&B, 1);
  TEST_ASSERT_EQUAL_UINT(1, t.size());
  TEST_ASSERT_TRUE(t.at(0).mac == B);
  TEST_ASSERT_EQUAL_UINT32(0, t.at(0).stats.packetsRx);
  TEST_ASSERT_EQUAL_UINT(0, t.onlineCount(0));
  TEST_ASSERT_EQUAL_INT(-1, t.find(A));
  // The old second slot is gone, not just hidden.
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::Duplicate),
                          kind(t.onPacket(1, header(1, 1), 0, 0)));
}

static void test_finds_peers_by_mac() {
  const Mac ab[] = {A, B};
  PeerTable t = table(ab, 2);
  TEST_ASSERT_EQUAL_INT(1, t.find(B));
  TEST_ASSERT_EQUAL_INT(-1, t.find(mac(0x02, 9)));
  TEST_ASSERT_EQUAL_UINT(2, t.size());
}

static void test_a_peer_is_online_for_three_seconds_after_a_hello() {
  const Mac ab[] = {A, B};
  PeerTable t = table(ab, 2);
  TEST_ASSERT_EQUAL_UINT(0, t.onlineCount(0));
  TEST_ASSERT_FALSE(t.at(1).hasHello);
  t.onHello(1, hello(41), 1000000);
  TEST_ASSERT_EQUAL_UINT(1, t.onlineCount(1000000));
  TEST_ASSERT_FALSE(t.at(0).isOnline(1000000));
  TEST_ASSERT_TRUE(t.at(1).isOnline(1000000));
  TEST_ASSERT_EQUAL_UINT8(41, t.at(1).nodeId);
  TEST_ASSERT_TRUE(t.at(1).hasHello);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::Gateway), static_cast<uint8_t>(t.at(1).role));
  TEST_ASSERT_EQUAL_UINT(1, t.onlineCount(3999999));
  TEST_ASSERT_EQUAL_UINT(0, t.onlineCount(4000000));
}

static void test_counts_packets_losses_and_duplicates() {
  PeerTable t = table(&A, 1);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::Fresh),
                          kind(t.onPacket(0, header(1, 1), -40, 0)));
  const Verdict v = t.onPacket(0, header(1, 4), -41, 10);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::InOrder), kind(v));
  TEST_ASSERT_EQUAL_UINT16(2, v.lost);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::Duplicate),
                          kind(t.onPacket(0, header(1, 4), -42, 20)));
  const Peer &p = t.at(0);
  TEST_ASSERT_EQUAL_UINT32(2, p.stats.packetsRx);
  TEST_ASSERT_EQUAL_UINT32(2, p.stats.packetsLost);
  TEST_ASSERT_EQUAL_UINT32(1, p.stats.packetsDuplicate);
  TEST_ASSERT_EQUAL_INT8(-42, p.rssiDbm);
}

static void test_a_long_silence_resets_sequence_tracking() {
  PeerTable t = table(&A, 1);
  t.onPacket(0, header(1, 40000), 0, 0);
  // Behind the last would otherwise be a duplicate.
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::Fresh),
                          kind(t.onPacket(0, header(1, 39000), 0, OFFLINE_US)));
  TEST_ASSERT_EQUAL_UINT32(0, t.at(0).stats.packetsLost);
}

static void test_a_short_silence_keeps_sequence_tracking() {
  PeerTable t = table(&A, 1);
  t.onPacket(0, header(1, 40000), 0, 0);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::Duplicate),
                          kind(t.onPacket(0, header(1, 39000), 0, OFFLINE_US - 1)));
}

static void test_a_clock_going_backwards_doesnt_break_anything() {
  PeerTable t = table(&A, 1);
  t.onHello(0, hello(1), 5000000);
  t.onPacket(0, header(1, 1), 0, 5000000);
  TEST_ASSERT_TRUE(t.at(0).isOnline(4000000));
  TEST_ASSERT_EQUAL_UINT16(0, t.at(0).lastHeardMs(4000000));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::InOrder),
                          kind(t.onPacket(0, header(1, 2), 0, 1000000)));
}

static void test_reports_how_long_ago_a_peer_was_heard() {
  PeerTable t = table(&A, 1);
  TEST_ASSERT_EQUAL_UINT16(UINT16_MAX, t.at(0).lastHeardMs(0));
  t.onPacket(0, header(1, 1), 0, 1000);
  TEST_ASSERT_EQUAL_UINT16(250, t.at(0).lastHeardMs(251000));
  TEST_ASSERT_EQUAL_UINT16(UINT16_MAX, t.at(0).lastHeardMs(1000000000));
}

static void test_ignores_indexes_out_of_range() {
  PeerTable t = table(&A, 1);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::Duplicate),
                          kind(t.onPacket(3, header(1, 1), 0, 0)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::Duplicate),
                          kind(t.onPacket(MAX_PEERS, header(1, 1), 0, 0)));
  t.onHello(4, hello(1), 0);
  TEST_ASSERT_EQUAL_UINT(0, t.onlineCount(0));
  t.onRejected(1);
  t.onForeign(MAX_PEERS);
  t.onRejected(0);
  t.onForeign(0);
  TEST_ASSERT_EQUAL_UINT32(1, t.at(0).stats.packetsRejected);
  TEST_ASSERT_EQUAL_UINT32(1, t.at(0).stats.packetsForeign);
}

static void test_mac_helpers() {
  TEST_ASSERT_TRUE(isUnicast(A));
  TEST_ASSERT_FALSE(isUnicast(Mac()));
  TEST_ASSERT_FALSE(isUnicast(mac(0x03, 1)));
  TEST_ASSERT_TRUE(A != B);
  TEST_ASSERT_TRUE(A == mac(0x02, 1));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_checks_the_list);
  RUN_TEST(test_a_rejected_list_leaves_the_table_alone);
  RUN_TEST(test_a_new_list_starts_over);
  RUN_TEST(test_finds_peers_by_mac);
  RUN_TEST(test_a_peer_is_online_for_three_seconds_after_a_hello);
  RUN_TEST(test_counts_packets_losses_and_duplicates);
  RUN_TEST(test_a_long_silence_resets_sequence_tracking);
  RUN_TEST(test_a_short_silence_keeps_sequence_tracking);
  RUN_TEST(test_a_clock_going_backwards_doesnt_break_anything);
  RUN_TEST(test_reports_how_long_ago_a_peer_was_heard);
  RUN_TEST(test_ignores_indexes_out_of_range);
  RUN_TEST(test_mac_helpers);
  return UNITY_END();
}
