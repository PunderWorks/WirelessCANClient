#include "wireless_can/sequence.h"

namespace wireless_can {

Verdict SequenceTracker::check(uint32_t bootId, uint32_t seq) {
  const Verdict v = peek(bootId, seq);
  if (v.kind == Verdict::Kind::Fresh && hasCurrent_) {
    retired_[nextRetired_] = bootId_;
    nextRetired_ = (nextRetired_ + 1) % RETIRED_BOOTS;
    if (retiredCount_ < RETIRED_BOOTS) {
      retiredCount_++;
    }
  }
  if (v.accepted()) {
    hasCurrent_ = true;
    bootId_ = bootId;
    seq_ = seq;
  }
  return v;
}

Verdict SequenceTracker::peek(uint32_t bootId, uint32_t seq) const {
  Verdict v;
  if (hasCurrent_ && bootId_ == bootId) {
    if (seq > seq_) {
      v.kind = Verdict::Kind::InOrder;
      v.lost = seq - seq_ - 1;
    } else {
      v.kind = Verdict::Kind::Duplicate;
    }
  } else if (isRetired(bootId)) {
    v.kind = Verdict::Kind::Retired;
  }
  return v;
}

bool SequenceTracker::isRetired(uint32_t bootId) const {
  for (size_t i = 0; i < retiredCount_; i++) {
    if (retired_[i] == bootId) {
      return true;
    }
  }
  return false;
}

bool SequenceTracker::boot(uint32_t &out) const {
  if (!hasCurrent_) {
    return false;
  }
  out = bootId_;
  return true;
}

}  // namespace wireless_can
