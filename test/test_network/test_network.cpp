// A simulated droid: several gateways, each on its own wire, joined by a
// lossy air. Checks discovery and the forwarding rules end to end. A port of
// WirelessCAN's src/core/tests/network.rs.
#include <string.h>
#include <unity.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

#include "wireless_can/gateway.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

static const uint32_t NET = 0x5EED0001;
static const uint64_t STEP_US = 100;

static Key keyOf(const char *s) {
  Key k;
  memcpy(k.b, s, sizeof k.b);
  return k;
}

static const Key KEY = keyOf("droid key 16 byt");

static Mac mac(size_t n) {
  Mac m;
  m.b[0] = 0x02;
  m.b[5] = static_cast<uint8_t>(n + 1);
  return m;
}

static StationConfig config(size_t i, uint32_t networkId, const Key &key, uint32_t bootId) {
  StationConfig c;
  c.networkId = networkId;
  c.key = key;
  c.bootId = bootId;
  c.nodeId = static_cast<uint8_t>(40 + i);
  c.swMinor = 2;
  c.batchUs = 1000;
  return c;
}

static Frame frame(uint32_t n) {
  uint8_t le[4] = {static_cast<uint8_t>(n), static_cast<uint8_t>(n >> 8),
                   static_cast<uint8_t>(n >> 16), static_cast<uint8_t>(n >> 24)};
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData((24u << 24) | 0x1000 | n, true, le, 4, f));
  return f;
}

typedef std::vector<uint8_t> Bytes;
typedef std::vector<Frame> Frames;

struct Board {
  Mac mac;
  size_t wire;
  std::unique_ptr<Gateway> gateway;
};

// A packet that crossed the air: from board, to board, payload.
struct InFlight {
  size_t from;
  size_t to;
  Bytes payload;
};

struct NetworkSpec {
  size_t wire;
  uint32_t networkId;
  Key key;
};

struct Sim {
  std::vector<Board> boards;
  // Every frame seen on each wire, in order.
  std::vector<Frames> wires;
  uint64_t now = 0;
  // Whether a packet from one board reaches another (true = lost).
  std::function<bool(size_t, size_t, const Bytes &)> lose = [](size_t, size_t, const Bytes &) {
    return false;
  };
  std::vector<InFlight> heard;

  // One board per entry, giving its wire, all in one network. Nothing is
  // configured but the network ID and key: the boards find each other.
  explicit Sim(const std::vector<size_t> &wireOf) {
    std::vector<NetworkSpec> specs;
    for (size_t w : wireOf) {
      specs.push_back(NetworkSpec{w, NET, KEY});
    }
    init(specs);
  }

  explicit Sim(const std::vector<NetworkSpec> &specs) { init(specs); }

  void init(const std::vector<NetworkSpec> &specs) {
    size_t wireCount = 0;
    for (size_t i = 0; i < specs.size(); i++) {
      addBoard(specs[i].wire, config(i, specs[i].networkId, specs[i].key, 0x100 + i));
      wireCount = std::max(wireCount, specs[i].wire + 1);
    }
    wires.resize(wireCount);
  }

  void addBoard(size_t wire, const StationConfig &c) {
    Board b;
    b.mac = mac(boards.size());
    b.wire = wire;
    b.gateway.reset(new Gateway(c, now));
    boards.push_back(std::move(b));
    if (wires.size() <= wire) {
      wires.resize(wire + 1);
    }
  }

  Gateway &g(size_t i) { return *boards[i].gateway; }

  // Board `i` restarts with a new boot ID.
  void reboot(size_t i, uint32_t bootId) {
    boards[i].gateway.reset(new Gateway(config(i, NET, KEY, bootId), now));
  }

  // Delivers a payload as if board `from` had sent it to board `to` now.
  void inject(size_t from, size_t to, const Bytes &payload) {
    g(to).onAirPacket(boards[from].mac, payload.data(), payload.size(), -55, now);
  }

  // A node on `wire` sends `frame`: every gateway on that wire hears it.
  void send(size_t wire, const Frame &f) {
    wires[wire].push_back(f);
    for (Board &b : boards) {
      if (b.wire == wire) {
        b.gateway->onWireFrame(f, now);
      }
    }
  }

  void step() {
    std::vector<InFlight> flying;
    for (size_t i = 0; i < boards.size(); i++) {
      uint8_t buf[MAX_PAYLOAD];
      Outgoing out;
      while (g(i).air().pollAir(now, buf, out)) {
        const Bytes payload(buf, buf + out.len);
        if (out.broadcast) {
          for (size_t j = 0; j < boards.size(); j++) {
            if (j != i) {
              flying.push_back(InFlight{i, j, payload});
            }
          }
        } else {
          size_t j = 0;
          while (j < boards.size() && boards[j].mac != out.to) {
            j++;
          }
          TEST_ASSERT_TRUE(j < boards.size());
          flying.push_back(InFlight{i, j, payload});
        }
      }
    }
    for (const InFlight &f : flying) {
      if (lose(f.from, f.to, f.payload)) {
        continue;
      }
      inject(f.from, f.to, f.payload);
      heard.push_back(f);
    }
    for (size_t i = 0; i < boards.size(); i++) {
      Frame f;
      while (g(i).nextWireFrame(now, f)) {
        const size_t wire = boards[i].wire;
        wires[wire].push_back(f);
        // Every other controller on the wire hears it; the sender doesn't.
        for (size_t j = 0; j < boards.size(); j++) {
          if (j != i && boards[j].wire == wire) {
            g(j).onWireFrame(f, now);
          }
        }
      }
    }
    now += STEP_US;
  }

  void runFor(uint64_t us) {
    const uint64_t end = now + us;
    while (now < end) {
      step();
    }
  }

  // Long enough for every board's boot ANNOUNCE, and the HELLOs it sets off,
  // to bring its peers online.
  void settle() { runFor(10 * STEP_US); }

  // The last FRAMES packet that crossed from `from` to `to`.
  Bytes lastFrames(size_t from, size_t to) const {
    for (size_t k = heard.size(); k-- > 0;) {
      const InFlight &f = heard[k];
      if (f.from == from && f.to == to && f.payload[3] == 0) {
        return f.payload;
      }
    }
    TEST_FAIL_MESSAGE("no FRAMES packet crossed");
    return Bytes();
  }

  GatewayStats stats(size_t board) { return g(board).stats(); }
  size_t peerCount(size_t board) { return g(board).air().peers().count(); }
  size_t onlineCount(size_t board) { return g(board).air().peers().onlineCount(now); }
};

static bool sameFrames(const Frames &want, const Frames &got) {
  if (want.size() != got.size()) {
    return false;
  }
  for (size_t i = 0; i < want.size(); i++) {
    if (!(want[i] == got[i])) {
      return false;
    }
  }
  return true;
}

#define ASSERT_FRAMES(want, got) TEST_ASSERT_TRUE(sameFrames((want), (got)))

static Frames range(uint32_t from, uint32_t to) {
  Frames v;
  for (uint32_t n = from; n < to; n++) {
    v.push_back(frame(n));
  }
  return v;
}

// The frames of `wire` that are in `set`, in order.
static Frames only(const Frames &wire, const Frames &set) {
  Frames v;
  for (const Frame &f : wire) {
    for (const Frame &s : set) {
      if (f == s) {
        v.push_back(f);
        break;
      }
    }
  }
  return v;
}

static void test_boards_find_each_other_from_cold() {
  Sim sim({0, 1, 2});
  sim.step();
  for (size_t b = 0; b < 3; b++) {
    TEST_ASSERT_EQUAL_UINT(2, sim.peerCount(b));
  }
  sim.settle();
  for (size_t b = 0; b < 3; b++) {
    TEST_ASSERT_EQUAL_UINT(2, sim.onlineCount(b));
    // Node IDs come from the ANNOUNCE, so both peers are known by theirs.
    const PeerTable &t = sim.g(b).air().peers();
    for (size_t i = 0; i < 2; i++) {
      TEST_ASSERT_TRUE(t.get(i)->nodeId >= 40 && t.get(i)->nodeId <= 42);
    }
  }
  // A board powered up later joins within a step or two.
  Sim later({0, 1});
  later.runFor(3000000);
  later.addBoard(2, config(2, NET, KEY, 0x777));
  later.runFor(3 * STEP_US);
  for (size_t b = 0; b < 3; b++) {
    TEST_ASSERT_EQUAL_UINT(2, later.onlineCount(b));
  }
  later.send(2, frame(9));
  later.runFor(2000);
  ASSERT_FRAMES(Frames{frame(9)}, later.wires[0]);
}

static void test_a_board_with_the_wrong_key_is_ignored() {
  Sim sim(std::vector<NetworkSpec>{{0, NET, KEY}, {1, NET, keyOf("another droid ky")}});
  sim.settle();
  sim.send(0, frame(1));
  sim.runFor(20000);
  TEST_ASSERT_TRUE(sim.wires[1].empty());
  for (size_t b = 0; b < 2; b++) {
    TEST_ASSERT_EQUAL_UINT(0, sim.peerCount(b));
    TEST_ASSERT_TRUE(sim.stats(b).air.packetsRejected > 0);
  }
}

static void test_a_recording_cant_be_replayed_after_the_receiver_restarts() {
  Sim sim({0, 1});
  sim.settle();
  sim.send(0, frame(1));
  sim.runFor(2000);
  const Bytes recorded = sim.lastFrames(0, 1);
  sim.reboot(1, 0xB00B);
  sim.settle();
  const uint32_t rejected = sim.stats(1).air.packetsRejected;
  sim.inject(0, 1, recorded);
  sim.runFor(2000);
  ASSERT_FRAMES(Frames{frame(1)}, sim.wires[1]);  // sealed for the old boot: refused
  TEST_ASSERT_EQUAL_UINT32(rejected + 1, sim.stats(1).air.packetsRejected);
}

static void test_a_recording_cant_be_replayed_after_the_sender_restarts() {
  Sim sim({0, 1});
  sim.settle();
  sim.send(0, frame(1));
  sim.runFor(2000);
  const Bytes recorded = sim.lastFrames(0, 1);
  sim.reboot(0, 0xB00B);
  sim.settle();
  // Board 0 has numbered from 0 again, so the old recording is ahead of it,
  // but its boot is retired.
  sim.inject(0, 1, recorded);
  sim.runFor(2000);
  ASSERT_FRAMES(Frames{frame(1)}, sim.wires[1]);
  sim.send(0, frame(2));
  sim.runFor(2000);
  ASSERT_FRAMES((Frames{frame(1), frame(2)}), sim.wires[1]);  // the link itself is fine
}

static void test_every_frame_reaches_every_other_wire_once() {
  // Body, dome plate, dome.
  Sim sim({0, 1, 2});
  sim.settle();
  for (uint32_t n = 0; n < 5; n++) {
    sim.send(0, frame(n));
    sim.send(2, frame(100 + n));
  }
  sim.runFor(20000);
  const Frames fromBody = range(0, 5);
  const Frames fromDome = range(100, 105);
  // The dome plate gets both, each once and in order.
  ASSERT_FRAMES(fromBody, only(sim.wires[1], fromBody));
  ASSERT_FRAMES(fromDome, only(sim.wires[1], fromDome));
  // Each end gets the other's, and nothing of its own comes back.
  ASSERT_FRAMES(fromBody, only(sim.wires[2], fromBody));
  ASSERT_FRAMES(fromDome, only(sim.wires[0], fromDome));
  ASSERT_FRAMES(fromBody, only(sim.wires[0], fromBody));  // no echo on the body bus
  ASSERT_FRAMES(fromDome, only(sim.wires[2], fromDome));  // no echo on the dome bus
  for (size_t b = 0; b < 3; b++) {
    TEST_ASSERT_EQUAL_UINT32(0, sim.stats(b).loopSuspect);
    TEST_ASSERT_EQUAL_UINT32(b != 1 ? 5 : 0, sim.stats(b).air.framesToAir);
  }
}

static void test_a_long_stream_keeps_its_order_across_packets() {
  Sim sim({0, 1});
  sim.settle();
  const Frames sent = range(0, 60);
  for (const Frame &f : sent) {
    sim.send(0, f);
  }
  sim.runFor(20000);
  ASSERT_FRAMES(sent, sim.wires[1]);
  TEST_ASSERT_EQUAL_UINT32(60, sim.stats(1).air.framesFromAir);
}

static void test_an_urgent_frame_crosses_without_waiting_for_the_window() {
  Sim sim({0, 1});
  sim.settle();
  const uint8_t one = 1;
  Frame urgent;
  TEST_ASSERT_TRUE(Frame::makeData((8u << 24) | 0x77, true, &one, 1, urgent));
  sim.send(0, urgent);
  sim.step();
  ASSERT_FRAMES(Frames{urgent}, sim.wires[1]);
  const Frame routine = frame(1);
  sim.send(0, routine);
  sim.runFor(500);
  ASSERT_FRAMES(Frames{urgent}, sim.wires[1]);  // a routine frame waits for the 1 ms window
  sim.runFor(1000);
  ASSERT_FRAMES((Frames{urgent, routine}), sim.wires[1]);
}

static void test_lost_packets_are_counted_per_peer() {
  Sim sim({0, 1, 2});
  sim.settle();
  // Lose every other FRAMES packet from the body (board 0) to the dome
  // (board 2).
  int count = 0;
  sim.lose = [&count](size_t from, size_t to, const Bytes &payload) {
    if (from == 0 && to == 2 && payload[3] == 0) {
      count++;
      return count % 2 == 0;
    }
    return false;
  };
  for (uint32_t n = 0; n < 6; n++) {
    sim.send(0, frame(n));
    sim.runFor(2000);  // one packet each
  }
  TEST_ASSERT_EQUAL_UINT(6, sim.wires[1].size());  // the dome plate got every frame
  TEST_ASSERT_EQUAL_UINT(3, sim.wires[2].size());  // the dome got every other one
  const PeerTable &t = sim.g(2).air().peers();
  const Peer *body = t.get(static_cast<size_t>(t.find(mac(0))));
  TEST_ASSERT_NOT_NULL(body);
  // The gap before the last packet isn't seen yet.
  TEST_ASSERT_EQUAL_UINT32(2, body->stats.packetsLost);
}

static void test_a_second_gateway_on_one_wire_is_caught_and_does_not_loop() {
  // Boards 1 and 2 are both on wire 1: a wiring fault. Both get the body's
  // frame in the same step; whichever puts it on the wire first, the other
  // cancels its queued copy.
  Sim sim({0, 1, 1});
  sim.settle();
  sim.send(0, frame(1));
  sim.runFor(20000);
  ASSERT_FRAMES(Frames{frame(1)}, sim.wires[1]);
  ASSERT_FRAMES(Frames{frame(1)}, sim.wires[0]);  // no echo on the body bus
  TEST_ASSERT_TRUE(sim.stats(1).loopSuspect + sim.stats(2).loopSuspect >= 1);
  sim.runFor(200000);
  TEST_ASSERT_EQUAL_UINT(1, sim.wires[1].size());  // no loop
}

static void test_a_second_gateway_that_hears_the_wire_first_does_not_loop() {
  // Board 2 never gets the body's packet over the air, so it first hears the
  // frame on its wire (from board 1) and forwards it, as it would any local
  // frame. Everyone else recognises it.
  Sim sim({0, 1, 1});
  sim.settle();
  sim.lose = [](size_t from, size_t to, const Bytes &payload) {
    return from == 0 && to == 2 && payload[3] == 0;
  };
  sim.send(0, frame(1));
  sim.runFor(200000);
  ASSERT_FRAMES(Frames{frame(1)}, sim.wires[1]);
  ASSERT_FRAMES(Frames{frame(1)}, sim.wires[0]);  // the body drops its own frame coming back
  TEST_ASSERT_EQUAL_UINT32(1, sim.stats(0).loopSuspect);
  TEST_ASSERT_EQUAL_UINT32(1, sim.stats(1).loopSuspect);  // board 1 already put it on the wire
}

static void test_a_wire_with_two_gateways_still_sends_each_frame_once() {
  Sim sim({0, 1, 1});
  sim.settle();
  sim.send(1, frame(7));
  sim.runFor(200000);
  ASSERT_FRAMES(Frames{frame(7)}, sim.wires[0]);  // the second copy from the air is dropped
  ASSERT_FRAMES(Frames{frame(7)}, sim.wires[1]);
}

static void test_another_droids_network_is_ignored() {
  Sim sim(std::vector<NetworkSpec>{{0, NET, KEY}, {1, NET + 1, KEY}});
  sim.settle();
  sim.send(0, frame(1));
  sim.runFor(20000);
  TEST_ASSERT_TRUE(sim.wires[1].empty());
  TEST_ASSERT_TRUE(sim.stats(1).air.packetsRejected > 0);
  TEST_ASSERT_EQUAL_UINT32(1, sim.stats(0).air.framesNoPeer);  // board 0 never saw a peer
  TEST_ASSERT_EQUAL_UINT(0, sim.peerCount(1));
}

static void test_the_link_survives_a_peer_restarting() {
  Sim sim({0, 1});
  sim.settle();
  sim.send(0, frame(1));
  sim.runFor(5000);
  // Board 0 reboots: a new gateway with a new boot ID, sequence starting
  // over.
  sim.reboot(0, 0xABCD);
  sim.settle();
  sim.send(0, frame(2));
  sim.runFor(5000);
  ASSERT_FRAMES((Frames{frame(1), frame(2)}), sim.wires[1]);
  TEST_ASSERT_EQUAL_UINT32(0, sim.g(1).air().peers().get(0)->stats.packetsDuplicate);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_boards_find_each_other_from_cold);
  RUN_TEST(test_a_board_with_the_wrong_key_is_ignored);
  RUN_TEST(test_a_recording_cant_be_replayed_after_the_receiver_restarts);
  RUN_TEST(test_a_recording_cant_be_replayed_after_the_sender_restarts);
  RUN_TEST(test_every_frame_reaches_every_other_wire_once);
  RUN_TEST(test_a_long_stream_keeps_its_order_across_packets);
  RUN_TEST(test_an_urgent_frame_crosses_without_waiting_for_the_window);
  RUN_TEST(test_lost_packets_are_counted_per_peer);
  RUN_TEST(test_a_second_gateway_on_one_wire_is_caught_and_does_not_loop);
  RUN_TEST(test_a_second_gateway_that_hears_the_wire_first_does_not_loop);
  RUN_TEST(test_a_wire_with_two_gateways_still_sends_each_frame_once);
  RUN_TEST(test_another_droids_network_is_ignored);
  RUN_TEST(test_the_link_survives_a_peer_restarting);
  return UNITY_END();
}
