// SeqLock: one writer, readers that never block it and never see a torn
// value.
#include <atomic>
#include <thread>

#include <unity.h>

#include "wireless_can/seqlock.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

// Every field holds the same number, so a torn copy shows.
struct Snapshot {
  uint32_t a = 0;
  uint32_t b[15] = {0};
};

static Snapshot make(uint32_t n) {
  Snapshot s;
  s.a = n;
  for (uint32_t &x : s.b) {
    x = n;
  }
  return s;
}

static bool whole(const Snapshot &s) {
  for (uint32_t x : s.b) {
    if (x != s.a) {
      return false;
    }
  }
  return true;
}

static void test_reads_back_the_last_write() {
  SeqLock<Snapshot> lock;
  Snapshot out = make(99);
  TEST_ASSERT_TRUE(lock.read(out));
  TEST_ASSERT_EQUAL_UINT32(0, out.a);  // value-initialized before any write
  lock.write(make(7));
  lock.write(make(8));
  TEST_ASSERT_TRUE(lock.read(out));
  TEST_ASSERT_TRUE(whole(out));
  TEST_ASSERT_EQUAL_UINT32(8, out.a);
}

static void test_no_tries_reads_nothing() {
  SeqLock<Snapshot> lock;
  Snapshot out;
  TEST_ASSERT_FALSE(lock.read(out, 0));
}

static void test_a_racing_reader_never_sees_a_torn_value() {
  SeqLock<Snapshot> lock;
  std::atomic<bool> done{false};
  std::thread writer([&] {
    for (uint32_t n = 1; n <= 200000; n++) {
      lock.write(make(n));
    }
    done = true;
  });
  uint32_t reads = 0;
  uint32_t last = 0;
  while (!done) {
    Snapshot s;
    if (lock.read(s)) {
      TEST_ASSERT_TRUE(whole(s));
      TEST_ASSERT_TRUE(s.a >= last);  // one writer: values only move forward
      last = s.a;
      reads++;
    }
  }
  writer.join();
  Snapshot s;
  TEST_ASSERT_TRUE(lock.read(s));
  TEST_ASSERT_EQUAL_UINT32(200000, s.a);
  TEST_ASSERT_TRUE(reads > 0);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_reads_back_the_last_write);
  RUN_TEST(test_no_tries_reads_nothing);
  RUN_TEST(test_a_racing_reader_never_sees_a_torn_value);
  return UNITY_END();
}
