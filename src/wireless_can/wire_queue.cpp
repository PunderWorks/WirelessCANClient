#include "wireless_can/wire_queue.h"

namespace wireless_can {

void WireQueue::push(const Frame &frame, Origin origin) {
  if (frames_.full()) {
    // The least urgent queued frame; the newest of equals.
    size_t worst = 0;
    for (size_t i = 1; i < frames_.size(); i++) {
      if (frames_.at(i).frame.arbitrationKey() >= frames_.at(worst).frame.arbitrationKey()) {
        worst = i;
      }
    }
    dropped_++;
    if (frame.arbitrationKey() >= frames_.at(worst).frame.arbitrationKey()) {
      return;
    }
    frames_.remove(worst);
  }
  frames_.push(Queued{frame, origin});
}

int WireQueue::findFromAir(const Frame &frame, PeerFilter from) const {
  for (size_t i = 0; i < frames_.size(); i++) {
    const Queued &q = frames_.at(i);
    if (q.frame == frame && q.origin.fromAir(from)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

bool WireQueue::takeFromAir(const Frame &frame, PeerFilter from) {
  const int i = findFromAir(frame, from);
  return i >= 0 && frames_.remove(static_cast<size_t>(i));
}

bool WireQueue::hasFromAir(const Frame &frame, PeerFilter from) const {
  return findFromAir(frame, from) >= 0;
}

bool WireQueue::pop(Frame &frame, Origin &origin) {
  if (frames_.empty()) {
    return false;
  }
  // The most urgent; the oldest of equals.
  size_t best = 0;
  for (size_t i = 1; i < frames_.size(); i++) {
    if (frames_.at(i).frame.arbitrationKey() < frames_.at(best).frame.arbitrationKey()) {
      best = i;
    }
  }
  Queued q;
  frames_.remove(best, &q);
  frame = q.frame;
  origin = q.origin;
  return true;
}

}  // namespace wireless_can
