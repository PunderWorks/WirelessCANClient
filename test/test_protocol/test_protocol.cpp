// The protocol constants agree with the WirelessCAN firmware
// (src/core/src/protocol.rs there) and with docs/firmware.md.
#include <unity.h>

#include "wireless_can/protocol.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

static void test_header() {
  TEST_ASSERT_EQUAL_HEX8(0xA5, MAGIC_0);
  TEST_ASSERT_EQUAL_HEX8(0x43, MAGIC_1);
  TEST_ASSERT_EQUAL_UINT8(1, VERSION);
  TEST_ASSERT_EQUAL_UINT(16, HEADER_LEN);
  TEST_ASSERT_EQUAL_UINT(250, MAX_PAYLOAD);
}

static void test_kinds_and_roles_are_permanent() {
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(Kind::Frames));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<uint8_t>(Kind::Hello));
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(Role::Gateway));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<uint8_t>(Role::AirNode));
  TEST_ASSERT_EQUAL_UINT8(2, static_cast<uint8_t>(Role::Monitor));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_header);
  RUN_TEST(test_kinds_and_roles_are_permanent);
  return UNITY_END();
}
