// Sequence tracking, mirroring WirelessCAN's src/core/src/sequence.rs tests.
#include <unity.h>

#include "wireless_can/sequence.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

static void assertFresh(Verdict v) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::Fresh), static_cast<uint8_t>(v.kind));
  TEST_ASSERT_TRUE(v.accepted());
}

static void assertInOrder(uint16_t lost, Verdict v) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::InOrder),
                          static_cast<uint8_t>(v.kind));
  TEST_ASSERT_EQUAL_UINT16(lost, v.lost);
  TEST_ASSERT_TRUE(v.accepted());
}

static void assertDuplicate(Verdict v) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Verdict::Kind::Duplicate),
                          static_cast<uint8_t>(v.kind));
  TEST_ASSERT_FALSE(v.accepted());
}

static void test_counts_gaps_and_drops_repeats() {
  SequenceTracker t;
  assertFresh(t.check(1, 10));
  assertInOrder(0, t.check(1, 11));
  assertDuplicate(t.check(1, 11));
  assertInOrder(2, t.check(1, 14));
  assertDuplicate(t.check(1, 12));  // late, older
  assertInOrder(0, t.check(1, 15));
}

static void test_handles_wrapping() {
  SequenceTracker t;
  t.check(1, 0xFFFE);
  assertInOrder(0, t.check(1, 0xFFFF));
  assertInOrder(1, t.check(1, 0x0001));
  assertDuplicate(t.check(1, 0xFFFF));
}

static void test_half_the_space_ahead_is_the_limit() {
  SequenceTracker t;
  t.check(1, 0);
  assertDuplicate(t.check(1, 0x8000));  // exactly half: counts as older
  assertInOrder(0x7FFE, t.check(1, 0x7FFF));
}

static void test_a_new_boot_id_starts_over() {
  SequenceTracker t;
  t.check(1, 500);
  assertFresh(t.check(2, 0));
  assertInOrder(0, t.check(2, 1));
}

static void test_reset_forgets_the_sender() {
  SequenceTracker t;
  t.check(1, 100);
  t.reset();
  assertFresh(t.check(1, 5));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_counts_gaps_and_drops_repeats);
  RUN_TEST(test_handles_wrapping);
  RUN_TEST(test_half_the_space_ahead_is_the_limit);
  RUN_TEST(test_a_new_boot_id_starts_over);
  RUN_TEST(test_reset_forgets_the_sender);
  return UNITY_END();
}
