#include "wireless_can/sequence.h"

namespace wireless_can {

Verdict SequenceTracker::check(uint16_t bootId, uint16_t seq) {
  Verdict v;
  if (known_ && bootId_ == bootId) {
    const uint16_t ahead = static_cast<uint16_t>(seq - seq_);
    if (ahead == 0 || ahead >= 0x8000) {
      v.kind = Verdict::Kind::Duplicate;
      return v;
    }
    v.kind = Verdict::Kind::InOrder;
    v.lost = static_cast<uint16_t>(ahead - 1);
  }
  known_ = true;
  bootId_ = bootId;
  seq_ = seq;
  return v;
}

}  // namespace wireless_can
