// Frames to and from libcanard's CanardCANFrame, whose `id` carries the
// flags: bit 31 extended, bit 30 remote, bit 29 error. Kept free of canard.h
// so it's tested natively; the ESP32 adapter checks these values against
// canard.h's.
#pragma once

#include <stdint.h>

#include "wireless_can/frame.h"

namespace wireless_can {

constexpr uint32_t CANARD_FLAG_EFF = 1UL << 31;
constexpr uint32_t CANARD_FLAG_RTR = 1UL << 30;
constexpr uint32_t CANARD_FLAG_ERR = 1UL << 29;

// A frame from a CanardCANFrame's id (flags included), data and length.
// False, leaving `out` alone, for an error frame, more than 8 bytes, or an ID
// too big for its format.
bool frameFromCanard(uint32_t canardId, const uint8_t *data, uint8_t len, Frame &out);

// The CanardCANFrame id (flags included) for `f`. Its data_len is f.dlc (a
// remote frame's requested length) and its data f.data.
uint32_t canardIdOf(const Frame &f);

// What a DroneCAN node takes: extended data frames.
inline bool isDronecan(const Frame &f) { return f.extended && !f.remote; }

}  // namespace wireless_can
