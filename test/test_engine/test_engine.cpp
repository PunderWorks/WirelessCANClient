// The task's logic in each mode: where frames from the air, the wire and the
// node go, and what stats report.
#include <string.h>
#include <unity.h>

#include <vector>

#include "wireless_can/engine.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

static const uint32_t NET = 0x5EED0001;
static const uint32_t MY_BOOT = 0x0B00B001;
static const uint32_t PEER_BOOT = 0x22220002;

static Mac peerMac() {
  Mac m;
  m.b[0] = 0x02;
  m.b[5] = 7;
  return m;
}

static Config config(Mode mode) {
  Config c;
  c.mode = mode;
  c.networkId = NET;
  memset(c.key, 0x31, sizeof c.key);
  c.nodeId = mode == Mode::Monitor ? 0 : 50;
  c.twaiTxPin = 5;
  c.twaiRxPin = 4;
  return c;
}

static Key key() {
  Key k;
  memset(k.b, 0x31, sizeof k.b);
  return k;
}

typedef std::vector<uint8_t> Bytes;

// A gateway peer, sealing its packets for this device.
struct Remote {
  uint32_t seq = 0;

  Header header(Kind kind) {
    Header h;
    h.kind = kind;
    h.networkId = NET;
    h.bootId = PEER_BOOT;
    h.seq = seq++;
    return h;
  }

  Bytes hello() {
    Hello h;
    h.nodeId = 41;
    uint8_t buf[MAX_PAYLOAD];
    return Bytes(buf, buf + encodeHello(header(Kind::Hello), h, key(), MY_BOOT, buf));
  }

  Bytes frames(const std::vector<Frame> &fs) {
    uint8_t buf[MAX_PAYLOAD];
    const size_t n = encodeFrames(header(Kind::Frames), fs.data(), fs.size(), key(), MY_BOOT, buf);
    TEST_ASSERT_TRUE(n > 0);
    return Bytes(buf, buf + n);
  }
};

static Frame ext(uint32_t id, uint8_t tag) {
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData(id, true, &tag, 1, f));
  return f;
}

static Frame std11(uint32_t id) {
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData(id, false, nullptr, 0, f));
  return f;
}

static Frame rtr(uint32_t id) {
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeRemote(id, true, 2, f));
  return f;
}

struct Sent {
  Outgoing where;
  Bytes bytes;
};

// The engine with its three rings, storage included.
struct Rig {
  uint8_t monitorStore[MonitorRing::bytesFor(32)];
  uint8_t rxStore[NodeRing::bytesFor(8)];
  uint8_t txStore[NodeRing::bytesFor(8)];
  MonitorRing monitor;
  NodeRing nodeRx;
  NodeRing nodeTx;
  Engine engine;
  Remote peer;

  explicit Rig(Mode mode, bool rings = true) {
    monitor.init(monitorStore, sizeof monitorStore);
    nodeRx.init(rxStore, sizeof rxStore);
    nodeTx.init(txStore, sizeof txStore);
    engine.start(config(mode), MY_BOOT, rings ? &monitor : nullptr, rings ? &nodeRx : nullptr,
                 rings ? &nodeTx : nullptr, 0);
  }

  void rx(const Bytes &p, uint64_t now) {
    engine.onAirPacket(peerMac(), p.data(), p.size(), -45, now);
  }

  std::vector<Sent> drain(uint64_t now);

  // The peer says HELLO, and everything that sets off is sent.
  void online(uint64_t now) {
    drain(now);
    rx(peer.hello(), now);
    drain(now);
  }

  std::vector<Frame> nodeFrames() {
    std::vector<Frame> v;
    Frame f;
    while (nodeRx.read(&f, 1) == 1) {
      v.push_back(f);
    }
    return v;
  }

  std::vector<ReceivedFrame> monitored() {
    std::vector<ReceivedFrame> v;
    ReceivedFrame rf;
    while (monitor.read(&rf, 1) == 1) {
      v.push_back(rf);
    }
    return v;
  }
};

std::vector<Sent> Rig::drain(uint64_t now) {
  std::vector<Sent> out;
  uint8_t buf[MAX_PAYLOAD];
  Outgoing where;
  while (engine.pollAir(now, buf, where)) {
    out.push_back(Sent{where, Bytes(buf, buf + where.len)});
  }
  return out;
}

static Packet decodeForPeer(const Bytes &b) {
  Receiver r;
  r.networkId = NET;
  r.key = key();
  r.bootId = PEER_BOOT;
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(b.data(), b.size(), r, p)));
  return p;
}

static Role roleAnnounced(Rig &rig) {
  const std::vector<Sent> sent = rig.drain(0);
  TEST_ASSERT_TRUE(sent.size() >= 1);
  TEST_ASSERT_TRUE(sent[0].where.broadcast);
  return decodeForPeer(sent[0].bytes).announce.role;
}

// ---- Tests -------------------------------------------------------------------

static void test_each_mode_announces_its_role() {
  Rig monitor(Mode::Monitor);
  Rig node(Mode::Node);
  Rig gateway(Mode::Gateway);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::Monitor),
                          static_cast<uint8_t>(roleAnnounced(monitor)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::AirNode),
                          static_cast<uint8_t>(roleAnnounced(node)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::Gateway),
                          static_cast<uint8_t>(roleAnnounced(gateway)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Mode::Node), static_cast<uint8_t>(node.engine.mode()));
}

static void test_a_monitor_rings_every_frame_and_gives_the_node_nothing() {
  Rig rig(Mode::Monitor);
  rig.online(0);
  rig.rx(rig.peer.frames({ext(0x18001000, 1), std11(0x123), rtr(0x55)}), 10);
  const std::vector<ReceivedFrame> seen = rig.monitored();
  TEST_ASSERT_EQUAL_UINT(3, seen.size());
  TEST_ASSERT_TRUE(seen[1].frame == std11(0x123));
  TEST_ASSERT_EQUAL_UINT8(41, seen[0].peerNodeId);
  TEST_ASSERT_EQUAL_UINT(0, rig.nodeFrames().size());
  // Its send ring is ignored: a monitor sends no frames.
  TEST_ASSERT_TRUE(rig.nodeTx.tryPush(ext(0x18000001, 9)));
  rig.engine.pullOwnFrames(20);
  TEST_ASSERT_EQUAL_UINT(0, rig.drain(5000).size());
  TEST_ASSERT_FALSE(rig.engine.hasWireFrames());
}

static void test_a_node_gets_dronecan_frames_and_sends_its_own_to_the_air() {
  Rig rig(Mode::Node);
  rig.online(0);
  rig.rx(rig.peer.frames({ext(0x18001000, 1), std11(0x123), rtr(0x55), ext(0x18001000, 2)}), 10);
  const std::vector<Frame> got = rig.nodeFrames();
  TEST_ASSERT_EQUAL_UINT(2, got.size());
  TEST_ASSERT_TRUE(got[0] == ext(0x18001000, 1));
  TEST_ASSERT_TRUE(got[1] == ext(0x18001000, 2));
  TEST_ASSERT_EQUAL_UINT(4, rig.monitored().size());  // the monitor sees all four
  TEST_ASSERT_EQUAL_UINT32(2, rig.engine.snapshot(10).nodeRxIgnored);

  TEST_ASSERT_TRUE(rig.nodeTx.tryPush(ext(0x18000001, 9)));
  rig.engine.pullOwnFrames(20);
  TEST_ASSERT_EQUAL_UINT64(1020, rig.engine.nextDeadline());
  const std::vector<Sent> sent = rig.drain(1020);
  TEST_ASSERT_EQUAL_UINT(1, sent.size());
  const Packet p = decodeForPeer(sent[0].bytes);
  TEST_ASSERT_EQUAL_UINT(1, p.frameCount);
  Frame f;
  FrameReader r(p);
  TEST_ASSERT_TRUE(r.next(f));
  TEST_ASSERT_TRUE(f == ext(0x18000001, 9));
  // Never echoed back to the node, and no wire in node mode.
  TEST_ASSERT_EQUAL_UINT(0, rig.nodeFrames().size());
  Frame w;
  TEST_ASSERT_FALSE(rig.engine.nextWireFrame(1020, w));
  rig.engine.onWireFrame(ext(0x18000002, 1), 1030);  // ignored outside gateway mode
  TEST_ASSERT_EQUAL_UINT(0, rig.nodeFrames().size());
}

static void test_a_gateway_gives_the_node_air_and_wire_frames_once() {
  Rig rig(Mode::Gateway);
  rig.online(0);
  // From the air: to the wire, the monitor, and (DroneCAN only) the node.
  rig.rx(rig.peer.frames({ext(0x18001000, 1), std11(0x123)}), 10);
  TEST_ASSERT_TRUE(rig.engine.hasWireFrames());
  std::vector<Frame> got = rig.nodeFrames();
  TEST_ASSERT_EQUAL_UINT(1, got.size());
  TEST_ASSERT_TRUE(got[0] == ext(0x18001000, 1));
  TEST_ASSERT_EQUAL_UINT(2, rig.monitored().size());
  // Put on the wire, then heard back from it: an echo, not given again.
  Frame w;
  while (rig.engine.nextWireFrame(11, w)) {
    rig.engine.onWireFrame(w, 12);
  }
  TEST_ASSERT_EQUAL_UINT(0, rig.nodeFrames().size());
  TEST_ASSERT_EQUAL_UINT32(2, rig.engine.snapshot(12).loopSuspect);
  // From another node on the wire: to the node and the air.
  rig.engine.onWireFrame(ext(0x18002000, 3), 20);
  got = rig.nodeFrames();
  TEST_ASSERT_EQUAL_UINT(1, got.size());
  TEST_ASSERT_TRUE(got[0] == ext(0x18002000, 3));
  TEST_ASSERT_EQUAL_UINT(1, rig.drain(1020).size());
  // An echo of its own air frame coming back over the air is still
  // monitored.
  rig.rx(rig.peer.frames({ext(0x18002000, 3)}), 1030);
  TEST_ASSERT_EQUAL_UINT(1, rig.monitored().size());
  TEST_ASSERT_EQUAL_UINT(0, rig.nodeFrames().size());
}

static void test_a_gateways_own_frames_go_to_the_wire_and_the_air() {
  Rig rig(Mode::Gateway);
  rig.online(0);
  TEST_ASSERT_TRUE(rig.nodeTx.tryPush(ext(0x18000001, 9)));
  rig.engine.pullOwnFrames(20);
  Frame w;
  TEST_ASSERT_TRUE(rig.engine.nextWireFrame(20, w));
  TEST_ASSERT_TRUE(w == ext(0x18000001, 9));
  TEST_ASSERT_EQUAL_UINT(1, rig.drain(1020).size());
  TEST_ASSERT_EQUAL_UINT(0, rig.nodeFrames().size());  // never echoed to the node
}

static void test_the_node_ring_drops_the_oldest_when_full() {
  Rig rig(Mode::Node);
  rig.online(0);
  std::vector<Frame> many;
  for (uint8_t i = 0; i < 12; i++) {
    many.push_back(ext(0x18001000, i));
  }
  rig.rx(rig.peer.frames(many), 10);
  const std::vector<Frame> got = rig.nodeFrames();
  TEST_ASSERT_EQUAL_UINT(8, got.size());
  TEST_ASSERT_TRUE(got[0] == ext(0x18001000, 4));
  TEST_ASSERT_EQUAL_UINT32(4, rig.nodeRx.dropped());
}

static void test_runs_without_rings() {
  Rig rig(Mode::Gateway, false);
  rig.online(0);
  rig.rx(rig.peer.frames({ext(0x18001000, 1)}), 10);
  rig.engine.onWireFrame(ext(0x18002000, 3), 20);
  rig.engine.pullOwnFrames(30);
  TEST_ASSERT_EQUAL_UINT32(1, rig.engine.snapshot(30).air.framesFromAir);
  TEST_ASSERT_EQUAL_UINT32(0, rig.engine.snapshot(30).nodeRxIgnored);
}

static void test_snapshot_reports_the_peers() {
  Rig rig(Mode::Node);
  LinkStats s = rig.engine.snapshot(0);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Mode::Node), static_cast<uint8_t>(s.mode));
  TEST_ASSERT_EQUAL_UINT8(0, s.peerCount);
  rig.online(1000);
  rig.rx(rig.peer.frames({ext(0x18001000, 1)}), 2000);
  s = rig.engine.snapshot(3000);
  TEST_ASSERT_EQUAL_UINT8(1, s.peerCount);
  const PeerInfo &p = s.peers[0];
  TEST_ASSERT_TRUE(p.mac == peerMac());
  TEST_ASSERT_TRUE(p.hasRole);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::Gateway), static_cast<uint8_t>(p.role));
  TEST_ASSERT_EQUAL_UINT8(41, p.nodeId);
  TEST_ASSERT_EQUAL_HEX32(PEER_BOOT, p.bootId);
  TEST_ASSERT_EQUAL_INT8(-45, p.rssiDbm);
  TEST_ASSERT_TRUE(p.online);
  TEST_ASSERT_EQUAL_UINT16(1, p.lastHeardMs);
  TEST_ASSERT_EQUAL_UINT32(2, p.stats.packetsRx);
  TEST_ASSERT_EQUAL_UINT32(1, s.air.framesFromAir);
  TEST_ASSERT_FALSE(rig.engine.snapshot(5000000).peers[0].online);
  // Stats of the gateway come from the gateway.
  Rig gw(Mode::Gateway);
  gw.engine.onAirSent(false);
  TEST_ASSERT_EQUAL_UINT32(1, gw.engine.snapshot(0).air.airTxFailed);
}

static void test_stopped_it_does_nothing() {
  Rig rig(Mode::Node);
  rig.online(0);
  rig.engine.stop();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Mode::Off), static_cast<uint8_t>(rig.engine.mode()));
  rig.rx(rig.peer.frames({ext(0x18001000, 1)}), 10);
  rig.engine.pullOwnFrames(10);
  rig.engine.onAirSent(false);
  uint8_t buf[MAX_PAYLOAD];
  Outgoing where;
  Mac m;
  TEST_ASSERT_FALSE(rig.engine.pollAir(10, buf, where));
  TEST_ASSERT_FALSE(rig.engine.takeRemoved(m));
  TEST_ASSERT_EQUAL_UINT64(UINT64_MAX, rig.engine.nextDeadline());
  TEST_ASSERT_EQUAL_UINT8(0, rig.engine.snapshot(10).peerCount);
  TEST_ASSERT_EQUAL_UINT(0, rig.nodeFrames().size());
  // And it starts again, in another mode, as a new boot.
  Config c = config(Mode::Gateway);
  rig.engine.start(c, MY_BOOT + 1, &rig.monitor, &rig.nodeRx, &rig.nodeTx, 20);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Mode::Gateway),
                          static_cast<uint8_t>(rig.engine.mode()));
  TEST_ASSERT_EQUAL_UINT8(0, rig.engine.snapshot(20).peerCount);
  TEST_ASSERT_TRUE(rig.engine.pollAir(20, buf, where));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_each_mode_announces_its_role);
  RUN_TEST(test_a_monitor_rings_every_frame_and_gives_the_node_nothing);
  RUN_TEST(test_a_node_gets_dronecan_frames_and_sends_its_own_to_the_air);
  RUN_TEST(test_a_gateway_gives_the_node_air_and_wire_frames_once);
  RUN_TEST(test_a_gateways_own_frames_go_to_the_wire_and_the_air);
  RUN_TEST(test_the_node_ring_drops_the_oldest_when_full);
  RUN_TEST(test_runs_without_rings);
  RUN_TEST(test_snapshot_reports_the_peers);
  RUN_TEST(test_stopped_it_does_nothing);
  return UNITY_END();
}
