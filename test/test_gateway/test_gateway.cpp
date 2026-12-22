// The gateway and its station, mirroring the tests in WirelessCAN's
// src/core/src/gateway.rs.
#include <string.h>
#include <unity.h>

#include <vector>

#include "wireless_can/gateway.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

// ---- Helpers -----------------------------------------------------------------

static Mac macOf(uint8_t a, uint8_t b) {
  Mac m;
  m.b[0] = 0x02;
  m.b[4] = a;
  m.b[5] = b;
  return m;
}

static const Mac PEER = macOf(0, 2);
static const Mac OTHER = macOf(0, 3);
static Mac mac(uint8_t i) { return macOf(1, i); }
static const uint32_t NET = 0xC0FFEE00;
static const uint32_t MY_BOOT = 0x11111111;
static const uint32_t PEER_BOOT = 0x22222222;

static Key key() {
  Key k;
  memset(k.b, 0x42, sizeof k.b);
  return k;
}

static StationConfig config() {
  StationConfig c;
  c.networkId = NET;
  c.key = key();
  c.bootId = MY_BOOT;
  c.nodeId = 40;
  c.swMajor = 0;
  c.swMinor = 2;
  c.batchUs = 1000;
  return c;
}

static Frame ext(uint8_t prio, uint8_t tag) {
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData((static_cast<uint32_t>(prio) << 24) | 0x55, true, &tag, 1, f));
  return f;
}

typedef std::vector<uint8_t> Bytes;

// Packets from a remote peer, as it would seal them for this gateway.
struct Remote {
  uint32_t boot;
  uint32_t seq = 0;
  Role role = Role::Gateway;

  explicit Remote(uint32_t b = PEER_BOOT) : boot(b) {}

  Header header(Kind kind) {
    Header h;
    h.kind = kind;
    h.networkId = NET;
    h.bootId = boot;
    h.seq = seq++;
    return h;
  }

  Bytes hello() {
    Hello h;
    h.role = role;
    h.nodeId = 41;
    h.swMinor = 2;
    uint8_t buf[MAX_PAYLOAD];
    const size_t n = encodeHello(header(Kind::Hello), h, key(), MY_BOOT, buf);
    return Bytes(buf, buf + n);
  }

  Bytes announce() {
    Announce a;
    a.role = role;
    a.nodeId = 41;
    uint8_t buf[MAX_PAYLOAD];
    const size_t n = encodeAnnounce(header(Kind::Announce), a, key(), buf);
    return Bytes(buf, buf + n);
  }

  Bytes framesFor(uint32_t receiverBoot, const std::vector<Frame> &frames) {
    uint8_t buf[MAX_PAYLOAD];
    const size_t n =
        encodeFrames(header(Kind::Frames), frames.data(), frames.size(), key(), receiverBoot, buf);
    TEST_ASSERT_TRUE(n > 0);
    return Bytes(buf, buf + n);
  }

  Bytes frames(const std::vector<Frame> &frames) { return framesFor(MY_BOOT, frames); }
};

static void rx(Gateway &g, const Mac &from, const Bytes &p, uint64_t now, int8_t rssi = -50,
               GatewaySink *node = nullptr) {
  g.onAirPacket(from, p.data(), p.size(), rssi, now, node);
}

static Receiver meAs(uint32_t bootId) {
  Receiver r;
  r.networkId = NET;
  r.key = key();
  r.bootId = bootId;
  return r;
}

struct Sent {
  Outgoing where;
  Bytes bytes;
};

// Everything pollAir has now.
static std::vector<Sent> drain(Station &s, uint64_t now) {
  std::vector<Sent> sent;
  uint8_t out[MAX_PAYLOAD];
  Outgoing where;
  while (s.pollAir(now, out, where)) {
    sent.push_back(Sent{where, Bytes(out, out + where.len)});
    TEST_ASSERT_TRUE(sent.size() < 100);
  }
  return sent;
}

static std::vector<Sent> drain(Gateway &g, uint64_t now) { return drain(g.air(), now); }

static DecodeError decodeAs(uint32_t boot, const Bytes &b, Packet &p) {
  return decode(b.data(), b.size(), meAs(boot), p);
}

static void assertDecodes(uint32_t boot, const Bytes &b, Packet &p) {
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decodeAs(boot, b, p)));
}

static void assertUnicast(const Mac &to, size_t len, const Outgoing &o) {
  TEST_ASSERT_FALSE(o.broadcast);
  TEST_ASSERT_TRUE(o.to == to);
  TEST_ASSERT_EQUAL_UINT(len, o.len);
}

static size_t onlineCount(const Gateway &g, uint64_t now) {
  return g.air().peers().onlineCount(now);
}

static const Peer *peerByMac(const Gateway &g, const Mac &m) {
  const int i = g.air().peers().find(m);
  return i < 0 ? nullptr : g.air().peers().get(static_cast<size_t>(i));
}

// Brings PEER online (a HELLO from it) and clears what that causes.
static void online(Gateway &g, Remote &r, uint64_t now) {
  drain(g, now);
  rx(g, PEER, r.hello(), now);
  drain(g, now);
  TEST_ASSERT_EQUAL_UINT(1, onlineCount(g, now));
}

static bool wireFrame(Gateway &g, uint64_t now, Frame &f) { return g.nextWireFrame(now, f); }

static void assertNextWire(Gateway &g, uint64_t now, const Frame &want) {
  Frame f;
  TEST_ASSERT_TRUE(wireFrame(g, now, f));
  TEST_ASSERT_TRUE(f == want);
}

static void assertNoWire(Gateway &g, uint64_t now) {
  Frame f;
  TEST_ASSERT_FALSE(wireFrame(g, now, f));
}

static std::vector<Frame> framesOf(const Packet &p) {
  std::vector<Frame> v;
  FrameReader r(p);
  Frame f;
  while (r.next(f)) {
    v.push_back(f);
  }
  return v;
}

// ---- Tests -------------------------------------------------------------------

static void test_announces_at_boot_and_every_second() {
  Gateway g(config(), 0);
  TEST_ASSERT_EQUAL_UINT64(0, g.air().nextDeadline());
  std::vector<Sent> sent = drain(g, 0);
  TEST_ASSERT_EQUAL_UINT(1, sent.size());  // no peers yet: just the ANNOUNCE
  TEST_ASSERT_TRUE(sent[0].where.broadcast);
  TEST_ASSERT_EQUAL_UINT(ANNOUNCE_LEN, sent[0].where.len);
  Packet p;
  assertDecodes(12345, sent[0].bytes, p);
  TEST_ASSERT_EQUAL_HEX32(NET, p.header.networkId);
  TEST_ASSERT_EQUAL_HEX32(MY_BOOT, p.header.bootId);
  TEST_ASSERT_EQUAL_UINT32(0, p.header.seq);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::Gateway),
                          static_cast<uint8_t>(p.announce.role));
  TEST_ASSERT_EQUAL_UINT8(40, p.announce.nodeId);
  TEST_ASSERT_EQUAL_UINT(0, drain(g, 1).size());
  TEST_ASSERT_EQUAL_UINT64(HELLO_INTERVAL_US, g.air().nextDeadline());
  sent = drain(g, HELLO_INTERVAL_US);
  assertDecodes(1, sent[0].bytes, p);
  TEST_ASSERT_EQUAL_UINT32(1, p.header.seq);
}

static void test_an_announce_finds_a_peer_and_is_answered_with_a_hello() {
  Gateway g(config(), 0);
  drain(g, 0);
  Remote r;
  rx(g, PEER, r.announce(), 10, -55);
  const Peer *p = g.air().peers().get(0);
  TEST_ASSERT_NOT_NULL(p);
  TEST_ASSERT_TRUE(p->mac == PEER);
  TEST_ASSERT_EQUAL_HEX32(PEER_BOOT, p->bootId);
  TEST_ASSERT_EQUAL_UINT8(41, p->nodeId);
  TEST_ASSERT_EQUAL_UINT(0, onlineCount(g, 10));  // not online until it says HELLO
  TEST_ASSERT_EQUAL_UINT64(0, g.air().nextDeadline());
  std::vector<Sent> sent = drain(g, 10);
  TEST_ASSERT_EQUAL_UINT(1, sent.size());
  assertUnicast(PEER, HELLO_LEN, sent[0].where);
  // Sealed for the peer's boot, and nobody else's.
  Packet pk;
  assertDecodes(PEER_BOOT, sent[0].bytes, pk);
  TEST_ASSERT_EQUAL_HEX32(MY_BOOT, pk.header.bootId);
  TEST_ASSERT_EQUAL_UINT32(0, pk.header.seq);
  TEST_ASSERT_EQUAL_UINT8(40, pk.hello.nodeId);
  TEST_ASSERT_EQUAL_UINT8(0, pk.hello.swMajor);
  TEST_ASSERT_EQUAL_UINT8(2, pk.hello.swMinor);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::BadTag),
                          static_cast<uint8_t>(decodeAs(PEER_BOOT + 1, sent[0].bytes, pk)));
  // Its HELLO makes it online, with no second answer: it's already bound.
  rx(g, PEER, r.hello(), 20, -55);
  TEST_ASSERT_EQUAL_UINT(1, onlineCount(g, 20));
  TEST_ASSERT_EQUAL_UINT(0, drain(g, 20).size());
}

static void test_a_hello_from_a_stranger_finds_it_too() {
  Gateway g(config(), 0);
  drain(g, 0);
  Remote r;
  rx(g, PEER, r.hello(), 5);
  TEST_ASSERT_EQUAL_UINT(1, onlineCount(g, 5));
  const std::vector<Sent> sent = drain(g, 5);
  TEST_ASSERT_EQUAL_UINT(1, sent.size());
  TEST_ASSERT_FALSE(sent[0].where.broadcast);
  TEST_ASSERT_TRUE(sent[0].where.to == PEER);
}

static void test_says_hello_to_every_peer_every_second() {
  Gateway g(config(), 0);
  Remote r;
  online(g, r, 0);
  Remote other(0x3333);
  rx(g, OTHER, other.announce(), 0);
  drain(g, 0);
  const std::vector<Sent> sent = drain(g, HELLO_INTERVAL_US);
  TEST_ASSERT_EQUAL_UINT(3, sent.size());
  TEST_ASSERT_TRUE(sent[0].where.broadcast);
  TEST_ASSERT_EQUAL_UINT(ANNOUNCE_LEN, sent[0].where.len);
  assertUnicast(PEER, HELLO_LEN, sent[1].where);
  assertUnicast(OTHER, HELLO_LEN, sent[2].where);
  Packet p;
  assertDecodes(PEER_BOOT, sent[1].bytes, p);
  TEST_ASSERT_EQUAL_UINT32(1, p.header.seq);  // PEER's second unicast
  TEST_ASSERT_EQUAL_UINT32(1, p.hello.uptimeS);
}

static void test_sends_wire_frames_to_each_online_peer_sealed_for_it() {
  const uint32_t THIRD_BOOT = 0x33333333;
  Gateway g(config(), 0);
  Remote r;
  online(g, r, 0);
  Remote third(THIRD_BOOT);
  rx(g, OTHER, third.hello(), 0);
  drain(g, 0);
  g.onWireFrame(ext(24, 1), 100);
  g.onWireFrame(ext(24, 2), 200);
  TEST_ASSERT_EQUAL_UINT64(1100, g.air().nextDeadline());
  TEST_ASSERT_EQUAL_UINT(0, drain(g, 1099).size());
  const std::vector<Sent> sent = drain(g, 1100);
  TEST_ASSERT_EQUAL_UINT(2, sent.size());
  const Mac macs[] = {PEER, OTHER};
  const uint32_t boots[] = {PEER_BOOT, THIRD_BOOT};
  for (size_t i = 0; i < 2; i++) {
    TEST_ASSERT_FALSE(sent[i].where.broadcast);
    TEST_ASSERT_TRUE(sent[i].where.to == macs[i]);
    Packet p;
    assertDecodes(boots[i], sent[i].bytes, p);
    TEST_ASSERT_EQUAL_UINT32(100, p.header.timeUs);
    const std::vector<Frame> got = framesOf(p);
    TEST_ASSERT_EQUAL_UINT(2, got.size());
    TEST_ASSERT_TRUE(got[0] == ext(24, 1));
    TEST_ASSERT_TRUE(got[1] == ext(24, 2));
  }
  TEST_ASSERT_EQUAL_UINT32(2, g.stats().air.framesToAir);  // counted once
}

static void test_drops_frames_when_no_peer_is_online() {
  Gateway g(config(), 0);
  drain(g, 0);
  Remote r;
  rx(g, PEER, r.announce(), 0);
  drain(g, 0);
  g.onWireFrame(ext(8, 1), 10);
  TEST_ASSERT_EQUAL_UINT(0, drain(g, 10).size());
  TEST_ASSERT_EQUAL_UINT32(1, g.stats().air.framesNoPeer);
  TEST_ASSERT_EQUAL_UINT64(HELLO_INTERVAL_US, g.air().nextDeadline());
}

static void test_puts_air_frames_on_the_wire_but_never_back_on_the_air() {
  Gateway g(config(), 0);
  Remote r;
  online(g, r, 0);
  rx(g, PEER, r.frames({ext(24, 1), ext(16, 2)}), 10);
  TEST_ASSERT_EQUAL_UINT32(2, g.stats().air.framesFromAir);
  TEST_ASSERT_TRUE(g.hasWireFrames());
  assertNextWire(g, 10, ext(16, 2));  // more urgent first
  assertNextWire(g, 10, ext(24, 1));
  assertNoWire(g, 10);
  TEST_ASSERT_FALSE(g.hasWireFrames());
  TEST_ASSERT_EQUAL_UINT(0, drain(g, HELLO_INTERVAL_US - 1).size());  // nothing for the air
}

static void test_own_frames_go_to_the_wire_and_the_air() {
  Gateway g(config(), 0);
  Remote r;
  online(g, r, 0);
  g.sendOwn(ext(8, 9), 5);
  assertNextWire(g, 5, ext(8, 9));
  TEST_ASSERT_EQUAL_UINT(1, drain(g, 5).size());
  // Its own frame isn't a loop if another node sends the same bytes.
  g.onWireFrame(ext(8, 9), 6);
  TEST_ASSERT_EQUAL_UINT32(0, g.stats().loopSuspect);
}

static void test_a_frame_coming_back_from_the_wire_is_a_suspected_loop() {
  Gateway g(config(), 0);
  Remote r;
  online(g, r, 0);
  rx(g, PEER, r.frames({ext(24, 1)}), 10);
  Frame f;
  TEST_ASSERT_TRUE(g.nextWireFrame(10, f));
  TEST_ASSERT_FALSE(g.onWireFrame(f, 20));
  TEST_ASSERT_EQUAL_UINT32(1, g.stats().loopSuspect);
  TEST_ASSERT_EQUAL_UINT(0, drain(g, 10000).size());  // not forwarded
}

static void test_answers_a_restarted_peer_at_once() {
  Gateway g(config(), 0);
  Remote r;
  online(g, r, 0);
  // Its next HELLO isn't new: no answer.
  rx(g, PEER, r.hello(), 600);
  TEST_ASSERT_EQUAL_UINT(0, drain(g, 600).size());
  TEST_ASSERT_EQUAL_UINT64(HELLO_INTERVAL_US, g.air().nextDeadline());
  // It restarts and announces.
  Remote restarted(PEER_BOOT + 1);
  rx(g, PEER, restarted.announce(), 700);
  const std::vector<Sent> sent = drain(g, 700);
  TEST_ASSERT_EQUAL_UINT(1, sent.size());
  Packet p;
  assertDecodes(PEER_BOOT + 1, sent[0].bytes, p);
}

static void test_refuses_a_restarted_peers_old_boot() {
  Gateway g(config(), 0);
  Remote r;
  online(g, r, 0);
  const Bytes replay = r.frames({ext(24, 1)});
  Remote restarted(PEER_BOOT + 1);
  rx(g, PEER, restarted.hello(), 10);
  rx(g, PEER, replay, 20);
  TEST_ASSERT_FALSE(g.hasWireFrames());
  TEST_ASSERT_EQUAL_UINT32(1, g.stats().air.packetsRejected);
  TEST_ASSERT_EQUAL_HEX32(PEER_BOOT + 1, g.air().peers().get(0)->bootId);
  // A HELLO from the retired boot is rejected too, and changes nothing.
  rx(g, PEER, r.hello(), 30);
  TEST_ASSERT_EQUAL_UINT32(2, g.stats().air.packetsRejected);
  TEST_ASSERT_EQUAL_UINT32(0, g.air().peers().get(0)->stats.packetsDuplicate);
}

static void test_drops_its_own_frame_coming_back_over_the_air() {
  Gateway g(config(), 0);
  Remote r;
  online(g, r, 0);
  g.onWireFrame(ext(8, 1), 10);
  TEST_ASSERT_EQUAL_UINT(1, drain(g, 10).size());
  rx(g, PEER, r.frames({ext(8, 1)}), 20);
  TEST_ASSERT_FALSE(g.hasWireFrames());
  TEST_ASSERT_EQUAL_UINT32(1, g.stats().loopSuspect);
}

static void test_drops_a_frame_already_had_from_another_peer() {
  Gateway g(config(), 0);
  Remote a;
  Remote b(0x3333);
  online(g, a, 0);
  rx(g, OTHER, b.hello(), 0);
  const Frame f = ext(24, 1);
  // Still queued from PEER.
  rx(g, PEER, a.frames({f}), 10);
  rx(g, OTHER, b.frames({f}), 11);
  assertNextWire(g, 12, f);
  assertNoWire(g, 12);
  // Already on the wire from PEER.
  rx(g, OTHER, b.frames({f}), 13);
  assertNoWire(g, 14);
  TEST_ASSERT_EQUAL_UINT32(2, g.stats().loopSuspect);
  // The same peer repeating the frame later is a new frame.
  rx(g, PEER, a.frames({f}), 15);
  assertNextWire(g, 16, f);
}

static void test_cancels_a_queued_copy_another_gateway_put_on_the_wire() {
  Gateway g(config(), 0);
  Remote r;
  online(g, r, 0);
  rx(g, PEER, r.frames({ext(24, 1)}), 10);
  g.onWireFrame(ext(24, 1), 11);
  TEST_ASSERT_FALSE(g.hasWireFrames());
  TEST_ASSERT_EQUAL_UINT32(1, g.stats().loopSuspect);
}

static void test_rejects_what_isnt_for_it() {
  Gateway g(config(), 0);
  const char *wcb = "wcb password and command";
  g.onAirPacket(PEER, reinterpret_cast<const uint8_t *>(wcb), strlen(wcb), 0, 0);
  const uint8_t three[] = {0xA5, 0x43, 9};
  g.onAirPacket(PEER, three, sizeof three, 0, 0);
  Bytes other = Remote().hello();
  other[4] ^= 1;  // another network
  rx(g, PEER, other, 0);
  Bytes forged = Remote().announce();
  forged[21] ^= 1;  // the tag no longer matches
  rx(g, PEER, forged, 0);
  // Sealed for an earlier boot of this board.
  rx(g, PEER, Remote().framesFor(MY_BOOT ^ 1, {ext(1, 1)}), 0);
  const GatewayStats s = g.stats();
  TEST_ASSERT_EQUAL_UINT32(1, s.air.packetsForeign);
  TEST_ASSERT_EQUAL_UINT32(4, s.air.packetsRejected);
  TEST_ASSERT_EQUAL_UINT(0, g.air().peers().count());  // nothing unverified adds a peer
}

static void test_drops_repeated_packets() {
  Gateway g(config(), 0);
  Remote r;
  online(g, r, 0);
  const Bytes p = r.frames({ext(24, 1)});
  rx(g, PEER, p, 10);
  rx(g, PEER, p, 11);
  TEST_ASSERT_EQUAL_UINT32(1, g.stats().air.framesFromAir);
  TEST_ASSERT_EQUAL_UINT32(1, g.air().peers().get(0)->stats.packetsDuplicate);
  TEST_ASSERT_EQUAL_UINT32(0, g.stats().air.packetsRejected);  // only the peer counts it
}

static void test_a_full_table_takes_a_newcomer_only_in_place_of_a_long_gone_peer() {
  Gateway g(config(), 0);
  drain(g, 0);
  for (uint8_t i = 0; i < MAX_PEERS; i++) {
    rx(g, mac(i), Remote(100 + i).announce(), 0, 0);
  }
  Remote newcomer;
  rx(g, PEER, newcomer.announce(), 1000000, 0);
  TEST_ASSERT_EQUAL_UINT32(1, g.stats().air.peersFull);
  TEST_ASSERT_NULL(peerByMac(g, PEER));
  // Peers 0 and 1 come online and get a batch staged; it goes to peer 0
  // first. The rest come online much later.
  rx(g, mac(1), Remote(101).hello(), 1000000, 0);
  rx(g, mac(0), Remote(100).hello(), 1000001, 0);
  drain(g, 1000001);
  g.onWireFrame(ext(24, 1), 1000001);
  uint8_t out[MAX_PAYLOAD];
  Outgoing where;
  TEST_ASSERT_TRUE(g.air().pollAir(1001001, out, where));
  TEST_ASSERT_TRUE(where.to == mac(0));
  TEST_ASSERT_TRUE(g.air().hasStaged());  // still owed to peer 1
  for (uint8_t i = 2; i < MAX_PEERS; i++) {
    rx(g, mac(i), Remote(100 + i).hello(), 31000000, 0);
  }
  Mac removed;
  TEST_ASSERT_FALSE(g.air().takeRemoved(removed));
  // Peer 1 has been offline longest, over 30 s: the newcomer takes its place,
  // and the batch it was owed is dropped.
  rx(g, PEER, newcomer.announce(), 31000002, 0);
  TEST_ASSERT_TRUE(g.air().takeRemoved(removed));
  TEST_ASSERT_TRUE(removed == mac(1));
  TEST_ASSERT_FALSE(g.air().takeRemoved(removed));
  TEST_ASSERT_FALSE(g.air().hasStaged());
  TEST_ASSERT_NOT_NULL(peerByMac(g, PEER));
  TEST_ASSERT_NULL(peerByMac(g, mac(1)));
}

static void test_a_full_table_drops_even_an_announce_before_its_body() {
  // A newcomer's packet is dropped as peers_full whatever its kind or body.
  Gateway g(config(), 0);
  for (uint8_t i = 0; i < MAX_PEERS; i++) {
    rx(g, mac(i), Remote(100 + i).announce(), 0, 0);
  }
  Remote newcomer;
  rx(g, PEER, newcomer.hello(), 0, 0);
  rx(g, PEER, newcomer.frames({ext(24, 1)}), 0, 0);
  TEST_ASSERT_EQUAL_UINT32(2, g.stats().air.peersFull);
  TEST_ASSERT_EQUAL_UINT32(0, g.stats().air.framesFromAir);
  TEST_ASSERT_FALSE(g.hasWireFrames());
}

static void test_counts_unacknowledged_sends_and_full_queues() {
  Gateway g(config(), 0);
  g.air().onAirSent(true);
  g.air().onAirSent(false);
  TEST_ASSERT_EQUAL_UINT32(1, g.stats().air.airTxFailed);
  Remote r;
  online(g, r, 0);
  const uint8_t zeros[8] = {0};
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData(0x100, true, zeros, 8, f));
  for (int i = 0; i < 8; i++) {
    rx(g, PEER, r.frames(std::vector<Frame>(17, f)), 10);
  }
  TEST_ASSERT_EQUAL_UINT32(8 * 17 - 64, g.stats().wireTxDropped);
  for (int i = 0; i < 80; i++) {
    g.onWireFrame(ext(24, 0), 10);
  }
  TEST_ASSERT_EQUAL_UINT32(80 - 72, g.stats().air.airQueueDropped);
}

struct Collect : GatewaySink {
  std::vector<ReceivedFrame> seen;
  std::vector<ReceivedFrame> all;
  void onAirFrame(const ReceivedFrame &rf) override { all.push_back(rf); }
  void onNodeFrame(const ReceivedFrame &rf) override { seen.push_back(rf); }
};

// A sink that keeps only node frames, as the default onAirFrame does nothing.
struct NodeOnly : GatewaySink {
  size_t count = 0;
  void onNodeFrame(const ReceivedFrame &) override { count++; }
};

static void test_hands_accepted_air_frames_to_the_node() {
  Gateway g(config(), 0);
  Remote r;
  online(g, r, 0);
  Collect node;
  const Bytes p = r.frames({ext(24, 1), ext(24, 2)});
  rx(g, PEER, p, 10, -61, &node);
  rx(g, PEER, p, 11, -61, &node);  // a duplicate packet
  TEST_ASSERT_EQUAL_UINT(2, node.seen.size());
  TEST_ASSERT_TRUE(node.seen[0].frame == ext(24, 1));
  TEST_ASSERT_TRUE(node.seen[1].frame == ext(24, 2));
  const ReceivedFrame &rf = node.seen[0];
  TEST_ASSERT_TRUE(rf.peer == PEER);
  TEST_ASSERT_EQUAL_UINT8(0, rf.peerIndex);
  TEST_ASSERT_EQUAL_UINT8(41, rf.peerNodeId);
  TEST_ASSERT_EQUAL_INT8(-61, rf.rssiDbm);
  TEST_ASSERT_EQUAL_UINT64(10, rf.rxUs);
  TEST_ASSERT_EQUAL_UINT32(1, rf.seq);  // after the HELLO at 0
  // An echo isn't handed on: its own frame coming back over the air.
  TEST_ASSERT_TRUE(g.onWireFrame(ext(24, 9), 12));
  TEST_ASSERT_EQUAL_UINT(1, drain(g, 1012).size());
  rx(g, PEER, r.frames({ext(24, 9)}), 1013, -61, &node);
  TEST_ASSERT_EQUAL_UINT(2, node.seen.size());
  TEST_ASSERT_EQUAL_UINT32(1, g.stats().loopSuspect);
  // The monitor's view has it, though: every frame of an accepted packet.
  TEST_ASSERT_EQUAL_UINT(3, node.all.size());
  TEST_ASSERT_TRUE(node.all[2].frame == ext(24, 9));
  // A frame it puts on the wire is an echo when the wire gives it back.
  rx(g, PEER, r.frames({ext(24, 3)}), 1014, -61, &node);
  TEST_ASSERT_EQUAL_UINT(3, node.seen.size());
  Frame f;
  while (g.nextWireFrame(1015, f)) {
  }
  TEST_ASSERT_FALSE(g.onWireFrame(ext(24, 3), 1016));
  // Without a sink nothing is handed on, and the frame still reaches the
  // wire.
  rx(g, PEER, r.frames({ext(24, 4)}), 1017);
  TEST_ASSERT_EQUAL_UINT(3, node.seen.size());
  assertNextWire(g, 1018, ext(24, 4));
  NodeOnly quiet;
  rx(g, PEER, r.frames({ext(24, 5)}), 1019, -61, &quiet);
  TEST_ASSERT_EQUAL_UINT(1, quiet.count);
}

static void test_a_peer_is_missing_after_the_grace_period_unless_its_a_monitor() {
  Gateway g(config(), 0);
  TEST_ASSERT_FALSE(g.air().peerMissing(10000000, 5000000));  // no peers, none missing
  Remote monitor(0x3333);
  monitor.role = Role::Monitor;
  rx(g, OTHER, monitor.announce(), 0, 0);
  TEST_ASSERT_FALSE(g.air().peerMissing(10000000, 5000000));
  Remote r;
  rx(g, PEER, r.announce(), 0, 0);
  TEST_ASSERT_FALSE(g.air().peerMissing(1000, 5000000));
  TEST_ASSERT_TRUE(g.air().peerMissing(5000000, 5000000));
  rx(g, PEER, r.hello(), 5000000, 0);
  TEST_ASSERT_FALSE(g.air().peerMissing(5000001, 5000000));
}

static void test_the_role_is_always_gateway() {
  StationConfig c = config();
  c.role = Role::Monitor;
  Gateway g(c, 0);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::Gateway),
                          static_cast<uint8_t>(g.air().config().role));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_announces_at_boot_and_every_second);
  RUN_TEST(test_an_announce_finds_a_peer_and_is_answered_with_a_hello);
  RUN_TEST(test_a_hello_from_a_stranger_finds_it_too);
  RUN_TEST(test_says_hello_to_every_peer_every_second);
  RUN_TEST(test_sends_wire_frames_to_each_online_peer_sealed_for_it);
  RUN_TEST(test_drops_frames_when_no_peer_is_online);
  RUN_TEST(test_puts_air_frames_on_the_wire_but_never_back_on_the_air);
  RUN_TEST(test_own_frames_go_to_the_wire_and_the_air);
  RUN_TEST(test_a_frame_coming_back_from_the_wire_is_a_suspected_loop);
  RUN_TEST(test_answers_a_restarted_peer_at_once);
  RUN_TEST(test_refuses_a_restarted_peers_old_boot);
  RUN_TEST(test_drops_its_own_frame_coming_back_over_the_air);
  RUN_TEST(test_drops_a_frame_already_had_from_another_peer);
  RUN_TEST(test_cancels_a_queued_copy_another_gateway_put_on_the_wire);
  RUN_TEST(test_rejects_what_isnt_for_it);
  RUN_TEST(test_drops_repeated_packets);
  RUN_TEST(test_a_full_table_takes_a_newcomer_only_in_place_of_a_long_gone_peer);
  RUN_TEST(test_a_full_table_drops_even_an_announce_before_its_body);
  RUN_TEST(test_counts_unacknowledged_sends_and_full_queues);
  RUN_TEST(test_hands_accepted_air_frames_to_the_node);
  RUN_TEST(test_a_peer_is_missing_after_the_grace_period_unless_its_a_monitor);
  RUN_TEST(test_the_role_is_always_gateway);
  return UNITY_END();
}
