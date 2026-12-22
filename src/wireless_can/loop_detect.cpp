#include "wireless_can/loop_detect.h"

namespace wireless_can {

void History::record(const Frame &frame, uint8_t peer, uint64_t nowUs) {
  Entry &e = entries_[next_];
  e.used = true;
  e.peer = peer;
  e.atUs = nowUs;
  e.frame = frame;
  next_ = (next_ + 1) % SIZE;
}

bool History::take(const Frame &frame, uint64_t nowUs, PeerFilter from) {
  for (Entry &e : entries_) {
    if (!e.used) {
      continue;
    }
    // As Rust's saturating_sub: a clock that went backwards hasn't expired it.
    if (nowUs > e.atUs && nowUs - e.atUs >= WINDOW_US) {
      e.used = false;
    } else if (e.frame == frame && from.accepts(e.peer)) {
      e.used = false;
      return true;
    }
  }
  return false;
}

}  // namespace wireless_can
