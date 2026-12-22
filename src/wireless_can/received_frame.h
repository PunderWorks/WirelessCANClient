// One frame received over the air, with where and when it came from: what the
// monitor ring holds and the node's receive queue hands the application.
#pragma once

#include <stdint.h>

#include "wireless_can/frame.h"
#include "wireless_can/peers.h"

namespace wireless_can {

struct ReceivedFrame {
  // This device's clock (us) when the packet arrived.
  uint64_t rxUs = 0;
  // The sender's clock (us, wrapping) when it received the packet's first
  // frame from its bus.
  uint32_t senderTimeUs = 0;
  // The packet's sequence number (per receiver: see protocol.h).
  uint32_t seq = 0;
  int8_t rssiDbm = 0;
  // The peer it came through: its index in the peer table, its MAC, and its
  // DroneCAN node ID from its last ANNOUNCE or HELLO (0 if none yet).
  uint8_t peerIndex = 0;
  uint8_t peerNodeId = 0;
  Mac peer;
  Frame frame;
};

}  // namespace wireless_can
