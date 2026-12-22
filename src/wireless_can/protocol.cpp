#include "wireless_can/protocol.h"

#include <string.h>

namespace wireless_can {

namespace {

constexpr uint32_t ID_MASK = 0x1FFFFFFF;
constexpr uint32_t ID_EXTENDED = 1UL << 29;
constexpr uint32_t ID_REMOTE = 1UL << 30;
constexpr uint32_t ID_RESERVED = 1UL << 31;
constexpr uint8_t RECORD_HEADER_LEN = 5;

uint16_t u16At(const uint8_t *b) {
  return static_cast<uint16_t>(b[0] | (b[1] << 8));
}

uint32_t u32At(const uint8_t *b) {
  return static_cast<uint32_t>(b[0]) | (static_cast<uint32_t>(b[1]) << 8) |
         (static_cast<uint32_t>(b[2]) << 16) | (static_cast<uint32_t>(b[3]) << 24);
}

void putU16(uint8_t *b, uint16_t v) {
  b[0] = static_cast<uint8_t>(v);
  b[1] = static_cast<uint8_t>(v >> 8);
}

void putU32(uint8_t *b, uint32_t v) {
  b[0] = static_cast<uint8_t>(v);
  b[1] = static_cast<uint8_t>(v >> 8);
  b[2] = static_cast<uint8_t>(v >> 16);
  b[3] = static_cast<uint8_t>(v >> 24);
}

enum class Record : uint8_t { Ok, Truncated, Bad };

// Parses the record at `buf` into `out`, and its length into `len`.
Record parseRecord(const uint8_t *buf, size_t avail, Frame &out, size_t &len) {
  if (avail < RECORD_HEADER_LEN) {
    return Record::Truncated;
  }
  const uint32_t raw = u32At(buf);
  const uint8_t dlc = buf[4];
  if ((raw & ID_RESERVED) != 0 || (dlc & 0xF0) != 0) {
    return Record::Bad;
  }
  const uint32_t id = raw & ID_MASK;
  const bool extended = (raw & ID_EXTENDED) != 0;
  if ((raw & ID_REMOTE) != 0) {
    if (!Frame::makeRemote(id, extended, dlc, out)) {
      return Record::Bad;
    }
  } else {
    if (dlc > MAX_DATA) {
      return Record::Bad;
    }
    if (avail < RECORD_HEADER_LEN + static_cast<size_t>(dlc)) {
      return Record::Truncated;
    }
    if (!Frame::makeData(id, extended, buf + RECORD_HEADER_LEN, dlc, out)) {
      return Record::Bad;
    }
  }
  len = recordLen(out);
  return Record::Ok;
}

size_t writeHeader(const Header &h, Kind kind, uint8_t *out) {
  out[0] = MAGIC_0;
  out[1] = MAGIC_1;
  out[2] = VERSION;
  out[3] = static_cast<uint8_t>(kind);
  putU32(out + 4, h.networkId);
  putU32(out + 8, h.bootId);
  putU32(out + 12, h.seq);
  putU32(out + 16, h.timeUs);
  return HEADER_LEN;
}

// Compares tags without stopping at the first difference.
bool sameTag(uint64_t want, const uint8_t *got) {
  uint8_t diff = 0;
  for (size_t i = 0; i < TAG_LEN; i++) {
    diff = static_cast<uint8_t>(diff | (static_cast<uint8_t>(want >> (8 * i)) ^ got[i]));
  }
  return diff == 0;
}

bool roleFrom(uint8_t v, Role &out) {
  if (v > static_cast<uint8_t>(Role::Monitor)) {
    return false;
  }
  out = static_cast<Role>(v);
  return true;
}

}  // namespace

DecodeError decode(const uint8_t *buf, size_t len, const Receiver &me, Packet &out) {
  if (buf == nullptr || len < 2 || buf[0] != MAGIC_0 || buf[1] != MAGIC_1) {
    return DecodeError::Foreign;
  }
  if (len < MIN_LEN) {
    return DecodeError::TooShort;
  }
  if (len > MAX_PAYLOAD) {
    return DecodeError::TooLong;
  }
  if (buf[2] != VERSION) {
    return DecodeError::UnsupportedVersion;
  }
  Packet p;
  size_t min = MIN_LEN;
  switch (buf[3]) {
    case static_cast<uint8_t>(Kind::Frames):
      p.header.kind = Kind::Frames;
      break;
    case static_cast<uint8_t>(Kind::Hello):
      p.header.kind = Kind::Hello;
      min = HELLO_LEN;
      break;
    case static_cast<uint8_t>(Kind::Announce):
      p.header.kind = Kind::Announce;
      min = ANNOUNCE_LEN;
      break;
    default:
      return DecodeError::UnknownKind;
  }
  p.header.networkId = u32At(buf + 4);
  p.header.bootId = u32At(buf + 8);
  p.header.seq = u32At(buf + 12);
  p.header.timeUs = u32At(buf + 16);
  if (p.header.networkId != me.networkId) {
    return DecodeError::OtherNetwork;
  }
  if (len < min) {
    return DecodeError::TooShort;
  }
  const size_t packetLen = len - TAG_LEN;
  if (!sameTag(computeTag(me.key, binding(p.header.kind, me.bootId), buf, packetLen),
               buf + packetLen)) {
    return DecodeError::BadTag;
  }

  const uint8_t *rest = buf + HEADER_LEN;
  const size_t restLen = packetLen - HEADER_LEN;
  switch (p.header.kind) {
    case Kind::Frames: {
      if (restLen == 0) {
        return DecodeError::NoFrames;
      }
      size_t at = 0;
      while (at < restLen) {
        Frame f;
        size_t recLen = 0;
        switch (parseRecord(rest + at, restLen - at, f, recLen)) {
          case Record::Truncated:
            return DecodeError::Truncated;
          case Record::Bad:
            return DecodeError::BadRecord;
          case Record::Ok:
            break;
        }
        at += recLen;
        p.frameCount++;
      }
      p.records = rest;
      p.recordsLen = restLen;
      break;
    }
    case Kind::Hello:
      // A later minor revision may append fields: ignore bytes past them.
      if (!roleFrom(rest[0], p.hello.role)) {
        return DecodeError::UnknownRole;
      }
      p.hello.nodeId = rest[1];
      p.hello.uptimeS = u32At(rest + 2);
      p.hello.swMajor = rest[6];
      p.hello.swMinor = rest[7];
      p.hello.maxPayload = u16At(rest + 8);
      break;
    case Kind::Announce:
      if (!roleFrom(rest[0], p.announce.role)) {
        return DecodeError::UnknownRole;
      }
      p.announce.nodeId = rest[1];
      break;
  }
  out = p;
  return DecodeError::None;
}

bool FrameReader::next(Frame &out) {
  size_t len = 0;
  if (at_ >= end_ || parseRecord(at_, static_cast<size_t>(end_ - at_), out, len) != Record::Ok) {
    return false;
  }
  at_ += len;
  return true;
}

uint64_t computeTag(const Key &key, uint32_t binding, const uint8_t *packet, size_t len) {
  SipHash24 h(key.b);
  h.updateU32(binding);
  h.update(packet, len);
  return h.finish();
}

void seal(uint8_t *packet, size_t len, const Key &key, uint32_t binding) {
  const size_t at = len - TAG_LEN;
  const uint64_t tag = computeTag(key, binding, packet, at);
  putU32(packet + at, static_cast<uint32_t>(tag));
  putU32(packet + at + 4, static_cast<uint32_t>(tag >> 32));
}

size_t encodeFrames(const Header &header, const Frame *frames, size_t count, const Key &key,
                    uint32_t binding, uint8_t (&out)[MAX_PAYLOAD]) {
  if (frames == nullptr || count == 0) {
    return 0;
  }
  size_t total = HEADER_LEN + TAG_LEN;
  for (size_t i = 0; i < count; i++) {
    if (!frames[i].valid()) {
      return 0;
    }
    total += recordLen(frames[i]);
  }
  if (total > MAX_PAYLOAD) {
    return 0;
  }
  size_t at = writeHeader(header, Kind::Frames, out);
  for (size_t i = 0; i < count; i++) {
    const Frame &f = frames[i];
    uint32_t raw = f.id;
    if (f.extended) {
      raw |= ID_EXTENDED;
    }
    if (f.remote) {
      raw |= ID_REMOTE;
    }
    putU32(out + at, raw);
    out[at + 4] = f.dlc;
    memcpy(out + at + RECORD_HEADER_LEN, f.data, f.payloadLen());
    at += recordLen(f);
  }
  seal(out, total, key, binding);
  return total;
}

size_t encodeHello(const Header &header, const Hello &hello, const Key &key, uint32_t binding,
                   uint8_t (&out)[MAX_PAYLOAD]) {
  uint8_t *b = out + writeHeader(header, Kind::Hello, out);
  b[0] = static_cast<uint8_t>(hello.role);
  b[1] = hello.nodeId;
  putU32(b + 2, hello.uptimeS);
  b[6] = hello.swMajor;
  b[7] = hello.swMinor;
  putU16(b + 8, hello.maxPayload);
  seal(out, HELLO_LEN, key, binding);
  return HELLO_LEN;
}

size_t encodeAnnounce(const Header &header, const Announce &announce, const Key &key,
                      uint8_t (&out)[MAX_PAYLOAD]) {
  uint8_t *b = out + writeHeader(header, Kind::Announce, out);
  b[0] = static_cast<uint8_t>(announce.role);
  b[1] = announce.nodeId;
  seal(out, ANNOUNCE_LEN, key, 0);
  return ANNOUNCE_LEN;
}

}  // namespace wireless_can
