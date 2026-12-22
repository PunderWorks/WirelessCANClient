// A classic CAN 2.0 frame, as WirelessCAN carries it: an 11- or 29-bit ID,
// data or remote (RTR), 0 to 8 data bytes. The same type as WirelessCAN's
// src/core/src/frame.rs.
//
// It's a plain frame, not a DroneCAN one: a monitor or gateway carries any
// frame on the bus. EspNowBus converts to libcanard's CanardCANFrame.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace wireless_can {

constexpr uint32_t MAX_STANDARD_ID = 0x7FF;
constexpr uint32_t MAX_EXTENDED_ID = 0x1FFFFFFF;
constexpr uint8_t MAX_DATA = 8;

// The fields are public so a Frame can sit in a caller's array or a monitor
// entry, but only the make functions guarantee a valid one: valid() checks a
// frame built by hand. A valid frame keeps the bytes past its length zero, so
// == compares what's on the bus.
struct Frame {
  uint32_t id = 0;
  bool extended = false;
  bool remote = false;
  // The data length for a data frame, the requested length for a remote frame.
  uint8_t dlc = 0;
  uint8_t data[MAX_DATA] = {0};

  // A data frame; false (and `out` unchanged) if the ID doesn't fit its
  // format or there are more than 8 bytes.
  static bool makeData(uint32_t id, bool extended, const uint8_t *bytes, size_t len, Frame &out);
  // A remote frame requesting `dlc` bytes; false if the ID or DLC is out of
  // range.
  static bool makeRemote(uint32_t id, bool extended, uint8_t dlc, Frame &out);

  // The ID fits its format, the DLC is at most 8, and unused data bytes are 0.
  bool valid() const;
  // Data bytes on the wire: 0 for a remote frame.
  uint8_t payloadLen() const { return remote ? 0 : dlc; }
  // The DroneCAN priority (ID bits 24 to 28, lower is more urgent) of an
  // extended frame, or -1 for a standard frame, which isn't DroneCAN.
  int dronecanPriority() const;
  // Orders frames as CAN arbitration would: the lower key wins the bus. A
  // standard frame beats an extended frame with the same 11-bit base ID;
  // data beats remote with the same ID.
  uint64_t arbitrationKey() const;
};

bool operator==(const Frame &a, const Frame &b);
inline bool operator!=(const Frame &a, const Frame &b) { return !(a == b); }

}  // namespace wireless_can
