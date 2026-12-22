// The WirelessCAN ESP-NOW wire protocol, version 2. The specification is
// WirelessCAN docs/firmware.md ("Wire protocol"), shared with the board
// firmware (src/core/src/protocol.rs there); WirelessCAN
// protocol/vectors/packets.json holds the golden packets both sides must
// reproduce (copied here in test/vectors/). Change it only in WirelessCAN,
// with a version bump. All multi-byte fields are little-endian.
//
// Every packet ends with an 8-byte tag: SipHash-2-4 under the network key,
// over a 4-byte binding and the packet before the tag. The binding is the
// receiver's boot ID for packets sent to one peer (FRAMES, HELLO) and 0 for
// the broadcast ANNOUNCE (binding()).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/frame.h"
#include "wireless_can/siphash.h"

namespace wireless_can {

// Every packet starts with these two bytes. 0xA5 isn't printable ASCII, so it
// never starts a WCB packet, whose first field is the network password.
constexpr uint8_t MAGIC_0 = 0xA5;
constexpr uint8_t MAGIC_1 = 0x43;
constexpr uint8_t VERSION = 2;

// The 20-byte header: magic, version, kind, then network_id, boot_id, seq
// and time_us, u32 each.
constexpr size_t HEADER_LEN = 20;
constexpr size_t TAG_LEN = 8;
// The shortest packet: a header and a tag.
constexpr size_t MIN_LEN = HEADER_LEN + TAG_LEN;
// ESP-NOW v1's payload limit, which every peer can receive.
constexpr size_t MAX_PAYLOAD = 250;
// Room for frame records between the header and the tag.
constexpr size_t FRAMES_ROOM = MAX_PAYLOAD - HEADER_LEN - TAG_LEN;
// A record with 8 data bytes: id (u32), dlc (u8), data.
constexpr size_t MAX_RECORD_LEN = 13;
// The most full records in one packet (20 + 17 x 13 + 8 = 249).
constexpr size_t MAX_FRAMES_PER_PACKET = FRAMES_ROOM / MAX_RECORD_LEN;
// The most records of any size in one packet (5 bytes each with no data).
constexpr size_t MAX_RECORDS_PER_PACKET = FRAMES_ROOM / 5;
// HELLO: the header, role, node_id, uptime_s (u32), sw_version (u8 x 2),
// max_payload (u16), the tag.
constexpr size_t HELLO_LEN = HEADER_LEN + 10 + TAG_LEN;
// ANNOUNCE: the header, role, node_id, the tag.
constexpr size_t ANNOUNCE_LEN = HEADER_LEN + 2 + TAG_LEN;

// The network's shared secret.
struct Key {
  uint8_t b[SIPHASH_KEY_LEN] = {0};
};

enum class Kind : uint8_t {
  Frames = 0,
  Hello = 1,
  Announce = 2,
};

// What a peer is. The values equal punderworks.wireless.Peer's ROLE_*.
enum class Role : uint8_t {
  Gateway = 0,
  AirNode = 1,
  Monitor = 2,
};

struct Header {
  Kind kind = Kind::Frames;
  uint32_t networkId = 0;
  // Random and nonzero at each boot of the sender.
  uint32_t bootId = 0;
  // FRAMES and HELLO: +1 per unicast the sender sends this receiver.
  // ANNOUNCE: a count of its own. 32 bits never wrap in practice.
  uint32_t seq = 0;
  // The sender's clock (us, wrapping) when the packet's first frame arrived,
  // or when it was sent. For monitors; never used to decide anything.
  uint32_t timeUs = 0;
};

struct Hello {
  Role role = Role::Gateway;
  // The sender's DroneCAN node ID; 0 if it has none.
  uint8_t nodeId = 0;
  uint32_t uptimeS = 0;
  uint8_t swMajor = 0;
  uint8_t swMinor = 0;
  // The largest payload the sender accepts.
  uint16_t maxPayload = MAX_PAYLOAD;
};

struct Announce {
  Role role = Role::Gateway;
  uint8_t nodeId = 0;
};

enum class DecodeError : uint8_t {
  None = 0,
  // Not our magic: a WCB packet or some other ESP-NOW traffic.
  Foreign,
  // Shorter than its kind's fixed part and the tag.
  TooShort,
  // Longer than ESP-NOW v1 allows.
  TooLong,
  UnsupportedVersion,
  UnknownKind,
  // Another network's packet.
  OtherNetwork,
  // The tag doesn't verify: the wrong key, a changed byte, or bound to
  // someone else.
  BadTag,
  // A FRAMES packet with no records.
  NoFrames,
  // A record runs past the tag.
  Truncated,
  // A record sets a reserved bit, has an 11-bit ID over 0x7FF, or a DLC
  // over 8.
  BadRecord,
  UnknownRole,
};

// Who is decoding: a packet must be for this network and under this key, and
// a unicast one must be bound to this boot.
struct Receiver {
  uint32_t networkId = 0;
  Key key;
  uint32_t bootId = 0;
};

// A decoded packet. It points into the buffer it was decoded from, which
// must outlive it. The records are checked when decoding, so reading them
// back (FrameReader) can't fail.
struct Packet {
  Header header;
  // Valid when header.kind is Kind::Hello.
  Hello hello;
  // Valid when header.kind is Kind::Announce.
  Announce announce;
  // FRAMES only: the records (up to the tag) and how many there are.
  const uint8_t *records = nullptr;
  size_t recordsLen = 0;
  size_t frameCount = 0;
};

// What a packet of `kind` sent to a peer whose boot ID is `peerBoot` is
// bound to.
inline uint32_t binding(Kind kind, uint32_t peerBoot) {
  return kind == Kind::Announce ? 0 : peerBoot;
}

// Decodes and authenticates one ESP-NOW payload into `out` (left unspecified
// on an error), checking in the order docs/firmware.md gives: magic, length,
// version, kind, network ID, the kind's fixed length, the tag, then the body.
DecodeError decode(const uint8_t *buf, size_t len, const Receiver &me, Packet &out);

// Reads the frames of a decoded FRAMES packet in order.
class FrameReader {
public:
  explicit FrameReader(const Packet &p) : at_(p.records), end_(p.records + p.recordsLen) {}
  // The next frame, or false at the end.
  bool next(Frame &out);

private:
  const uint8_t *at_;
  const uint8_t *end_;
};

// The bytes `f` takes in a FRAMES packet.
inline size_t recordLen(const Frame &f) { return 5 + f.payloadLen(); }

// The tag of `packet` (its `len` bytes before the tag) bound to `binding`:
// the SipHash-2-4 result, sent little-endian.
uint64_t computeTag(const Key &key, uint32_t binding, const uint8_t *packet, size_t len);

// Writes the tag into the last TAG_LEN bytes of the `len`-byte packet (len
// at least TAG_LEN), bound to `binding`. A FRAMES packet is sealed again for
// each peer it goes to.
void seal(uint8_t *packet, size_t len, const Key &key, uint32_t binding);

// Writes a FRAMES packet (header.kind is ignored) into `out` and seals it for
// `binding`. Returns its length, tag included; or 0, writing nothing, if
// there are no frames, any frame isn't valid(), or they don't fit one packet.
size_t encodeFrames(const Header &header, const Frame *frames, size_t count, const Key &key,
                    uint32_t binding, uint8_t (&out)[MAX_PAYLOAD]);

// Writes a HELLO (header.kind is ignored), sealed for `binding`: the peer's
// boot ID. Returns HELLO_LEN.
size_t encodeHello(const Header &header, const Hello &hello, const Key &key, uint32_t binding,
                   uint8_t (&out)[MAX_PAYLOAD]);

// Writes an ANNOUNCE (header.kind is ignored), sealed for 0. Returns
// ANNOUNCE_LEN.
size_t encodeAnnounce(const Header &header, const Announce &announce, const Key &key,
                      uint8_t (&out)[MAX_PAYLOAD]);

}  // namespace wireless_can
