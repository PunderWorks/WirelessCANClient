// The WirelessCAN ESP-NOW wire protocol, version 1. The specification is
// WirelessCAN docs/firmware.md ("Wire protocol"), shared with the board
// firmware; WirelessCAN protocol/vectors/packets.json holds the golden
// packets both sides must reproduce. Change it only with a version bump.
#pragma once

#include <stdint.h>

namespace wireless_can {

// Every packet starts with these two bytes.
constexpr uint8_t MAGIC_0 = 0xA5;
constexpr uint8_t MAGIC_1 = 0x43;
constexpr uint8_t VERSION = 1;

// The 16-byte header: magic, version, kind, network_id (u32), boot_id (u16),
// seq (u16), time_us (u32), all little-endian.
constexpr unsigned HEADER_LEN = 16;
// The largest ESP-NOW payload (ESP-NOW v1).
constexpr unsigned MAX_PAYLOAD = 250;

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

}  // namespace wireless_can
