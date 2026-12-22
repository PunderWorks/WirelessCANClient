// SpscRing (as MonitorRing, its ReceivedFrame form): drop-oldest push(),
// refusing tryPush(), counting, caller storage, and two-thread stress tests
// (a producer racing a consumer) that check no entry is torn, repeated or
// out of order, and that every lost or refused entry is counted.
#include <atomic>
#include <thread>

#include <stdlib.h>
#include <string.h>
#include <unity.h>

#include "wireless_can/monitor_ring.h"

using namespace wireless_can;

namespace wireless_can {
// Moves the ring's indexes, so a test can cross their 32-bit wrap.
struct SpscRingTest {
  static void startAt(MonitorRing &r, uint32_t index) {
    r.head_.store(index);
    r.tail_.store(index);
    r.dropped_ = 0;
  }
};
}  // namespace wireless_can

void setUp() {}
void tearDown() {}

// An entry whose fields all derive from `i`, so a torn copy shows.
static ReceivedFrame entry(uint32_t i) {
  ReceivedFrame e;
  e.rxUs = i;
  e.senderTimeUs = ~i;
  e.seq = static_cast<uint16_t>(i);
  e.frame.id = i & MAX_EXTENDED_ID;
  e.frame.extended = true;
  e.frame.dlc = 8;
  for (uint8_t k = 0; k < 8; k++) {
    e.frame.data[k] = static_cast<uint8_t>(i >> (k % 4 * 8));
  }
  return e;
}

static bool wellFormed(const ReceivedFrame &e) {
  const uint32_t i = static_cast<uint32_t>(e.rxUs);
  const ReceivedFrame want = entry(i);
  return e.rxUs == want.rxUs && e.senderTimeUs == want.senderTimeUs && e.seq == want.seq &&
         e.frame == want.frame;
}

static void test_capacity_is_the_largest_power_of_two_that_fits() {
  static uint8_t storage[MonitorRing::bytesFor(128)];
  MonitorRing r;
  TEST_ASSERT_EQUAL_UINT(64, r.init(storage, MonitorRing::bytesFor(100)));
  TEST_ASSERT_EQUAL_UINT(64, r.capacity());
  TEST_ASSERT_EQUAL_UINT(128, r.init(storage, MonitorRing::bytesFor(128)));
  TEST_ASSERT_EQUAL_UINT(1, r.init(storage, MonitorRing::bytesFor(1)));
}

static void test_bytes_for_holds_its_count_at_any_alignment() {
  static uint8_t storage[MonitorRing::bytesFor(16) + alignof(MonitorRing::Slot)];
  MonitorRing r;
  for (size_t offset = 0; offset < alignof(MonitorRing::Slot); offset++) {
    TEST_ASSERT_EQUAL_UINT(16, r.init(storage + offset, MonitorRing::bytesFor(16)));
    // Still usable: push and read one back.
    r.push(entry(offset));
    ReceivedFrame out;
    TEST_ASSERT_EQUAL_UINT(1, r.read(&out, 1));
    TEST_ASSERT_TRUE(wellFormed(out));
  }
}

static void test_no_storage_drops_everything_and_counts_it() {
  MonitorRing r;
  TEST_ASSERT_EQUAL_UINT(0, r.init(nullptr, 1000));
  r.push(entry(1));
  r.push(entry(2));
  ReceivedFrame out[4];
  TEST_ASSERT_EQUAL_UINT(0, r.read(out, 4));
  TEST_ASSERT_EQUAL_UINT32(2, r.dropped());
  uint8_t tiny[4];
  TEST_ASSERT_EQUAL_UINT(0, r.init(tiny, sizeof tiny));
  TEST_ASSERT_EQUAL_UINT(0, r.capacity());
  // Too small even to reach an aligned address.
  alignas(MonitorRing::Slot) static uint8_t misaligned[MonitorRing::bytesFor(1)];
  TEST_ASSERT_EQUAL_UINT(0, r.init(misaligned + 1, 1));
  TEST_ASSERT_EQUAL_UINT(0, r.capacity());
}

static void test_reads_in_order() {
  static uint8_t storage[MonitorRing::bytesFor(8)];
  MonitorRing r;
  r.init(storage, sizeof storage);
  ReceivedFrame out[8];
  TEST_ASSERT_EQUAL_UINT(0, r.read(out, 8));
  for (uint32_t i = 0; i < 5; i++) {
    r.push(entry(i));
  }
  TEST_ASSERT_EQUAL_UINT(5, r.pending());
  TEST_ASSERT_EQUAL_UINT(3, r.read(out, 3));
  TEST_ASSERT_EQUAL_UINT(2, r.read(out + 3, 8));
  for (uint32_t i = 0; i < 5; i++) {
    TEST_ASSERT_EQUAL_UINT64(i, out[i].rxUs);
    TEST_ASSERT_TRUE(wellFormed(out[i]));
  }
  TEST_ASSERT_EQUAL_UINT(0, r.pending());
  TEST_ASSERT_EQUAL_UINT32(0, r.dropped());
}

static void test_overflow_drops_the_oldest_and_counts_them() {
  static uint8_t storage[MonitorRing::bytesFor(8)];
  MonitorRing r;
  r.init(storage, sizeof storage);
  for (uint32_t i = 0; i < 20; i++) {
    r.push(entry(i));
  }
  TEST_ASSERT_EQUAL_UINT(8, r.pending());
  ReceivedFrame out[20];
  TEST_ASSERT_EQUAL_UINT(8, r.read(out, 20));
  TEST_ASSERT_EQUAL_UINT32(12, r.dropped());
  for (uint32_t i = 0; i < 8; i++) {
    TEST_ASSERT_EQUAL_UINT64(12 + i, out[i].rxUs);
  }
}

static void test_survives_the_index_wrapping() {
  static uint8_t storage[MonitorRing::bytesFor(4)];
  MonitorRing r;
  r.init(storage, sizeof storage);
  SpscRingTest::startAt(r, 0xFFFFFFF0u);
  ReceivedFrame out[4];
  uint32_t next = 0;  // the label of the next entry expected
  for (uint32_t k = 0; k < 40; k++) {
    r.push(entry(k));
    if (k % 3 == 2) {
      const size_t n = r.read(out, 4);
      for (size_t j = 0; j < n; j++) {
        TEST_ASSERT_TRUE(wellFormed(out[j]));
        TEST_ASSERT_EQUAL_UINT64(next++, out[j].rxUs);
      }
    }
  }
  TEST_ASSERT_EQUAL_UINT(1, r.read(out, 4));  // entry 39
  TEST_ASSERT_EQUAL_UINT64(39, out[0].rxUs);
  TEST_ASSERT_EQUAL_UINT32(0, r.dropped());

  // Overflow across the wrap still drops the oldest.
  SpscRingTest::startAt(r, 0xFFFFFFFEu);
  for (uint32_t k = 0; k < 10; k++) {
    r.push(entry(100 + k));
  }
  TEST_ASSERT_EQUAL_UINT(4, r.read(out, 4));
  TEST_ASSERT_EQUAL_UINT64(106, out[0].rxUs);
  TEST_ASSERT_EQUAL_UINT32(6, r.dropped());
}

// Two threads: the producer pushes N entries as fast as it can; the consumer
// reads in small batches. Every entry read must be intact and newer than the
// last, and read + dropped must account for all N.
static void test_a_racing_producer_and_consumer() {
  const uint32_t N = 200000;
  const size_t bytes = MonitorRing::bytesFor(64);
  void *storage = malloc(bytes);
  MonitorRing r;
  TEST_ASSERT_EQUAL_UINT(64, r.init(storage, bytes));

  std::atomic<bool> done{false};
  std::thread producer([&] {
    for (uint32_t i = 0; i < N; i++) {
      r.push(entry(i));
    }
    done.store(true, std::memory_order_release);
  });

  uint32_t read = 0;
  int64_t last = -1;
  bool ok = true;
  ReceivedFrame out[7];
  for (;;) {
    const bool finished = done.load(std::memory_order_acquire);
    const size_t n = r.read(out, 7);
    for (size_t j = 0; j < n; j++) {
      if (!wellFormed(out[j]) || static_cast<int64_t>(out[j].rxUs) <= last) {
        ok = false;
      }
      last = static_cast<int64_t>(out[j].rxUs);
    }
    read += static_cast<uint32_t>(n);
    if (finished && n == 0) {
      break;
    }
  }
  producer.join();
  free(storage);

  TEST_ASSERT_TRUE_MESSAGE(ok, "an entry was torn, repeated or out of order");
  TEST_ASSERT_EQUAL_UINT32(N, read + r.dropped());
  TEST_ASSERT_EQUAL_INT64(N - 1, last);  // the newest always survives
}

static void test_try_push_refuses_when_full_and_never_overwrites() {
  static uint8_t storage[MonitorRing::bytesFor(4)];
  MonitorRing r;
  r.init(storage, sizeof storage);
  for (uint32_t i = 0; i < 4; i++) {
    TEST_ASSERT_TRUE(r.tryPush(entry(i)));
  }
  TEST_ASSERT_FALSE(r.tryPush(entry(4)));
  TEST_ASSERT_FALSE(r.tryPush(entry(5)));
  TEST_ASSERT_EQUAL_UINT32(2, r.refused());
  ReceivedFrame out[8];
  TEST_ASSERT_EQUAL_UINT(2, r.read(out, 2));
  TEST_ASSERT_TRUE(r.tryPush(entry(6)));  // room again
  TEST_ASSERT_EQUAL_UINT(3, r.read(out + 2, 8));
  const uint64_t want[] = {0, 1, 2, 3, 6};
  for (size_t i = 0; i < 5; i++) {
    TEST_ASSERT_EQUAL_UINT64(want[i], out[i].rxUs);
  }
  TEST_ASSERT_EQUAL_UINT32(0, r.dropped());
}

static void test_try_push_without_storage_refuses_everything() {
  MonitorRing r;
  r.init(nullptr, 0);
  TEST_ASSERT_FALSE(r.tryPush(entry(1)));
  TEST_ASSERT_EQUAL_UINT32(1, r.refused());
  ReceivedFrame out;
  TEST_ASSERT_EQUAL_UINT(0, r.read(&out, 1));
  TEST_ASSERT_EQUAL_UINT32(0, r.dropped());
}

static void test_try_push_across_the_index_wrap() {
  static uint8_t storage[MonitorRing::bytesFor(4)];
  MonitorRing r;
  r.init(storage, sizeof storage);
  SpscRingTest::startAt(r, 0xFFFFFFFEu);
  for (uint32_t i = 0; i < 4; i++) {
    TEST_ASSERT_TRUE(r.tryPush(entry(i)));
  }
  TEST_ASSERT_FALSE(r.tryPush(entry(4)));
  ReceivedFrame out[4];
  TEST_ASSERT_EQUAL_UINT(4, r.read(out, 4));
  TEST_ASSERT_EQUAL_UINT64(3, out[3].rxUs);
}

// The sending side's use: the producer offers N entries with tryPush(),
// retrying none. Every entry read must be intact and in order, and read +
// refused must be N, with nothing overwritten.
static void test_a_racing_try_push_producer_and_consumer() {
  const uint32_t N = 200000;
  const size_t bytes = MonitorRing::bytesFor(64);
  void *storage = malloc(bytes);
  MonitorRing r;
  r.init(storage, bytes);

  std::atomic<bool> done{false};
  std::thread producer([&] {
    for (uint32_t i = 0; i < N; i++) {
      r.tryPush(entry(i));
    }
    done.store(true, std::memory_order_release);
  });

  uint32_t read = 0;
  int64_t last = -1;
  bool ok = true;
  ReceivedFrame out[5];
  for (;;) {
    const bool finished = done.load(std::memory_order_acquire);
    const size_t n = r.read(out, 5);
    for (size_t j = 0; j < n; j++) {
      if (!wellFormed(out[j]) || static_cast<int64_t>(out[j].rxUs) <= last) {
        ok = false;
      }
      last = static_cast<int64_t>(out[j].rxUs);
    }
    read += static_cast<uint32_t>(n);
    if (finished && n == 0) {
      break;
    }
  }
  producer.join();
  free(storage);

  TEST_ASSERT_TRUE_MESSAGE(ok, "an entry was torn, repeated or out of order");
  TEST_ASSERT_EQUAL_UINT32(0, r.dropped());
  TEST_ASSERT_EQUAL_UINT32(N, read + r.refused());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_capacity_is_the_largest_power_of_two_that_fits);
  RUN_TEST(test_bytes_for_holds_its_count_at_any_alignment);
  RUN_TEST(test_no_storage_drops_everything_and_counts_it);
  RUN_TEST(test_reads_in_order);
  RUN_TEST(test_overflow_drops_the_oldest_and_counts_them);
  RUN_TEST(test_survives_the_index_wrapping);
  RUN_TEST(test_a_racing_producer_and_consumer);
  RUN_TEST(test_try_push_refuses_when_full_and_never_overwrites);
  RUN_TEST(test_try_push_without_storage_refuses_everything);
  RUN_TEST(test_try_push_across_the_index_wrap);
  RUN_TEST(test_a_racing_try_push_producer_and_consumer);
  return UNITY_END();
}
