// Frames waiting to go over the air, and when to send them (WirelessCAN
// docs/firmware.md, "Delivery"; src/core/src/air_queue.rs). Frames leave in
// the order they arrived. A packet is due when the next frame wouldn't fit,
// when the oldest frame has waited the batching window, or at once when an
// urgent frame (DroneCAN priority 8 or more urgent) is queued.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/frame.h"
#include "wireless_can/ring.h"

namespace wireless_can {

class AirQueue {
public:
  // About four full packets.
  static constexpr size_t CAPACITY = 72;
  // Frames of this DroneCAN priority or more urgent (lower) go out at once.
  static constexpr int URGENT_PRIORITY = 8;
  // The most frames one packet can take (all with no data: 5 bytes each).
  static constexpr size_t maxFramesFor(size_t room) { return room / 5; }

  // `room`: the bytes of frame records one packet holds (the protocol's
  // FRAMES room). `batchUs`: the batching window.
  AirQueue(size_t room, uint32_t batchUs) : room_(room), batchUs_(batchUs) {}

  size_t size() const { return frames_.size(); }
  bool empty() const { return frames_.empty(); }
  // Frames dropped because the queue was full. Wraps.
  uint32_t dropped() const { return dropped_; }

  // Queues `frame`. When full, the least urgent frame (by CAN arbitration)
  // is dropped, which may be `frame` itself.
  void push(const Frame &frame, uint64_t nowUs);
  // A packet should be sent now.
  bool isDue(uint64_t nowUs) const;
  // When the next packet becomes due (0 means now); false if nothing is
  // queued.
  bool deadline(uint64_t &out) const;
  // Moves the oldest frames that fit one packet into `out` (room for
  // maxFramesFor(room) frames). Returns how many, and sets `firstUs` to when
  // the first of them was queued.
  size_t takePacket(Frame *out, uint64_t &firstUs);
  // Drops everything queued (no peer to send to). Returns how many went.
  size_t clear();

private:
  struct Queued {
    Frame frame;
    uint64_t atUs;
  };

  void forget(const Frame &f);

  Ring<Queued, CAPACITY> frames_;
  size_t room_;
  uint32_t batchUs_;
  // The record bytes of every queued frame, and how many are urgent.
  size_t bytes_ = 0;
  size_t urgent_ = 0;
  uint32_t dropped_ = 0;
};

}  // namespace wireless_can
