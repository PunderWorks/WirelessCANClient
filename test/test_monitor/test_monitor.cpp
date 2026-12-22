// Monitor mode end to end: packets in from the "Wi-Fi task", frames, stats
// and HELLOs out to the "loop", live settings, and the two sides racing.
#include <atomic>
#include <thread>

#include <string.h>
#include <unity.h>

#include "wireless_can/monitor.h"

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

static const Mac BODY = mac(1);
static const Mac DOME = mac(2);

struct Buf {
  uint8_t b[MAX_PAYLOAD];
  size_t len;
};

static Header header(uint16_t seq, uint32_t net = NET) {
  Header h;
  h.networkId = net;
  h.bootId = 7;
  h.seq = seq;
  return h;
}

static Buf hello(uint16_t seq, uint8_t nodeId, uint32_t net = NET) {
  Buf p;
  Hello h;
  h.nodeId = nodeId;
  p.len = encodeHello(header(seq, net), h, p.b);
  return p;
}

static Buf frames(uint16_t seq, size_t n, uint32_t firstId = 0x100) {
  Frame f[MAX_FRAMES_PER_PACKET];
  for (size_t i = 0; i < n; i++) {
    const uint8_t tag = static_cast<uint8_t>(i);
    TEST_ASSERT_TRUE(Frame::makeData(firstId + static_cast<uint32_t>(i), true, &tag, 1, f[i]));
  }
  Buf p;
  p.len = encodeFrames(header(seq), f, n, p.b);
  return p;
}

static uint8_t g_storage[MonitorRing::bytesFor(64)];

static MonitorConfig config(const Mac *peers, size_t n) {
  MonitorConfig c;
  c.networkId = NET;
  c.bootId = 0xB00B;
  c.swMajor = 1;
  c.swMinor = 2;
  c.peers = peers;
  c.peerCount = n;
  c.ringStorage = g_storage;
  c.ringBytes = sizeof g_storage;
  return c;
}

static void begin(Monitor &m) {
  const Mac peers[] = {BODY, DOME};
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(m.begin(config(peers, 2), 0)));
}

static void feed(Monitor &m, const Mac &from, const Buf &p, uint64_t nowUs = 0) {
  m.onReceive(from, p.b, p.len, -55, nowUs);
}

static MonitorStats stats(const Monitor &m) {
  MonitorStats s;
  TEST_ASSERT_TRUE(m.stats(s));
  return s;
}

static void test_frames_reach_the_ring_with_their_gateway() {
  Monitor m;
  begin(m);
  TEST_ASSERT_EQUAL_UINT(64, m.ringCapacity());
  feed(m, DOME, hello(0, 41));
  feed(m, DOME, frames(1, 3), 2000);
  ReceivedFrame out[8];
  TEST_ASSERT_EQUAL_UINT(3, m.read(out, 8));
  for (size_t i = 0; i < 3; i++) {
    TEST_ASSERT_EQUAL_HEX32(0x100 + i, out[i].frame.id);
    TEST_ASSERT_TRUE(out[i].peer == DOME);
    TEST_ASSERT_EQUAL_UINT8(41, out[i].peerNodeId);
    TEST_ASSERT_EQUAL_UINT64(2000, out[i].rxUs);
    TEST_ASSERT_EQUAL_INT8(-55, out[i].rssiDbm);
  }
  TEST_ASSERT_EQUAL_UINT(0, m.read(out, 8));
}

static void test_stats_per_link_and_overall() {
  Monitor m;
  begin(m);
  feed(m, BODY, hello(0, 40), 100);
  feed(m, BODY, frames(3, 2), 200);  // 2 lost
  feed(m, BODY, frames(3, 2), 300);  // duplicate
  const uint8_t wcb[] = "pass:cmd";
  m.onReceive(DOME, wcb, sizeof wcb, -70, 400);

  const MonitorStats s = stats(m);
  TEST_ASSERT_EQUAL_UINT32(2, s.totals.packetsRx);
  TEST_ASSERT_EQUAL_UINT32(2, s.totals.framesRx);
  TEST_ASSERT_EQUAL_UINT32(1, s.totals.packetsDuplicate);
  TEST_ASSERT_EQUAL_UINT32(1, s.totals.packetsForeign);
  const Peer &body = s.peers.at(0);
  TEST_ASSERT_EQUAL_UINT32(2, body.stats.packetsRx);
  TEST_ASSERT_EQUAL_UINT32(2, body.stats.packetsLost);
  TEST_ASSERT_EQUAL_UINT32(1, body.stats.packetsDuplicate);
  TEST_ASSERT_EQUAL_UINT8(40, body.nodeId);
  TEST_ASSERT_TRUE(body.isOnline(1000));
  TEST_ASSERT_EQUAL_UINT16(0, body.lastHeardMs(300));
  TEST_ASSERT_EQUAL_UINT32(1, s.peers.at(1).stats.packetsForeign);
  TEST_ASSERT_FALSE(s.peers.at(1).isOnline(1000));
}

static void test_a_full_ring_drops_the_oldest_and_says_so() {
  Monitor m;
  begin(m);
  for (uint16_t seq = 0; seq < 5; seq++) {
    feed(m, BODY, frames(seq, 18, seq * 100u));  // 90 frames into 64 slots
  }
  ReceivedFrame out[64];
  TEST_ASSERT_EQUAL_UINT(64, m.read(out, 64));
  TEST_ASSERT_EQUAL_UINT32(26, stats(m).ringDropped);
  TEST_ASSERT_EQUAL_HEX32(4 * 100 + 17, out[63].frame.id);  // the newest kept
}

static void test_says_hello_and_answers_new_peers() {
  Monitor m;
  begin(m);
  uint8_t out[MAX_PAYLOAD];
  size_t n = m.poll(0, out);
  TEST_ASSERT_EQUAL_UINT(HELLO_LEN, n);
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(out, n, p)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Role::Monitor), static_cast<uint8_t>(p.hello.role));
  TEST_ASSERT_EQUAL_HEX16(0xB00B, p.header.bootId);
  TEST_ASSERT_EQUAL_UINT8(1, p.hello.swMajor);
  TEST_ASSERT_EQUAL_UINT(0, m.poll(10, out));

  feed(m, BODY, hello(0, 40), 20);  // a new peer: answer now
  TEST_ASSERT_EQUAL_UINT(HELLO_LEN, m.poll(30, out));
  feed(m, BODY, hello(1, 40), 40);  // not new
  TEST_ASSERT_EQUAL_UINT(0, m.poll(50, out));
  TEST_ASSERT_EQUAL_UINT(HELLO_LEN, m.poll(30 + HELLO_INTERVAL_US, out));
}

static void test_disabled_it_hears_and_says_nothing() {
  Monitor m;
  begin(m);
  m.setEnabled(false);
  TEST_ASSERT_FALSE(m.enabled());
  uint8_t out[MAX_PAYLOAD];
  TEST_ASSERT_EQUAL_UINT(0, m.poll(0, out));
  feed(m, BODY, frames(0, 2));
  ReceivedFrame rx[4];
  TEST_ASSERT_EQUAL_UINT(0, m.read(rx, 4));
  TEST_ASSERT_EQUAL_UINT32(0, stats(m).totals.packetsRx);

  m.setEnabled(true);
  TEST_ASSERT_EQUAL_UINT(HELLO_LEN, m.poll(5, out));  // back: hello at once
  feed(m, BODY, frames(1, 2));
  TEST_ASSERT_EQUAL_UINT(2, m.read(rx, 4));
}

static void test_begin_can_start_disabled() {
  Monitor m;
  const Mac peers[] = {BODY};
  MonitorConfig c = config(peers, 1);
  c.enabled = false;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(m.begin(c, 0)));
  TEST_ASSERT_FALSE(m.enabled());
  uint8_t out[MAX_PAYLOAD];
  TEST_ASSERT_EQUAL_UINT(0, m.poll(0, out));
}

static void test_a_bad_peer_list_at_begin_leaves_it_off() {
  Monitor m;
  const Mac twice[] = {BODY, BODY};
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PeerListError::Duplicate),
                          static_cast<uint8_t>(m.begin(config(twice, 2), 0)));
  TEST_ASSERT_FALSE(m.enabled());
  feed(m, BODY, frames(0, 1));
  uint8_t out[MAX_PAYLOAD];
  TEST_ASSERT_EQUAL_UINT(0, m.poll(0, out));
}

static void test_set_peers_live() {
  Monitor m;
  begin(m);
  feed(m, BODY, frames(0, 1));
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(m.setPeers(&DOME, 1)));
  MonitorStats s = stats(m);
  TEST_ASSERT_EQUAL_UINT(1, s.peers.size());
  TEST_ASSERT_EQUAL_UINT32(0, s.totals.packetsRx);  // starts over
  feed(m, BODY, frames(1, 1));                       // no longer a peer
  feed(m, DOME, frames(0, 1));
  s = stats(m);
  TEST_ASSERT_EQUAL_UINT32(1, s.totals.packetsRejected);
  TEST_ASSERT_EQUAL_UINT32(1, s.totals.packetsRx);

  const Mac twice[] = {BODY, BODY};
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PeerListError::Duplicate),
                          static_cast<uint8_t>(m.setPeers(twice, 2)));
  TEST_ASSERT_TRUE(stats(m).peers.at(0).mac == DOME);  // unchanged
}

static void test_set_network_id_live() {
  Monitor m;
  begin(m);
  uint8_t out[MAX_PAYLOAD];
  m.poll(0, out);
  m.setNetworkId(NET + 1);
  // Announced at once, under the new ID.
  const size_t n = m.poll(10, out);
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(out, n, p)));
  TEST_ASSERT_EQUAL_UINT32(NET + 1, p.header.networkId);
  // The old network is now rejected; the peers are kept.
  feed(m, BODY, hello(0, 40));
  feed(m, DOME, hello(0, 41, NET + 1));
  const MonitorStats s = stats(m);
  TEST_ASSERT_EQUAL_UINT(2, s.peers.size());
  TEST_ASSERT_EQUAL_UINT32(1, s.totals.packetsRejected);
  TEST_ASSERT_EQUAL_UINT32(1, s.totals.packetsRx);
}

// The Wi-Fi task feeds packets while the loop reads frames and stats and
// keeps swapping the peer list between {BODY, DOME} and {DOME, BODY}, so
// DOME is always a peer but each swap takes the settings flag. Every frame
// sent must be read intact and in order, overwritten in the ring (counted),
// or in a packet dropped while the flag was held (counted).
static void test_the_wifi_task_and_the_loop_racing() {
  Monitor m;
  begin(m);
  const uint32_t PACKETS = 20000;
  std::atomic<bool> done{false};

  std::thread wifi([&] {
    for (uint32_t seq = 0; seq < PACKETS; seq++) {
      feed(m, DOME, frames(static_cast<uint16_t>(seq), 2, seq * 2));
    }
    done.store(true, std::memory_order_release);
  });

  const Mac bodyFirst[] = {BODY, DOME};
  const Mac domeFirst[] = {DOME, BODY};
  uint32_t framesRead = 0;
  bool intact = true;
  int64_t lastId = -1;
  ReceivedFrame out[16];
  for (unsigned i = 0;; i++) {
    const bool finished = done.load(std::memory_order_acquire);
    const size_t n = m.read(out, 16);
    for (size_t j = 0; j < n; j++) {
      const ReceivedFrame &f = out[j];
      if (static_cast<int64_t>(f.frame.id) <= lastId || !(f.peer == DOME) ||
          f.frame.data[0] != (f.frame.id & 1) || f.frame.dlc != 1) {
        intact = false;
      }
      lastId = f.frame.id;
    }
    framesRead += static_cast<uint32_t>(n);
    MonitorStats s;
    if (m.stats(s) && s.peers.size() != 2) {
      intact = false;
    }
    if (!finished && i % 1024 == 0) {
      m.setPeers(i % 2048 == 0 ? domeFirst : bodyFirst, 2);
    }
    if (finished && n == 0) {
      break;
    }
  }
  wifi.join();

  TEST_ASSERT_TRUE_MESSAGE(intact, "a frame was torn, out of order or from the wrong peer");
  const MonitorStats s = stats(m);
  TEST_ASSERT_EQUAL_UINT32(2 * PACKETS, framesRead + s.ringDropped + 2 * s.busyDropped);
  TEST_ASSERT_EQUAL_UINT32(0, s.totals.packetsRejected);
  TEST_ASSERT_TRUE(framesRead > 0);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_frames_reach_the_ring_with_their_gateway);
  RUN_TEST(test_stats_per_link_and_overall);
  RUN_TEST(test_a_full_ring_drops_the_oldest_and_says_so);
  RUN_TEST(test_says_hello_and_answers_new_peers);
  RUN_TEST(test_disabled_it_hears_and_says_nothing);
  RUN_TEST(test_begin_can_start_disabled);
  RUN_TEST(test_a_bad_peer_list_at_begin_leaves_it_off);
  RUN_TEST(test_set_peers_live);
  RUN_TEST(test_set_network_id_live);
  RUN_TEST(test_the_wifi_task_and_the_loop_racing);
  return UNITY_END();
}
