// The gateway's forwarding pieces: Ring, PeerFilter, WireQueue, AirQueue,
// History and Frame::arbitrationKey. Mirrors the tests in WirelessCAN's
// src/core/src/ring.rs, wire_queue.rs, air_queue.rs, loop_detect.rs and
// frame.rs.
#include <unity.h>

#include "wireless_can/air_queue.h"
#include "wireless_can/loop_detect.h"
#include "wireless_can/protocol.h"
#include "wireless_can/ring.h"
#include "wireless_can/wire_queue.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

// FRAMES room: v1 (header 16) and v2 (header 20, tag 8).
// A smaller room than FRAMES_ROOM: v1's, which held one more full frame.
static const size_t OTHER_ROOM = MAX_PAYLOAD - 16;

static Frame ext(uint32_t id, uint8_t tag) {
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData(id, true, &tag, 1, f));
  return f;
}

static Frame full(uint8_t prio, uint32_t n) {
  const uint8_t zeros[8] = {0};
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData((static_cast<uint32_t>(prio) << 24) | n, true, zeros, 8, f));
  return f;
}

static Frame standard(uint32_t id) {
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData(id, false, nullptr, 0, f));
  return f;
}

// ---- Frame::arbitrationKey ---------------------------------------------------

static void test_arbitration_order() {
  Frame remote;
  TEST_ASSERT_TRUE(Frame::makeRemote(0x100, true, 0, remote));
  // Lower ID wins; data beats remote with the same ID.
  TEST_ASSERT_TRUE(ext(0x100, 0).arbitrationKey() < ext(0x101, 0).arbitrationKey());
  TEST_ASSERT_TRUE(ext(0x100, 0).arbitrationKey() < remote.arbitrationKey());
  // A standard frame beats an extended one with the same 11-bit base ID.
  const Frame base = ext(0x123u << 18, 0);
  TEST_ASSERT_TRUE(standard(0x123).arbitrationKey() < base.arbitrationKey());
  TEST_ASSERT_TRUE(standard(0x124).arbitrationKey() > base.arbitrationKey());
  // The data bytes don't matter.
  TEST_ASSERT_EQUAL_UINT64(ext(5, 1).arbitrationKey(), ext(5, 2).arbitrationKey());
}

// ---- Ring --------------------------------------------------------------------

static void test_ring_is_first_in_first_out_and_wraps() {
  Ring<int, 3> r;
  TEST_ASSERT_TRUE(r.empty());
  TEST_ASSERT_EQUAL_UINT(3, r.capacity());
  for (int round = 0; round < 5; round++) {
    TEST_ASSERT_TRUE(r.push(round));
    TEST_ASSERT_TRUE(r.push(round + 10));
    int v = -1;
    TEST_ASSERT_TRUE(r.pop(&v));
    TEST_ASSERT_EQUAL_INT(round, v);
    TEST_ASSERT_TRUE(r.pop(&v));
    TEST_ASSERT_EQUAL_INT(round + 10, v);
  }
  TEST_ASSERT_FALSE(r.pop());
}

static void test_ring_refuses_when_full() {
  Ring<int, 2> r;
  r.push(1);
  r.push(2);
  TEST_ASSERT_TRUE(r.full());
  TEST_ASSERT_FALSE(r.push(3));
  TEST_ASSERT_EQUAL_INT(1, r.at(0));
}

static void test_ring_removes_from_the_middle_in_order() {
  Ring<int, 4> r;
  // Start past the array's end so the removal wraps.
  r.push(0);
  r.push(0);
  r.pop();
  r.pop();
  for (int v = 1; v <= 4; v++) {
    r.push(v);
  }
  int got = 0;
  TEST_ASSERT_TRUE(r.remove(1, &got));
  TEST_ASSERT_EQUAL_INT(2, got);
  TEST_ASSERT_EQUAL_UINT(3, r.size());
  TEST_ASSERT_EQUAL_INT(1, r.at(0));
  TEST_ASSERT_EQUAL_INT(3, r.at(1));
  TEST_ASSERT_EQUAL_INT(4, r.at(2));
  TEST_ASSERT_FALSE(r.remove(5));
  r.clear();
  TEST_ASSERT_EQUAL_UINT(0, r.size());
}

// ---- PeerFilter --------------------------------------------------------------

static void test_peer_filter() {
  TEST_ASSERT_TRUE(PeerFilter::any().accepts(0));
  TEST_ASSERT_TRUE(PeerFilter::any().accepts(5));
  TEST_ASSERT_TRUE(PeerFilter::only(2).accepts(2));
  TEST_ASSERT_FALSE(PeerFilter::only(2).accepts(3));
  TEST_ASSERT_FALSE(PeerFilter::except(2).accepts(2));
  TEST_ASSERT_TRUE(PeerFilter::except(2).accepts(3));
}

// ---- WireQueue ---------------------------------------------------------------

static void popAndCheck(WireQueue &q, const Frame &f, Origin o) {
  Frame got;
  Origin from;
  TEST_ASSERT_TRUE(q.pop(got, from));
  TEST_ASSERT_TRUE(got == f);
  TEST_ASSERT_TRUE(from == o);
}

static void test_wire_queue_sends_the_most_urgent_first_and_keeps_ties_in_order() {
  WireQueue q;
  q.push(ext(300, 1), Origin::air(0));
  q.push(ext(100, 1), Origin::ownNode());
  q.push(ext(300, 2), Origin::air(0));
  q.push(ext(100, 2), Origin::air(0));
  popAndCheck(q, ext(100, 1), Origin::ownNode());
  popAndCheck(q, ext(100, 2), Origin::air(0));
  popAndCheck(q, ext(300, 1), Origin::air(0));
  popAndCheck(q, ext(300, 2), Origin::air(0));
  TEST_ASSERT_TRUE(q.empty());
  Frame f;
  Origin o;
  TEST_ASSERT_FALSE(q.pop(f, o));
}

static void test_wire_queue_takes_back_a_queued_air_frame() {
  WireQueue q;
  q.push(ext(1, 1), Origin::ownNode());
  q.push(ext(1, 1), Origin::air(2));
  TEST_ASSERT_TRUE(q.hasFromAir(ext(1, 1), PeerFilter::only(2)));
  TEST_ASSERT_FALSE(q.hasFromAir(ext(1, 1), PeerFilter::except(2)));
  TEST_ASSERT_FALSE(q.takeFromAir(ext(1, 1), PeerFilter::except(2)));
  TEST_ASSERT_FALSE(q.takeFromAir(ext(1, 9), PeerFilter::any()));
  TEST_ASSERT_TRUE(q.takeFromAir(ext(1, 1), PeerFilter::only(2)));
  popAndCheck(q, ext(1, 1), Origin::ownNode());
  TEST_ASSERT_TRUE(q.empty());
}

static void test_wire_queue_when_full_drops_the_least_urgent_frame() {
  WireQueue q;
  for (uint8_t n = 0; n < WireQueue::CAPACITY; n++) {
    q.push(ext(500, n), Origin::air(0));
  }
  q.push(ext(600, 0), Origin::air(0));
  TEST_ASSERT_EQUAL_UINT32(1, q.dropped());
  TEST_ASSERT_EQUAL_UINT(WireQueue::CAPACITY, q.size());
  q.push(ext(400, 0), Origin::air(0));
  TEST_ASSERT_EQUAL_UINT32(2, q.dropped());
  popAndCheck(q, ext(400, 0), Origin::air(0));
  // The newest of the 500s went.
  Frame f;
  Origin o;
  size_t n = 0;
  Frame last;
  while (q.pop(f, o)) {
    last = f;
    n++;
  }
  TEST_ASSERT_EQUAL_UINT(WireQueue::CAPACITY - 1, n);
  TEST_ASSERT_TRUE(last == ext(500, WireQueue::CAPACITY - 2));
}

static void test_origin_equality() {
  TEST_ASSERT_TRUE(Origin::ownNode() == Origin::ownNode());
  TEST_ASSERT_TRUE(Origin::air(1) == Origin::air(1));
  TEST_ASSERT_FALSE(Origin::air(1) == Origin::air(2));
  TEST_ASSERT_FALSE(Origin::air(0) == Origin::ownNode());
  TEST_ASSERT_FALSE(Origin::ownNode().fromAir(PeerFilter::any()));
}

// ---- AirQueue ----------------------------------------------------------------

static size_t take(AirQueue &q, Frame *out) {
  uint64_t first;
  return q.takePacket(out, first);
}

static void test_air_queue_waits_for_the_batching_window() {
  AirQueue q(FRAMES_ROOM, 1000);
  uint64_t d = 99;
  TEST_ASSERT_FALSE(q.deadline(d));
  TEST_ASSERT_FALSE(q.isDue(0));
  q.push(full(24, 1), 100);
  q.push(full(24, 2), 600);
  TEST_ASSERT_TRUE(q.deadline(d));
  TEST_ASSERT_EQUAL_UINT64(1100, d);
  TEST_ASSERT_FALSE(q.isDue(1099));
  TEST_ASSERT_TRUE(q.isDue(1100));
  Frame out[AirQueue::maxFramesFor(FRAMES_ROOM)];
  uint64_t first = 0;
  TEST_ASSERT_EQUAL_UINT(2, q.takePacket(out, first));
  TEST_ASSERT_EQUAL_UINT64(100, first);
  TEST_ASSERT_TRUE(out[0] == full(24, 1));
  TEST_ASSERT_TRUE(q.empty());
}

static void test_air_queue_an_urgent_frame_is_due_at_once() {
  AirQueue q(FRAMES_ROOM, 1000);
  Frame out[AirQueue::maxFramesFor(FRAMES_ROOM)];
  q.push(full(24, 1), 0);
  q.push(full(8, 1), 10);
  TEST_ASSERT_TRUE(q.isDue(10));
  TEST_ASSERT_EQUAL_UINT(2, take(q, out));
  q.push(full(24, 1), 20);
  TEST_ASSERT_FALSE(q.isDue(20));  // urgency cleared once sent
  // Standard frames aren't DroneCAN and never urgent.
  q.push(standard(0), 20);
  TEST_ASSERT_FALSE(q.isDue(20));
}

// Full frames fill a packet at `fit` records: due when the next won't fit.
static void dueWhenFull(size_t room, size_t fit) {
  AirQueue q(room, 1000000);
  for (uint32_t n = 0; n + 1 < fit; n++) {
    q.push(full(24, n), 0);
  }
  TEST_ASSERT_FALSE(q.isDue(0));  // room for one more
  q.push(full(24, fit), 0);
  TEST_ASSERT_TRUE(q.isDue(0));
  Frame out[AirQueue::maxFramesFor(FRAMES_ROOM)];
  TEST_ASSERT_EQUAL_UINT(fit, take(q, out));
}

static void test_air_queue_is_due_when_the_next_frame_would_not_fit() {
  dueWhenFull(FRAMES_ROOM, 17);
  dueWhenFull(OTHER_ROOM, 18);
}

static void test_air_queue_packs_short_frames_and_keeps_the_rest() {
  AirQueue q(FRAMES_ROOM, 0);
  for (uint32_t n = 0; n < 50; n++) {
    q.push(standard(n), 0);
  }
  Frame out[AirQueue::maxFramesFor(FRAMES_ROOM)];
  const size_t first = take(q, out);
  TEST_ASSERT_EQUAL_UINT(AirQueue::maxFramesFor(FRAMES_ROOM), first);
  TEST_ASSERT_EQUAL_UINT32(0, out[0].id);
  TEST_ASSERT_EQUAL_UINT(50 - first, q.size());
  take(q, out);
  TEST_ASSERT_EQUAL_UINT32(first, out[0].id);
}

static void test_air_queue_when_full_drops_the_least_urgent_frame() {
  AirQueue q(FRAMES_ROOM, 1000);
  for (uint32_t n = 0; n < AirQueue::CAPACITY; n++) {
    q.push(full(16, n), 0);
  }
  // Less urgent than everything: dropped itself.
  q.push(full(24, 0), 0);
  TEST_ASSERT_EQUAL_UINT32(1, q.dropped());
  TEST_ASSERT_EQUAL_UINT(AirQueue::CAPACITY, q.size());
  // More urgent: the highest-ID frame goes instead.
  q.push(full(8, 0), 0);
  TEST_ASSERT_EQUAL_UINT32(2, q.dropped());
  Frame all[AirQueue::CAPACITY];
  size_t n = 0;
  // 17 full frames a packet: five packets hold all 72.
  for (int i = 0; i < 5; i++) {
    n += take(q, all + n);
  }
  TEST_ASSERT_EQUAL_UINT(AirQueue::CAPACITY, n);
  for (size_t i = 0; i < n; i++) {
    TEST_ASSERT_FALSE(all[i] == full(16, AirQueue::CAPACITY - 1));
  }
  TEST_ASSERT_TRUE(all[n - 1] == full(8, 0));  // order kept
}

static void test_air_queue_clear_empties_it() {
  AirQueue q(FRAMES_ROOM, 1000);
  q.push(full(8, 1), 0);
  TEST_ASSERT_EQUAL_UINT(1, q.clear());
  uint64_t d;
  TEST_ASSERT_FALSE(q.deadline(d));
  q.push(full(24, 1), 5);
  TEST_ASSERT_TRUE(q.deadline(d));
  TEST_ASSERT_EQUAL_UINT64(1005, d);
  Frame out[AirQueue::maxFramesFor(FRAMES_ROOM)];
  uint64_t first = 7;
  q.clear();
  TEST_ASSERT_EQUAL_UINT(0, q.takePacket(out, first));
  TEST_ASSERT_EQUAL_UINT64(0, first);
}

// ---- History -----------------------------------------------------------------

static void test_history_matches_a_recent_frame_once() {
  History h;
  h.record(ext(0x100, 1), 0, 0);
  TEST_ASSERT_FALSE(h.take(ext(0x100, 2), 10, PeerFilter::any()));
  TEST_ASSERT_TRUE(h.take(ext(0x100, 1), 10, PeerFilter::any()));
  TEST_ASSERT_FALSE(h.take(ext(0x100, 1), 20, PeerFilter::any()));  // used up
}

static void test_history_matches_only_allowed_tags() {
  History h;
  h.record(ext(0x100, 1), 3, 0);
  TEST_ASSERT_FALSE(h.take(ext(0x100, 1), 1, PeerFilter::except(3)));
  TEST_ASSERT_TRUE(h.take(ext(0x100, 1), 1, PeerFilter::only(3)));
}

static void test_history_forgets_after_the_window() {
  History h;
  h.record(ext(0x100, 1), 0, 0);
  TEST_ASSERT_FALSE(h.take(ext(0x100, 1), History::WINDOW_US, PeerFilter::any()));
  // Forgotten, not just skipped: going back in time doesn't revive it.
  TEST_ASSERT_FALSE(h.take(ext(0x100, 1), 1, PeerFilter::any()));
}

static void test_history_keeps_only_the_newest_entries() {
  History h;
  h.record(ext(0x100, 0), 0, 0);
  for (size_t i = 0; i < History::SIZE; i++) {
    h.record(ext(0x100, 1), 0, 0);
  }
  TEST_ASSERT_FALSE(h.take(ext(0x100, 0), 1, PeerFilter::any()));
  TEST_ASSERT_TRUE(h.take(ext(0x100, 1), 1, PeerFilter::any()));
}

static void test_history_a_clock_going_backwards_keeps_entries() {
  History h;
  h.record(ext(0x100, 1), 0, 1000000);
  TEST_ASSERT_TRUE(h.take(ext(0x100, 1), 0, PeerFilter::any()));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_arbitration_order);
  RUN_TEST(test_ring_is_first_in_first_out_and_wraps);
  RUN_TEST(test_ring_refuses_when_full);
  RUN_TEST(test_ring_removes_from_the_middle_in_order);
  RUN_TEST(test_peer_filter);
  RUN_TEST(test_wire_queue_sends_the_most_urgent_first_and_keeps_ties_in_order);
  RUN_TEST(test_wire_queue_takes_back_a_queued_air_frame);
  RUN_TEST(test_wire_queue_when_full_drops_the_least_urgent_frame);
  RUN_TEST(test_origin_equality);
  RUN_TEST(test_air_queue_waits_for_the_batching_window);
  RUN_TEST(test_air_queue_an_urgent_frame_is_due_at_once);
  RUN_TEST(test_air_queue_is_due_when_the_next_frame_would_not_fit);
  RUN_TEST(test_air_queue_packs_short_frames_and_keeps_the_rest);
  RUN_TEST(test_air_queue_when_full_drops_the_least_urgent_frame);
  RUN_TEST(test_air_queue_clear_empties_it);
  RUN_TEST(test_history_matches_a_recent_frame_once);
  RUN_TEST(test_history_matches_only_allowed_tags);
  RUN_TEST(test_history_forgets_after_the_window);
  RUN_TEST(test_history_keeps_only_the_newest_entries);
  RUN_TEST(test_history_a_clock_going_backwards_keeps_entries);
  return UNITY_END();
}
