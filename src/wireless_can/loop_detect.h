// Short-lived frame histories, which catch a second gateway on the same wire
// (WirelessCAN docs/firmware.md, "Loop detection"; src/core/src/
// loop_detect.rs).
//
// The gateway keeps two: the frames it put on the wire from the air (tagged
// with the peer they came from), and the frames it sent to the air. A frame
// that turns up again within WINDOW_US where it shouldn't is an echo, and
// dropping it is what keeps a wiring fault from looping.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/frame.h"
#include "wireless_can/peer_filter.h"

namespace wireless_can {

class History {
public:
  static constexpr size_t SIZE = 128;
  static constexpr uint64_t WINDOW_US = 50000;

  // Remembers `frame` with a peer tag. The oldest entry makes room.
  void record(const Frame &frame, uint8_t peer, uint64_t nowUs);
  // True if `frame` was recorded within the window with a tag `from`
  // accepts. The match is used up, so one recorded frame accounts for one
  // echo. Expired entries are forgotten.
  bool take(const Frame &frame, uint64_t nowUs, PeerFilter from);

private:
  struct Entry {
    bool used = false;
    uint8_t peer = 0;
    uint64_t atUs = 0;
    Frame frame;
  };

  Entry entries_[SIZE];
  size_t next_ = 0;
};

}  // namespace wireless_can
