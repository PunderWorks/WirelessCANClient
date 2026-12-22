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

static const uint32_t NET = 0x12345678;
static const uint32_t ME = 0x0B007ED0;

static Key key(uint8_t fill) {
  Key k;
  memset(k.b, fill, sizeof k.b);
  return k;
}

static Receiver me() {
  Receiver r;
  r.networkId = NET;
  r.key = key(7);
  r.bootId = ME;
  return r;
}

static Receiver goldenReceiver() {
  Receiver r;
  r.networkId = golden::RECEIVER_NETWORK_ID;
  memcpy(r.key.b, golden::RECEIVER_KEY, sizeof r.key.b);
  r.bootId = golden::RECEIVER_BOOT_ID;
  return r;
}

static Header header() {
  Header h;
  h.networkId = NET;
  h.bootId = 0xBEEF0001;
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
  TEST_ASSERT_EQUAL_HEX32(want.bootId, got.bootId);
  TEST_ASSERT_EQUAL_HEX32(want.seq, got.seq);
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

static void assertAnnounceEqual(const Announce &want, const Announce &got) {
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(want.role), static_cast<uint8_t>(got.role));
  TEST_ASSERT_EQUAL_UINT8(want.nodeId, got.nodeId);
}

static DecodeError decodeAs(const Receiver &r, const uint8_t *b, size_t len) {
  Packet p;
  return decode(b, len, r, p);
}

static DecodeError decodeBytes(const uint8_t *b, size_t len) { return decodeAs(me(), b, len); }

#define ASSERT_DECODE(err, b, len) \
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::err), \
                          static_cast<uint8_t>(decodeBytes((b), (len))))

// A FRAMES packet with one extended frame carrying {1, 2}, sealed for ME.
static size_t goodPacket(uint8_t (&out)[MAX_PAYLOAD]) {
  const uint8_t two[] = {1, 2};
  const Frame f = dataFrame(1, true, two, 2);
  return encodeFrames(header(), &f, 1, key(7), ME, out);
}

// Seals the first `len` bytes of `b` again for ME under key(7).
static const uint8_t *resealed(uint8_t *b, size_t len) {
  seal(b, len, key(7), ME);
  return b;
}

// ---- Constants ---------------------------------------------------------------

static void test_constants_match_the_spec() {
  TEST_ASSERT_EQUAL_HEX8(0xA5, MAGIC_0);
  TEST_ASSERT_EQUAL_HEX8(0x43, MAGIC_1);
  TEST_ASSERT_EQUAL_UINT8(2, VERSION);
  TEST_ASSERT_EQUAL_UINT(golden::PROTOCOL_VERSION, VERSION);
  TEST_ASSERT_EQUAL_UINT(20, HEADER_LEN);
  TEST_ASSERT_EQUAL_UINT(8, TAG_LEN);
  TEST_ASSERT_EQUAL_UINT(28, MIN_LEN);
  TEST_ASSERT_EQUAL_UINT(250, MAX_PAYLOAD);
  TEST_ASSERT_EQUAL_UINT(222, FRAMES_ROOM);
  TEST_ASSERT_EQUAL_UINT(17, MAX_FRAMES_PER_PACKET);
  TEST_ASSERT_EQUAL_UINT(44, MAX_RECORDS_PER_PACKET);
  TEST_ASSERT_EQUAL_UINT(38, HELLO_LEN);
  TEST_ASSERT_EQUAL_UINT(30, ANNOUNCE_LEN);
}

static void test_kinds_and_roles_are_permanent() {
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(Kind::Frames));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<uint8_t>(Kind::Hello));
  TEST_ASSERT_EQUAL_UINT8(2, static_cast<uint8_t>(Kind::Announce));
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(Role::Gateway));
  TEST_ASSERT_EQUAL_UINT8(1, static_cast<uint8_t>(Role::AirNode));
  TEST_ASSERT_EQUAL_UINT8(2, static_cast<uint8_t>(Role::Monitor));
}

// ---- Golden packets ----------------------------------------------------------

static void test_golden_siphash_vectors() {
  TEST_ASSERT_EQUAL_UINT(64, golden::kSipHashVectorCount);
  for (size_t i = 0; i < golden::kSipHashVectorCount; i++) {
    const golden::SipHashVector &v = golden::kSipHashVectors[i];
    TEST_ASSERT_EQUAL_HEX64(v.tag, SipHash24::hash(golden::SIPHASH_KEY, v.message, v.len));
  }
}

static void test_golden_packets_decode() {
  TEST_ASSERT_EQUAL_UINT(27, golden::kPacketCount);
  const Receiver r = goldenReceiver();
  for (size_t i = 0; i < golden::kPacketCount; i++) {
    const golden::Packet &g = golden::kPackets[i];
    Packet p;
    const DecodeError err = decode(g.bytes, g.len, r, p);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(static_cast<uint8_t>(g.error), static_cast<uint8_t>(err),
                                    g.name);
    if (err != DecodeError::None) {
      continue;
    }
    assertHeaderEqual(g.header, p.header);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(g.binding, binding(p.header.kind, r.bootId), g.name);
    if (p.header.kind == Kind::Hello) {
      assertHelloEqual(g.hello, p.hello);
      continue;
    }
    if (p.header.kind == Kind::Announce) {
      assertAnnounceEqual(g.announce, p.announce);
      continue;
    }
    TEST_ASSERT_EQUAL_UINT_MESSAGE(g.frameCount, p.frameCount, g.name);
    FrameReader reader(p);
    Frame f;
    for (size_t j = 0; j < g.frameCount; j++) {
      TEST_ASSERT_TRUE_MESSAGE(reader.next(f), g.name);
      TEST_ASSERT_TRUE_MESSAGE(f == goldenFrame(g.frames[j]), g.name);
    }
    TEST_ASSERT_FALSE(reader.next(f));
  }
}

static void test_golden_packets_encode_byte_for_byte() {
  const Receiver r = goldenReceiver();
  size_t encoded = 0;
  for (size_t i = 0; i < golden::kPacketCount; i++) {
    const golden::Packet &g = golden::kPackets[i];
    if (g.error != DecodeError::None) {
      continue;
    }
    uint8_t out[MAX_PAYLOAD];
    memset(out, 0xEE, sizeof out);
    size_t len;
    switch (g.header.kind) {
      case Kind::Hello:
        len = encodeHello(g.header, g.hello, r.key, g.binding, out);
        break;
      case Kind::Announce:
        TEST_ASSERT_EQUAL_HEX32(0, g.binding);
        len = encodeAnnounce(g.header, g.announce, r.key, out);
        break;
      default: {
        Frame frames[MAX_FRAMES_PER_PACKET];
        TEST_ASSERT_TRUE(g.frameCount <= MAX_FRAMES_PER_PACKET);
        for (size_t j = 0; j < g.frameCount; j++) {
          frames[j] = goldenFrame(g.frames[j]);
        }
        len = encodeFrames(g.header, frames, g.frameCount, r.key, g.binding, out);
        break;
      }
    }
    TEST_ASSERT_EQUAL_UINT_MESSAGE(g.len, len, g.name);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(g.bytes, out, g.len, g.name);
    encoded++;
  }
  TEST_ASSERT_EQUAL_UINT(6, encoded);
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
  const size_t len = encodeFrames(header(), frames, 4, key(7), ME, buf);
  TEST_ASSERT_EQUAL_UINT(HEADER_LEN + 13 + 5 + 5 + 5 + TAG_LEN, len);
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(buf, len, me(), p)));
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
  TEST_ASSERT_EQUAL_UINT(MIN_LEN + 5, encodeFrames(h, &f, 1, key(7), ME, buf));
  TEST_ASSERT_EQUAL_UINT8(0, buf[3]);
  h.kind = Kind::Announce;
  TEST_ASSERT_EQUAL_UINT(HELLO_LEN, encodeHello(h, Hello(), key(7), ME, buf));
  TEST_ASSERT_EQUAL_UINT8(1, buf[3]);
  h.kind = Kind::Frames;
  TEST_ASSERT_EQUAL_UINT(ANNOUNCE_LEN, encodeAnnounce(h, Announce(), key(7), buf));
  TEST_ASSERT_EQUAL_UINT8(2, buf[3]);
}

static void test_seventeen_full_frames_fill_a_packet() {
  const uint8_t aa[8] = {0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA};
  Frame frames[18];
  for (Frame &f : frames) {
    f = dataFrame(1, true, aa, 8);
  }
  uint8_t buf[MAX_PAYLOAD];
  TEST_ASSERT_EQUAL_UINT(249, encodeFrames(header(), frames, 17, key(7), ME, buf));
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(buf, 249, me(), p)));
  TEST_ASSERT_EQUAL_UINT(17, p.frameCount);
}

static void test_the_most_records_fill_the_room_exactly() {
  Frame frames[MAX_RECORDS_PER_PACKET + 1];
  for (Frame &f : frames) {
    f = dataFrame(1, true, nullptr, 0);
  }
  uint8_t buf[MAX_PAYLOAD];
  const size_t len = encodeFrames(header(), frames, MAX_RECORDS_PER_PACKET, key(7), ME, buf);
  TEST_ASSERT_EQUAL_UINT(MIN_LEN + 5 * MAX_RECORDS_PER_PACKET, len);
  TEST_ASSERT_TRUE(len <= MAX_PAYLOAD);
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(buf, len, me(), p)));
  TEST_ASSERT_EQUAL_UINT(MAX_RECORDS_PER_PACKET, p.frameCount);
  TEST_ASSERT_EQUAL_UINT(0, encodeFrames(header(), frames, MAX_RECORDS_PER_PACKET + 1, key(7),
                                         ME, buf));
}

static void test_encode_refuses_what_it_cant_send() {
  const uint8_t eight[8] = {0};
  Frame frames[18];
  for (Frame &f : frames) {
    f = dataFrame(1, true, eight, 8);
  }
  const Key k = key(7);
  uint8_t buf[MAX_PAYLOAD];
  memset(buf, 0xEE, sizeof buf);
  TEST_ASSERT_EQUAL_UINT(0, encodeFrames(header(), frames, 18, k, ME, buf));  // too many
  TEST_ASSERT_EQUAL_UINT(0, encodeFrames(header(), frames, 0, k, ME, buf));   // none
  TEST_ASSERT_EQUAL_UINT(0, encodeFrames(header(), nullptr, 1, k, ME, buf));
  Frame bad = frames[0];
  bad.dlc = 9;
  TEST_ASSERT_EQUAL_UINT(0, encodeFrames(header(), &bad, 1, k, ME, buf));
  bad = frames[0];
  bad.extended = false;  // ID 1 still fits, but...
  bad.id = 0x800;        // ...this doesn't
  TEST_ASSERT_EQUAL_UINT(0, encodeFrames(header(), &bad, 1, k, ME, buf));
  TEST_ASSERT_EQUAL_HEX8(0xEE, buf[0]);  // nothing written
}

static void test_a_packet_verifies_only_where_it_is_bound() {
  uint8_t buf[MAX_PAYLOAD];
  const size_t len = goodPacket(buf);
  Receiver otherBoot = me();
  otherBoot.bootId = ME + 1;
  Receiver otherKey = me();
  otherKey.key = key(8);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::BadTag),
                          static_cast<uint8_t>(decodeAs(otherBoot, buf, len)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::BadTag),
                          static_cast<uint8_t>(decodeAs(otherKey, buf, len)));
  // Sealed again for the other boot, it verifies there and not here.
  seal(buf, len, key(7), ME + 1);
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decodeAs(otherBoot, buf, len)));
  ASSERT_DECODE(BadTag, buf, len);
}

static void test_the_tag_is_sent_little_endian() {
  uint8_t buf[MAX_PAYLOAD];
  const size_t len = goodPacket(buf);
  const uint64_t tag = computeTag(key(7), ME, buf, len - TAG_LEN);
  for (size_t i = 0; i < TAG_LEN; i++) {
    TEST_ASSERT_EQUAL_HEX8(static_cast<uint8_t>(tag >> (8 * i)), buf[len - TAG_LEN + i]);
  }
  // Every tag byte counts, not just the first.
  for (size_t i = 0; i < TAG_LEN; i++) {
    uint8_t b[MAX_PAYLOAD];
    memcpy(b, buf, len);
    b[len - TAG_LEN + i] ^= 0x01;
    ASSERT_DECODE(BadTag, b, len);
  }
}

static void test_hello_and_announce_round_trip() {
  Hello hello;
  hello.role = Role::Monitor;
  hello.nodeId = 42;
  hello.uptimeS = 3600;
  hello.swMajor = 1;
  hello.swMinor = 2;
  hello.maxPayload = 250;
  uint8_t buf[MAX_PAYLOAD];
  size_t len = encodeHello(header(), hello, key(7), ME, buf);
  TEST_ASSERT_EQUAL_UINT(HELLO_LEN, len);
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(buf, len, me(), p)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Kind::Hello), static_cast<uint8_t>(p.header.kind));
  assertHelloEqual(hello, p.hello);

  Announce announce;
  announce.role = Role::Gateway;
  announce.nodeId = 41;
  len = encodeAnnounce(header(), announce, key(7), buf);
  TEST_ASSERT_EQUAL_UINT(ANNOUNCE_LEN, len);
  // Bound to 0, it verifies at any boot.
  const uint32_t boots[] = {ME, 1, 0xFFFFFFFF};
  for (uint32_t boot : boots) {
    Receiver r = me();
    r.bootId = boot;
    TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(buf, len, r, p)));
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Kind::Announce),
                            static_cast<uint8_t>(p.header.kind));
    assertAnnounceEqual(announce, p.announce);
  }
}

static void test_a_longer_hello_from_a_later_minor_revision_still_decodes() {
  Hello hello;
  hello.role = Role::AirNode;
  hello.swMinor = 1;
  uint8_t buf[MAX_PAYLOAD] = {0};
  const size_t len = encodeHello(header(), hello, key(7), ME, buf);
  // Four more bytes before the tag.
  memmove(buf + len - TAG_LEN + 4, buf + len - TAG_LEN, TAG_LEN);
  const size_t longer = len + 4;
  Packet p;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode(resealed(buf, longer), longer, me(), p)));
  assertHelloEqual(hello, p.hello);
  TEST_ASSERT_EQUAL_HEX32(5, binding(Kind::Hello, 5));
  TEST_ASSERT_EQUAL_HEX32(5, binding(Kind::Frames, 5));
  TEST_ASSERT_EQUAL_HEX32(0, binding(Kind::Announce, 5));
}

// ---- Rejections the vectors don't cover --------------------------------------

static void test_rejects_bad_packets() {
  uint8_t good[MAX_PAYLOAD];
  const size_t len = goodPacket(good);
  uint8_t b[MAX_PAYLOAD];

  ASSERT_DECODE(Foreign, nullptr, 0);
  ASSERT_DECODE(Foreign, good, 1);
  ASSERT_DECODE(Foreign, reinterpret_cast<const uint8_t *>("password"), 8);
  ASSERT_DECODE(TooShort, good, MIN_LEN - 1);
  uint8_t a5[251];
  memset(a5, 0xA5, sizeof a5);
  ASSERT_DECODE(Foreign, a5, sizeof a5);
  a5[1] = MAGIC_1;
  ASSERT_DECODE(TooLong, a5, sizeof a5);

  memcpy(b, good, len);
  b[2] = 1;
  ASSERT_DECODE(UnsupportedVersion, b, len);
  memcpy(b, good, len);
  b[3] = 9;
  ASSERT_DECODE(UnknownKind, b, len);
  memcpy(b, good, len);
  b[4] ^= 1;
  ASSERT_DECODE(OtherNetwork, resealed(b, len), len);
  memcpy(b, good, len);
  b[HEADER_LEN + 5] ^= 1;
  ASSERT_DECODE(BadTag, b, len);

  // Body errors only show once the tag verifies.
  memset(b, 0, sizeof b);
  memcpy(b, good, HEADER_LEN);
  ASSERT_DECODE(NoFrames, resealed(b, MIN_LEN), MIN_LEN);
  memcpy(b, good, len);
  memmove(b + len - TAG_LEN - 1, b + len - TAG_LEN, TAG_LEN);  // drop the last data byte
  ASSERT_DECODE(Truncated, resealed(b, len - 1), len - 1);
  // The record header itself cut short.
  memcpy(b, good, HEADER_LEN + 3);
  ASSERT_DECODE(Truncated, resealed(b, MIN_LEN + 3), MIN_LEN + 3);
  memcpy(b, good, len);
  b[HEADER_LEN + 3] |= 0x80;  // the reserved ID bit
  ASSERT_DECODE(BadRecord, resealed(b, len), len);
  memcpy(b, good, len);
  b[HEADER_LEN + 4] |= 0x10;  // reserved DLC bits
  ASSERT_DECODE(BadRecord, resealed(b, len), len);
  memcpy(b, good, len);
  b[HEADER_LEN + 4] = 9;  // DLC over 8
  ASSERT_DECODE(BadRecord, resealed(b, len), len);
  memcpy(b, good, len);
  b[HEADER_LEN + 3] &= static_cast<uint8_t>(~0x20);  // a standard frame...
  b[HEADER_LEN + 1] = 0x08;                          // ...with ID 0x801, over 11 bits
  ASSERT_DECODE(BadRecord, resealed(b, len), len);

  // A remote frame asking for more than 8 bytes.
  const Frame rtr = remoteFrame(1, false, 2);
  const size_t rlen = encodeFrames(header(), &rtr, 1, key(7), ME, b);
  b[HEADER_LEN + 4] = 9;
  ASSERT_DECODE(BadRecord, resealed(b, rlen), rlen);
}

static void test_a_bad_record_after_good_ones_rejects_the_packet() {
  const Frame frames[] = {remoteFrame(1, true, 0), remoteFrame(2, true, 0)};
  uint8_t b[MAX_PAYLOAD];
  const size_t len = encodeFrames(header(), frames, 2, key(7), ME, b);
  b[HEADER_LEN + 5 + 3] |= 0x80;  // the second record's reserved ID bit
  ASSERT_DECODE(BadRecord, resealed(b, len), len);
}

static void test_rejects_bad_hellos_and_announces() {
  Hello hello;
  hello.nodeId = 40;
  uint8_t buf[MAX_PAYLOAD];
  size_t len = encodeHello(header(), hello, key(7), ME, buf);
  uint8_t b[MAX_PAYLOAD];
  memcpy(b, buf, len);
  memmove(b + len - TAG_LEN - 1, b + len - TAG_LEN, TAG_LEN);
  ASSERT_DECODE(TooShort, resealed(b, len - 1), len - 1);
  buf[HEADER_LEN] = 3;
  ASSERT_DECODE(UnknownRole, resealed(buf, len), len);

  len = encodeAnnounce(header(), Announce(), key(7), buf);
  memcpy(b, buf, len);
  memmove(b + len - TAG_LEN - 1, b + len - TAG_LEN, TAG_LEN);
  seal(b, len - 1, key(7), 0);
  ASSERT_DECODE(TooShort, b, len - 1);
  buf[HEADER_LEN] = 7;
  seal(buf, len, key(7), 0);
  ASSERT_DECODE(UnknownRole, buf, len);
  // Sealed for this receiver, as a unicast would be: not an ANNOUNCE's binding.
  buf[HEADER_LEN] = 0;
  ASSERT_DECODE(BadTag, resealed(buf, len), len);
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
  RUN_TEST(test_golden_siphash_vectors);
  RUN_TEST(test_golden_packets_decode);
  RUN_TEST(test_golden_packets_encode_byte_for_byte);
  RUN_TEST(test_frames_round_trip);
  RUN_TEST(test_encode_sets_the_kind_whatever_the_header_says);
  RUN_TEST(test_seventeen_full_frames_fill_a_packet);
  RUN_TEST(test_the_most_records_fill_the_room_exactly);
  RUN_TEST(test_encode_refuses_what_it_cant_send);
  RUN_TEST(test_a_packet_verifies_only_where_it_is_bound);
  RUN_TEST(test_the_tag_is_sent_little_endian);
  RUN_TEST(test_hello_and_announce_round_trip);
  RUN_TEST(test_a_longer_hello_from_a_later_minor_revision_still_decodes);
  RUN_TEST(test_rejects_bad_packets);
  RUN_TEST(test_a_bad_record_after_good_ones_rejects_the_packet);
  RUN_TEST(test_rejects_bad_hellos_and_announces);
  RUN_TEST(test_frames_check_their_fields);
  RUN_TEST(test_a_failed_make_leaves_the_frame_alone);
  RUN_TEST(test_frame_equality_compares_the_bus_view);
  RUN_TEST(test_dronecan_priority);
  return UNITY_END();
}
