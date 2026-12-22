// Per-sender sequence tracking (WirelessCAN docs/firmware.md, "Sequence
// rules"): finds lost and repeated packets, follows the sender's restarts,
// and refuses its retired boots. The same rules as WirelessCAN's
// src/core/src/sequence.rs.
//
// A sender numbers the unicasts it sends each receiver, and 32 bits don't
// wrap, so tracking never resets within a boot: a packet from the current
// boot must be ahead of the last.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace wireless_can {

// How many of a sender's earlier boots are remembered and refused.
constexpr size_t RETIRED_BOOTS = 4;

// What a packet's boot ID and sequence number say about it.
struct Verdict {
  enum class Kind : uint8_t {
    // The first packet of a boot not seen before. Accept it.
    Fresh,
    // Ahead of the last packet from the current boot; `lost` packets were
    // skipped. Accept it.
    InOrder,
    // The same as, or older than, the last accepted packet from the current
    // boot. Drop it.
    Duplicate,
    // From one of the sender's earlier boots: a replay. Drop it.
    Retired,
  };

  Kind kind = Kind::Fresh;
  // InOrder only.
  uint32_t lost = 0;

  bool accepted() const { return kind == Kind::Fresh || kind == Kind::InOrder; }
};

// One sender's current boot and last accepted sequence number, and its
// retired boots.
class SequenceTracker {
public:
  // Classifies a tracked packet (a FRAMES or HELLO) and, if it's accepted,
  // makes it the last one. A new boot retires the current one.
  Verdict check(uint32_t bootId, uint32_t seq);
  // What check() would say, changing nothing.
  Verdict peek(uint32_t bootId, uint32_t seq) const;
  bool isRetired(uint32_t bootId) const;
  // The boot being tracked: false if none yet.
  bool boot(uint32_t &out) const;

private:
  bool hasCurrent_ = false;
  uint32_t bootId_ = 0;
  uint32_t seq_ = 0;
  uint32_t retired_[RETIRED_BOOTS] = {0};
  size_t retiredCount_ = 0;
  size_t nextRetired_ = 0;
};

}  // namespace wireless_can
