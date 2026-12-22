// Per-sender sequence tracking: finds lost, repeated and out-of-order
// packets, and restarts. The same rules as WirelessCAN's
// src/core/src/sequence.rs.
#pragma once

#include <stdint.h>

namespace wireless_can {

// What a packet's sequence number says about it.
struct Verdict {
  enum class Kind : uint8_t {
    // The first packet heard from this sender, or the first since it
    // restarted (a new boot ID) or since tracking was reset. Accept it.
    Fresh,
    // Newer than the last; `lost` packets were skipped. Accept it.
    InOrder,
    // The same as, or older than, the last accepted packet. Drop it.
    Duplicate,
  };

  Kind kind = Kind::Fresh;
  // InOrder only.
  uint16_t lost = 0;

  bool accepted() const { return kind != Kind::Duplicate; }
};

// The last accepted (boot ID, sequence number) of one sender.
class SequenceTracker {
public:
  // Classifies a packet and, unless it's a duplicate, makes it the last
  // accepted one.
  //
  // Sequence numbers wrap: a packet counts as newer when it is less than half
  // the number space (32,768) ahead of the last. The caller resets the
  // tracker when a sender has been silent long enough for that to be
  // ambiguous.
  Verdict check(uint16_t bootId, uint16_t seq);
  void reset() { known_ = false; }

private:
  bool known_ = false;
  uint16_t bootId_ = 0;
  uint16_t seq_ = 0;
};

}  // namespace wireless_can
