// Frames waiting to go on the local CAN bus: a stable priority queue
// (WirelessCAN docs/firmware.md, "Forwarding rules"; src/core/src/
// wire_queue.rs). The most urgent frame by CAN arbitration goes first, and
// frames that tie keep their order, so a DroneCAN multi-frame transfer
// (whose frames share one ID) stays in order.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/frame.h"
#include "wireless_can/peer_filter.h"
#include "wireless_can/ring.h"

namespace wireless_can {

// Where a frame came from: over the air from peer `peer` (its index in the
// peer table), or from this device's own node.
struct Origin {
  bool own = true;
  uint8_t peer = 0;

  static Origin ownNode() { return Origin(); }
  static Origin air(uint8_t p) { return Origin{false, p}; }
  bool fromAir(PeerFilter f) const { return !own && f.accepts(peer); }
};

inline bool operator==(const Origin &a, const Origin &b) {
  return a.own == b.own && (a.own || a.peer == b.peer);
}

class WireQueue {
public:
  static constexpr size_t CAPACITY = 64;

  size_t size() const { return frames_.size(); }
  bool empty() const { return frames_.empty(); }
  // Frames dropped because the queue was full. Wraps.
  uint32_t dropped() const { return dropped_; }

  // Queues `frame`. When full, the least urgent frame is dropped (the newest
  // of equals), which may be `frame` itself.
  void push(const Frame &frame, Origin origin);
  // Removes the oldest queued copy of `frame` that came from the air from a
  // peer `from` accepts. True if there was one.
  bool takeFromAir(const Frame &frame, PeerFilter from);
  // True if such a copy is queued.
  bool hasFromAir(const Frame &frame, PeerFilter from) const;
  // Takes the frame to transmit next; false if empty.
  bool pop(Frame &frame, Origin &origin);

private:
  struct Queued {
    Frame frame;
    Origin origin;
  };

  int findFromAir(const Frame &frame, PeerFilter from) const;

  Ring<Queued, CAPACITY> frames_;
  uint32_t dropped_ = 0;
};

}  // namespace wireless_can
