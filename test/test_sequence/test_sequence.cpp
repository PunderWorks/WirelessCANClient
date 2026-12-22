// Sequence tracking, mirroring WirelessCAN's src/core/src/sequence.rs tests.
#include <unity.h>

#include "wireless_can/sequence.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

static void assertKind(Verdict::Kind want, Verdict v) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(want), static_cast<uint8_t>(v.kind));
}

static void assertFresh(Verdict v) {
  assertKind(Verdict::Kind::Fresh, v);
  TEST_ASSERT_TRUE(v.accepted());
}

static void assertInOrder(uint32_t lost, Verdict v) {
  assertKind(Verdict::Kind::InOrder, v);
  TEST_ASSERT_EQUAL_UINT32(lost, v.lost);
  TEST_ASSERT_TRUE(v.accepted());
}

static void assertDuplicate(Verdict v) {
  assertKind(Verdict::Kind::Duplicate, v);
  TEST_ASSERT_FALSE(v.accepted());
}

static void assertRetired(Verdict v) {
  assertKind(Verdict::Kind::Retired, v);
  TEST_ASSERT_FALSE(v.accepted());
}

static void assertBoot(const SequenceTracker &t, uint32_t want) {
  uint32_t got = 0;
  TEST_ASSERT_TRUE(t.boot(got));
  TEST_ASSERT_EQUAL_HEX32(want, got);
}

static void test_counts_gaps_and_drops_repeats() {
  SequenceTracker t;
  assertFresh(t.check(1, 10));
  assertInOrder(0, t.check(1, 11));
  assertDuplicate(t.check(1, 11));
  assertInOrder(2, t.check(1, 14));
  assertDuplicate(t.check(1, 12));  // late, older
  assertInOrder(0, t.check(1, 15));
  assertBoot(t, 1);
}

static void test_never_wraps() {
  SequenceTracker t;
  t.check(1, 0xFFFFFFFE);
  assertInOrder(0, t.check(1, 0xFFFFFFFF));
  assertDuplicate(t.check(1, 0));
  // Far ahead is still ahead: there's no window to fall out of.
  SequenceTracker u;
  u.check(1, 0);
  assertInOrder(0x8FFFFFFF, u.check(1, 0x90000000));
}

static void test_a_new_boot_starts_over_and_retires_the_old_one() {
  SequenceTracker t;
  t.check(1, 500);
  assertFresh(t.check(2, 0));
  assertInOrder(0, t.check(2, 1));
  assertRetired(t.check(1, 501));
  assertBoot(t, 2);  // a retired boot changes nothing
  assertInOrder(0, t.check(2, 2));
}

static void test_remembers_the_last_four_boots() {
  SequenceTracker t;
  for (uint32_t boot = 1; boot <= 6; boot++) {
    assertFresh(t.check(boot, 0));
  }
  // 6 is current; 2-5 are retired; 1 has been forgotten.
  for (uint32_t boot = 2; boot <= 5; boot++) {
    assertRetired(t.peek(boot, 9));
  }
  assertFresh(t.peek(1, 9));
  TEST_ASSERT_FALSE(t.isRetired(6));
}

static void test_boot_zero_isnt_retired_by_an_empty_slot() {
  // The retired list starts empty, not full of zeros.
  SequenceTracker t;
  t.check(5, 0);
  TEST_ASSERT_FALSE(t.isRetired(0));
  assertFresh(t.check(0, 0));
  TEST_ASSERT_TRUE(t.isRetired(5));
}

static void test_peek_changes_nothing() {
  SequenceTracker t;
  uint32_t boot = 0;
  assertFresh(t.peek(1, 0));
  TEST_ASSERT_FALSE(t.boot(boot));
  t.check(1, 5);
  assertInOrder(0, t.peek(1, 6));
  assertInOrder(0, t.check(1, 6));
  assertFresh(t.peek(2, 0));
  assertBoot(t, 1);
  TEST_ASSERT_FALSE(t.isRetired(1));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_counts_gaps_and_drops_repeats);
  RUN_TEST(test_never_wraps);
  RUN_TEST(test_a_new_boot_starts_over_and_retires_the_old_one);
  RUN_TEST(test_remembers_the_last_four_boots);
  RUN_TEST(test_boot_zero_isnt_retired_by_an_empty_slot);
  RUN_TEST(test_peek_changes_nothing);
  return UNITY_END();
}
