// The WirelessCAN ESP-NOW wire protocol, version 1. The specification is
// WirelessCAN docs/firmware.md ("Wire protocol"), shared with the board
// firmware (src/core/src/protocol.rs there); WirelessCAN
// protocol/vectors/packets.json holds the golden packets both sides must
// reproduce (copied here in test/vectors/). Change it only in WirelessCAN,
// with a version bump. All multi-byte fields are little-endian.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/frame.h"

namespace wireless_can {

// Every packet starts with these two bytes. 0xA5 isn't printable ASCII, so it
// never starts a WCB packet, whose first field is the network password.
constexpr uint8_t MAGIC_0 = 0xA5;
constexpr uint8_t MAGIC_1 = 0x43;
constexpr uint8_t VERSION = 1;

// The 16-byte header: magic, version, kind, network_id (u32), boot_id (u16),
// seq (u16), time_us (u32).
constexpr size_t HEADER_LEN = 16;
// The largest ESP-NOW payload (ESP-NOW v1), which every peer can receive.
constexpr size_t MAX_PAYLOAD = 250;
// Room for frame records after the header.
constexpr size_t FRAMES_ROOM = MAX_PAYLOAD - HEADER_LEN;
// A record with 8 data bytes: id (u32), dlc (u8), data.
constexpr size_t MAX_RECORD_LEN = 13;
// The most records in one packet (16 + 18 x 13 = 250).
constexpr size_t MAX_FRAMES_PER_PACKET = FRAMES_ROOM / MAX_RECORD_LEN;
// A HELLO: the header, role, node_id, uptime_s (u32), sw_version (u8 x 2),
// max_payload (u16).
constexpr size_t HELLO_LEN = HEADER_LEN + 10;

enum class Kind : uint8_t {
  Frames = 0,
  Hello = 1,
};

// HELLO's role byte, the same values as punderworks.wireless.Peer's ROLE_*.
enum class Role : uint8_t {
  Gateway = 0,
  AirNode = 1,
  Monitor = 2,
};

struct Header {
  Kind kind = Kind::Frames;
  uint32_t networkId = 0;
  // Random at each boot of the sender.
  uint16_t bootId = 0;
  // +1 per packet the sender sends, of any kind; wraps.
  uint16_t seq = 0;
  // The sender's clock (us, wrapping) when the packet's first frame arrived,
  // or when a HELLO was sent. For monitors; never used to decide anything.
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

enum class DecodeError : uint8_t {
  None = 0,
  // Not our magic: a WCB packet or some other ESP-NOW traffic.
  Foreign,
  // Shorter than its kind's fixed part.
  TooShort,
  // Longer than ESP-NOW v1 allows.
  TooLong,
  UnsupportedVersion,
  UnknownKind,
  // A FRAMES packet with no records.
  NoFrames,
  // A record runs past the end of the packet.
  Truncated,
  // A record sets a reserved bit, has an 11-bit ID over 0x7FF, or a DLC
  // over 8.
  BadRecord,
  UnknownRole,
};

// A decoded packet. It points into the buffer it was decoded from, which
// must outlive it. The records are checked when decoding, so reading them
// back (FrameReader) can't fail.
struct Packet {
  Header header;
  // Valid when header.kind is Kind::Hello.
  Hello hello;
  // FRAMES only: the records and how many there are.
  const uint8_t *records = nullptr;
  size_t recordsLen = 0;
  size_t frameCount = 0;
};

// Decodes one ESP-NOW payload into `out` (left unspecified on an error). The
// caller then checks the network ID and the sender.
DecodeError decode(const uint8_t *buf, size_t len, Packet &out);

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

// Writes a FRAMES packet (header.kind is ignored) into `out`, which holds
// MAX_PAYLOAD bytes. Returns its length, or 0, writing nothing, if there are
// no frames, any frame isn't valid(), or they don't fit one packet.
size_t encodeFrames(const Header &header, const Frame *frames, size_t count,
                    uint8_t (&out)[MAX_PAYLOAD]);

// Writes a HELLO packet (header.kind is ignored) into `out`. Returns
// HELLO_LEN.
size_t encodeHello(const Header &header, const Hello &hello, uint8_t (&out)[MAX_PAYLOAD]);

}  // namespace wireless_can
