#include "wireless_can/frame.h"

#include <string.h>

namespace wireless_can {

namespace {

bool idFits(uint32_t id, bool extended) {
  return id <= (extended ? MAX_EXTENDED_ID : MAX_STANDARD_ID);
}

}  // namespace

bool Frame::makeData(uint32_t id, bool extended, const uint8_t *bytes, size_t len, Frame &out) {
  if (!idFits(id, extended) || len > MAX_DATA || (len > 0 && bytes == nullptr)) {
    return false;
  }
  Frame f;
  f.id = id;
  f.extended = extended;
  f.dlc = static_cast<uint8_t>(len);
  if (len > 0) {
    memcpy(f.data, bytes, len);
  }
  out = f;
  return true;
}

bool Frame::makeRemote(uint32_t id, bool extended, uint8_t dlc, Frame &out) {
  if (!idFits(id, extended) || dlc > MAX_DATA) {
    return false;
  }
  Frame f;
  f.id = id;
  f.extended = extended;
  f.remote = true;
  f.dlc = dlc;
  out = f;
  return true;
}

bool Frame::valid() const {
  if (!idFits(id, extended) || dlc > MAX_DATA) {
    return false;
  }
  for (uint8_t i = payloadLen(); i < MAX_DATA; i++) {
    if (data[i] != 0) {
      return false;
    }
  }
  return true;
}

int Frame::dronecanPriority() const {
  return extended ? static_cast<int>((id >> 24) & 0x1F) : -1;
}

uint64_t Frame::arbitrationKey() const {
  const uint64_t id29 = extended ? id : static_cast<uint64_t>(id) << 18;
  return (id29 << 2) | (static_cast<uint64_t>(extended) << 1) | static_cast<uint64_t>(remote);
}

bool operator==(const Frame &a, const Frame &b) {
  return a.id == b.id && a.extended == b.extended && a.remote == b.remote && a.dlc == b.dlc &&
         memcmp(a.data, b.data, MAX_DATA) == 0;
}

}  // namespace wireless_can
