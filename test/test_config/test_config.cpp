// begin()'s hardware-free checks, and frames to and from libcanard's form.
#include <unity.h>

#include "wireless_can/canard_frame.h"
#include "wireless_can/config.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

static Config good(Mode mode) {
  Config c;
  c.mode = mode;
  c.networkId = 0x5EED0001;
  c.key[3] = 1;
  if (mode == Mode::Gateway) {
    c.twaiTxPin = 5;
    c.twaiRxPin = 4;
  }
  return c;
}

static void assertError(Error want, const Config &c) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(want), static_cast<uint8_t>(checkConfig(c)));
}

static void test_good_configs_pass_in_every_mode() {
  assertError(Error::None, good(Mode::Monitor));
  assertError(Error::None, good(Mode::Node));
  assertError(Error::None, good(Mode::Gateway));
  assertError(Error::None, Config());  // Off: nothing to start, nothing to check
}

static void test_refuses_an_unset_network_or_key() {
  // WirelessCAN #20: the boards refuse them too.
  Config c = good(Mode::Monitor);
  c.networkId = 0;
  assertError(Error::BadConfig, c);
  c = good(Mode::Monitor);
  c.key[3] = 0;
  assertError(Error::BadConfig, c);
  c.key[15] = 0x80;  // any nonzero byte will do
  assertError(Error::None, c);
}

static void test_refuses_out_of_range_values() {
  Config c = good(Mode::Node);
  c.nodeId = 128;
  assertError(Error::BadConfig, c);
  c.nodeId = 127;
  assertError(Error::None, c);
  c.batchUs = kMaxBatchUs + 1;
  assertError(Error::BadConfig, c);
  c.batchUs = kMaxBatchUs;
  assertError(Error::None, c);
  c.taskCore = -1;
  assertError(Error::BadConfig, c);
  c = good(Mode::Node);
  c.mode = static_cast<Mode>(9);
  assertError(Error::BadConfig, c);
}

static void test_a_gateway_needs_two_pins_and_queues() {
  Config c = good(Mode::Gateway);
  c.twaiTxPin = -1;
  assertError(Error::BadConfig, c);
  c = good(Mode::Gateway);
  c.twaiRxPin = c.twaiTxPin;
  assertError(Error::BadConfig, c);
  c = good(Mode::Gateway);
  c.twaiTxQueueLen = 0;
  assertError(Error::BadConfig, c);
  c = good(Mode::Gateway);
  c.twaiRxQueueLen = 0;
  assertError(Error::BadConfig, c);
  // Other modes don't look at the pins.
  c = good(Mode::Node);
  c.twaiTxPin = c.twaiRxPin = -1;
  assertError(Error::None, c);
}

static void test_refuses_storage_too_small_for_one_entry() {
  static uint8_t buf[NodeRing::bytesFor(4) + MonitorRing::bytesFor(4)];
  Config c = good(Mode::Node);
  c.monitorStorage = buf;
  c.monitorBytes = MonitorRing::bytesFor(1) - 1;
  assertError(Error::BadConfig, c);
  c.monitorBytes = MonitorRing::bytesFor(1);
  assertError(Error::None, c);
  c.nodeRxStorage = buf;
  c.nodeRxBytes = 3;
  assertError(Error::BadConfig, c);
  c.nodeRxBytes = NodeRing::bytesFor(4);
  assertError(Error::None, c);
  // No storage at all is fine: no ring.
  c.monitorStorage = c.nodeRxStorage = nullptr;
  c.monitorBytes = c.nodeRxBytes = 0;
  assertError(Error::None, c);
}

// ---- libcanard frames --------------------------------------------------------

static void test_canard_frames_round_trip() {
  const uint8_t d[] = {1, 2, 3, 4, 5, 6, 7, 8};
  Frame f;
  TEST_ASSERT_TRUE(frameFromCanard(0x1E3C5A01 | CANARD_FLAG_EFF, d, 8, f));
  TEST_ASSERT_EQUAL_HEX32(0x1E3C5A01, f.id);
  TEST_ASSERT_TRUE(f.extended);
  TEST_ASSERT_FALSE(f.remote);
  TEST_ASSERT_EQUAL_UINT8(8, f.dlc);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(d, f.data, 8);
  TEST_ASSERT_EQUAL_HEX32(0x1E3C5A01 | CANARD_FLAG_EFF, canardIdOf(f));
  TEST_ASSERT_TRUE(isDronecan(f));

  TEST_ASSERT_TRUE(frameFromCanard(0x123, d, 2, f));
  TEST_ASSERT_FALSE(f.extended);
  TEST_ASSERT_EQUAL_HEX32(0x123, canardIdOf(f));
  TEST_ASSERT_FALSE(isDronecan(f));

  TEST_ASSERT_TRUE(frameFromCanard(0x55 | CANARD_FLAG_EFF | CANARD_FLAG_RTR, nullptr, 4, f));
  TEST_ASSERT_TRUE(f.remote);
  TEST_ASSERT_EQUAL_UINT8(4, f.dlc);
  TEST_ASSERT_EQUAL_HEX32(0x55 | CANARD_FLAG_EFF | CANARD_FLAG_RTR, canardIdOf(f));
  TEST_ASSERT_FALSE(isDronecan(f));
}

static void test_refuses_what_isnt_a_frame() {
  const uint8_t d[9] = {0};
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData(7, false, d, 1, f));
  const Frame before = f;
  TEST_ASSERT_FALSE(frameFromCanard(0x10 | CANARD_FLAG_ERR, d, 1, f));
  TEST_ASSERT_FALSE(frameFromCanard(0x10 | CANARD_FLAG_EFF, d, 9, f));
  TEST_ASSERT_FALSE(frameFromCanard(0x800, d, 1, f));  // over 11 bits without EFF
  TEST_ASSERT_FALSE(frameFromCanard(0x10 | CANARD_FLAG_RTR, nullptr, 9, f));
  TEST_ASSERT_TRUE(f == before);
}

static void test_flags_match_libcanard() {
  // canard.h: CANARD_CAN_FRAME_EFF, _RTR, _ERR.
  TEST_ASSERT_EQUAL_HEX32(0x80000000UL, CANARD_FLAG_EFF);
  TEST_ASSERT_EQUAL_HEX32(0x40000000UL, CANARD_FLAG_RTR);
  TEST_ASSERT_EQUAL_HEX32(0x20000000UL, CANARD_FLAG_ERR);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_good_configs_pass_in_every_mode);
  RUN_TEST(test_refuses_an_unset_network_or_key);
  RUN_TEST(test_refuses_out_of_range_values);
  RUN_TEST(test_a_gateway_needs_two_pins_and_queues);
  RUN_TEST(test_refuses_storage_too_small_for_one_entry);
  RUN_TEST(test_canard_frames_round_trip);
  RUN_TEST(test_refuses_what_isnt_a_frame);
  RUN_TEST(test_flags_match_libcanard);
  return UNITY_END();
}
