// The codec against WirelessCAN's golden packets (golden_packets.h, made from
// test/vectors/packets.json), plus the cases the vectors don't cover. Mirrors
// the tests in WirelessCAN's src/core/src/protocol.rs and frame.rs.
#include <string.h>
#include <unity.h>

#include "golden_packets.h"
#include "wireless_can/protocol.h"

using namespace wireless_can;

void setUp() {}
void tearDown() {}

// ---- Helpers -----------------------------------------------------------------

static Header header() {
  Header h;
  h.networkId = 0x12345678;
  h.bootId = 0xBEEF;
  h.seq = 7;
  h.timeUs = 1000;
  return h;
}

static Frame dataFrame(uint32_t id, bool extended, const uint8_t *bytes, size_t len) {
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeData(id, extended, bytes, len, f));
  return f;
}

static Frame remoteFrame(uint32_t id, bool extended, uint8_t dlc) {
  Frame f;
  TEST_ASSERT_TRUE(Frame::makeRemote(id, extended, dlc, f));
  return f;
}

static Frame goldenFrame(const golden::Frame &g) {
  return g.remote ? remoteFrame(g.id, g.extended, g.dlc)
                  : dataFrame(g.id, g.extended, g.data, g.dlc);
}

static void assertHeaderEqual(const Header &want, const Header &got) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(want.kind), static_cast<uint8_t>(got.kind));
  TEST_ASSERT_EQUAL_HEX32(want.networkId, got.networkId);
  TEST_ASSERT_EQUAL_HEX16(want.bootId, got.bootId);
  TEST_ASSERT_EQUAL_HEX16(want.seq, got.seq);
  TEST_ASSERT_EQUAL_HEX32(want.timeUs, got.timeUs);
}

static void assertHelloEqual(const Hello &want, const Hello &got) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(want.role), static_cast<uint8_t>(got.role));
  TEST_ASSERT_EQUAL_UINT8(want.nodeId, got.nodeId);
  TEST_ASSERT_EQUAL_UINT32(want.uptimeS, got.uptimeS);
  TEST_ASSERT_EQUAL_UINT8(want.swMajor, got.swMajor);
  TEST_ASSERT_EQUAL_UINT8(want.swMinor, got.swMinor);
  TEST_ASSERT_EQUAL_UINT16(want.maxPayload, got.maxPayload);
}

static DecodeError decodeBytes(const uint8_t *b, size_t len) {
  Packet p;
  return decode(b, len, p);
}

// ---- Constants ---------------------------------------------------------------

static void test_constants_match_the_spec() {
  TEST_ASSERT_EQUAL_HEX8(0xA5, MAGIC_0);
  TEST_ASSERT_EQUAL_HEX8(0x43, MAGIC_1);
  TEST_ASSERT_EQUAL_UINT8(1, VERSION);
  TEST_ASSERT_EQUAL_UINT(golden::PROTOCOL_VERSION, VERSION);
  TEST_ASSERT_EQUAL_UINT(16, HEADER_LEN);
  TEST_ASSERT_EQUAL_UINT(250, MAX_PAYLOAD);
  TEST_ASSERT_EQUAL_UINT(18, MAX_FRAMES_PER_PACKET);
  TEST_ASSERT_EQUAL_UINT(26, HELLO_LEN);
}

static void test_kinds_and_roles_are_permanent() {
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(Kind::Frames));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<uint8_t>(Kind::Hello));
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(Role::Gateway));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<uint8_t>(Role::AirNode));
  TEST_ASSERT_EQUAL_UINT8(2, static_cast<uint8_t>(Role::Monitor));
}

// ---- Golden packets ----------------------------------------------------------

static void test_golden_packets_decode() {
  TEST_ASSERT_EQUAL_UINT(17, golden::kPacketCount);
  for (size_t i = 0; i < golden::kPacketCount; i++) {
    const golden::Packet &g = golden::kPackets[i];
    Packet p;
    const DecodeError err = decode(g.bytes, g.len, p);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(static_cast<uint8_t>(g.error), static_cast<uint8_t>(err),
                                    g.name);
    if (err != DecodeError::None) {
      continue;
    }
    assertHeaderEqual(g.header, p.header);
    if (p.header.kind == Kind::Hello) {
      assertHelloEqual(g.hello, p.hello);
      continue;
    }
    TEST_ASSERT_EQUAL_UINT_MESSAGE(g.frameCount, p.frameCount, g.name);
    FrameReader r(p);
    Frame f;
    for (size_t j = 0; j < g.frameCount; j++) {
      TEST_ASSERT_TRUE_MESSAGE(r.next(f), g.name);
      TEST_ASSERT_TRUE_MESSAGE(f == goldenFrame(g.frames[j]), g.name);
    }
    TEST_ASSERT_FALSE(r.next(f));
  }
}

static void test_golden_packets_encode_byte_for_byte() {
  size_t encoded = 0;
  for (size_t i = 0; i < golden::kPacketCount; i++) {
    const golden::Packet &g = golden::kPackets[i];
    if (g.error != DecodeError::None) {
      continue;
    }
    uint8_t out[MAX_PAYLOAD];
    memset(out, 0xEE, sizeof out);
    size_t len;
    if (g.header.kind == Kind::Hello) {
      len = encodeHello(g.header, g.hello, out);
    } else {
      Frame frames[MAX_FRAMES_PER_PACKET];
      TEST_ASSERT_TRUE(g.frameCount <= MAX_FRAMES_PER_PACKET);
      for (size_t j = 0; j < g.frameCount; j++) {
        frames[j] = goldenFrame(g.frames[j]);
      }
      len = encodeFrames(g.header, frames, g.frameCount, out);
    }
    TEST_ASSERT_EQUAL_UINT_MESSAGE(g.len, len, g.name);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(g.bytes, out, g.len, g.name);
    encoded++;
  }
  TEST_ASSERT_EQUAL_UINT(4, encoded);
}

// ---- Round trips -------------------------------------------------------------

static void test_frames_round_trip() {
  const uint8_t eight[] = {1, 2, 3, 4, 5, 6, 7, 8};
  const Frame frames[] = {
      dataFrame(0x10000001, true, eight, 8),
      dataFrame(0x7FF, false, nullptr, 0),
      remoteFrame(0x100, false, 3),
      remoteFrame(0x1FFFFFFF, true, 8),
  };
  uint8_t buf[MAX_PAYLOAD];
  const size_t len = encodeFrames(header(), frames, 4, buf);
  TEST_ASSERT_EQUAL_UINT(HEADER_LEN + 13 + 5 + 5 + 5, len);
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(buf, len, p)));
  assertHeaderEqual(header(), p.header);
  TEST_ASSERT_EQUAL_UINT(4, p.frameCount);
  FrameReader r(p);
  Frame f;
  for (const Frame &want : frames) {
    TEST_ASSERT_TRUE(r.next(f));
    TEST_ASSERT_TRUE(f == want);
  }
  TEST_ASSERT_FALSE(r.next(f));
}

static void test_encode_sets_the_kind_whatever_the_header_says() {
  Header h = header();
  h.kind = Kind::Hello;
  const Frame f = remoteFrame(1, false, 0);
  uint8_t buf[MAX_PAYLOAD];
  TEST_ASSERT_EQUAL_UINT(HEADER_LEN + 5, encodeFrames(h, &f, 1, buf));
  TEST_ASSERT_EQUAL_UINT8(0, buf[3]);
  h.kind = Kind::Frames;
  TEST_ASSERT_EQUAL_UINT(HELLO_LEN, encodeHello(h, Hello(), buf));
  TEST_ASSERT_EQUAL_UINT8(1, buf[3]);
}

static void test_eighteen_full_frames_fill_a_packet() {
  const uint8_t aa[8] = {0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA};
  Frame frames[19];
  for (Frame &f : frames) {
    f = dataFrame(1, true, aa, 8);
  }
  uint8_t buf[MAX_PAYLOAD];
  TEST_ASSERT_EQUAL_UINT(MAX_PAYLOAD, encodeFrames(header(), frames, 18, buf));
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(buf, MAX_PAYLOAD, p)));
  TEST_ASSERT_EQUAL_UINT(18, p.frameCount);
}

static void test_encode_refuses_what_it_cant_send() {
  const uint8_t eight[8] = {0};
  Frame frames[19];
  for (Frame &f : frames) {
    f = dataFrame(1, true, eight, 8);
  }
  uint8_t buf[MAX_PAYLOAD];
  memset(buf, 0xEE, sizeof buf);
  TEST_ASSERT_EQUAL_UINT(0, encodeFrames(header(), frames, 19, buf));  // too many
  TEST_ASSERT_EQUAL_UINT(0, encodeFrames(header(), frames, 0, buf));   // none
  TEST_ASSERT_EQUAL_UINT(0, encodeFrames(header(), nullptr, 1, buf));
  Frame bad = frames[0];
  bad.dlc = 9;
  TEST_ASSERT_EQUAL_UINT(0, encodeFrames(header(), &bad, 1, buf));
  bad = frames[0];
  bad.extended = false;  // ID 1 still fits, but...
  bad.id = 0x800;        // ...this doesn't
  TEST_ASSERT_EQUAL_UINT(0, encodeFrames(header(), &bad, 1, buf));
  TEST_ASSERT_EQUAL_HEX8(0xEE, buf[0]);  // nothing written
}

static void test_hello_round_trips() {
  Hello hello;
  hello.role = Role::Monitor;
  hello.nodeId = 42;
  hello.uptimeS = 3600;
  hello.swMajor = 1;
  hello.swMinor = 2;
  hello.maxPayload = 250;
  uint8_t buf[MAX_PAYLOAD];
  const size_t len = encodeHello(header(), hello, buf);
  TEST_ASSERT_EQUAL_UINT(HELLO_LEN, len);
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(buf, len, p)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Kind::Hello), static_cast<uint8_t>(p.header.kind));
  assertHelloEqual(hello, p.hello);
}

static void test_a_longer_hello_from_a_later_minor_revision_still_decodes() {
  Hello hello;
  hello.role = Role::AirNode;
  hello.swMinor = 1;
  uint8_t buf[MAX_PAYLOAD] = {0};
  const size_t len = encodeHello(header(), hello, buf);
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(buf, len + 4, p)));
  assertHelloEqual(hello, p.hello);
}

// ---- Rejections the vectors don't cover --------------------------------------

static void test_rejects_bad_packets() {
  const uint8_t two[] = {1, 2};
  const Frame f = dataFrame(1, true, two, 2);
  uint8_t good[MAX_PAYLOAD];
  const size_t len = encodeFrames(header(), &f, 1, good);

  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::Foreign),
                          static_cast<uint8_t>(decodeBytes(nullptr, 0)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::Foreign),
                          static_cast<uint8_t>(decodeBytes(good, 1)));
  uint8_t a5[251];
  memset(a5, 0xA5, sizeof a5);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::Foreign),
                          static_cast<uint8_t>(decodeBytes(a5, sizeof a5)));
  // The record header itself cut short.
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::Truncated),
                          static_cast<uint8_t>(decodeBytes(good, HEADER_LEN + 3)));

  uint8_t b[MAX_PAYLOAD];
  memcpy(b, good, len);
  b[HEADER_LEN + 4] |= 0x10;  // reserved DLC bits
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::BadRecord),
                          static_cast<uint8_t>(decodeBytes(b, len)));

  // A remote frame asking for more than 8 bytes.
  const Frame rtr = remoteFrame(1, false, 2);
  const size_t rlen = encodeFrames(header(), &rtr, 1, b);
  b[HEADER_LEN + 4] = 9;
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::BadRecord),
                          static_cast<uint8_t>(decodeBytes(b, rlen)));
}

static void test_a_bad_record_after_good_ones_rejects_the_packet() {
  const Frame frames[] = {remoteFrame(1, true, 0), remoteFrame(2, true, 0)};
  uint8_t b[MAX_PAYLOAD];
  const size_t len = encodeFrames(header(), frames, 2, b);
  b[HEADER_LEN + 5 + 3] |= 0x80;  // the second record's reserved ID bit
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::BadRecord),
                          static_cast<uint8_t>(decodeBytes(b, len)));
}

// ---- Frame -------------------------------------------------------------------

static void test_frames_check_their_fields() {
  Frame f;
  const uint8_t nine[9] = {0};
  TEST_ASSERT_TRUE(Frame::makeData(0x7FF, false, nine, 8, f));
  TEST_ASSERT_FALSE(Frame::makeData(0x800, false, nine, 0, f));
  TEST_ASSERT_TRUE(Frame::makeData(0x1FFFFFFF, true, nine, 0, f));
  TEST_ASSERT_FALSE(Frame::makeData(0x20000000, true, nine, 0, f));
  TEST_ASSERT_FALSE(Frame::makeData(1, true, nine, 9, f));
  TEST_ASSERT_FALSE(Frame::makeData(1, true, nullptr, 1, f));
  TEST_ASSERT_FALSE(Frame::makeRemote(1, true, 9, f));
  TEST_ASSERT_FALSE(Frame::makeRemote(0x800, false, 0, f));

  f = Frame();
  TEST_ASSERT_TRUE(f.valid());
  f.data[0] = 1;  // past the length
  TEST_ASSERT_FALSE(f.valid());
}

static void test_a_failed_make_leaves_the_frame_alone() {
  const uint8_t one[] = {7};
  Frame f = dataFrame(5, false, one, 1);
  TEST_ASSERT_FALSE(Frame::makeData(0x800, false, one, 1, f));
  TEST_ASSERT_FALSE(Frame::makeRemote(1, true, 9, f));
  TEST_ASSERT_TRUE(f == dataFrame(5, false, one, 1));
}

static void test_frame_equality_compares_the_bus_view() {
  const uint8_t one[] = {7};
  TEST_ASSERT_TRUE(dataFrame(5, false, one, 1) == dataFrame(5, false, one, 1));
  TEST_ASSERT_TRUE(dataFrame(5, false, one, 1) != dataFrame(5, true, one, 1));
  TEST_ASSERT_TRUE(dataFrame(5, false, one, 1) != remoteFrame(5, false, 1));
  TEST_ASSERT_TRUE(dataFrame(5, false, one, 1) != dataFrame(6, false, one, 1));
  TEST_ASSERT_TRUE(remoteFrame(5, false, 1) != remoteFrame(5, false, 2));
  TEST_ASSERT_EQUAL_UINT8(0, remoteFrame(5, false, 8).payloadLen());
}

static void test_dronecan_priority() {
  TEST_ASSERT_EQUAL_INT(0x18, remoteFrame(0x18001234, true, 0).dronecanPriority());
  TEST_ASSERT_EQUAL_INT(0, remoteFrame(0x00FFFFFF, true, 0).dronecanPriority());
  TEST_ASSERT_EQUAL_INT(-1, remoteFrame(0x7FF, false, 0).dronecanPriority());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_constants_match_the_spec);
  RUN_TEST(test_kinds_and_roles_are_permanent);
  RUN_TEST(test_golden_packets_decode);
  RUN_TEST(test_golden_packets_encode_byte_for_byte);
  RUN_TEST(test_frames_round_trip);
  RUN_TEST(test_encode_sets_the_kind_whatever_the_header_says);
  RUN_TEST(test_eighteen_full_frames_fill_a_packet);
  RUN_TEST(test_encode_refuses_what_it_cant_send);
  RUN_TEST(test_hello_round_trips);
  RUN_TEST(test_a_longer_hello_from_a_later_minor_revision_still_decodes);
  RUN_TEST(test_rejects_bad_packets);
  RUN_TEST(test_a_bad_record_after_good_ones_rejects_the_packet);
  RUN_TEST(test_frames_check_their_fields);
  RUN_TEST(test_a_failed_make_leaves_the_frame_alone);
  RUN_TEST(test_frame_equality_compares_the_bus_view);
  RUN_TEST(test_dronecan_priority);
  return UNITY_END();
}
