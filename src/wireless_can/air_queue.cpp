#include "wireless_can/air_queue.h"

#include "wireless_can/protocol.h"

namespace wireless_can {

namespace {

bool isUrgent(const Frame &f) {
  const int p = f.dronecanPriority();
  return p >= 0 && p <= AirQueue::URGENT_PRIORITY;
}

}  // namespace

void AirQueue::push(const Frame &frame, uint64_t nowUs) {
  if (frames_.full()) {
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
    Queued gone;
    frames_.remove(worst, &gone);
    forget(gone.frame);
  }
  bytes_ += recordLen(frame);
  urgent_ += isUrgent(frame) ? 1 : 0;
  frames_.push(Queued{frame, nowUs});
}

void AirQueue::forget(const Frame &f) {
  bytes_ -= recordLen(f);
  urgent_ -= isUrgent(f) ? 1 : 0;
}

bool AirQueue::deadline(uint64_t &out) const {
  if (frames_.empty()) {
    return false;
  }
  if (urgent_ > 0 || bytes_ + MAX_RECORD_LEN > room_) {
    out = 0;
  } else {
    out = frames_.at(0).atUs + batchUs_;
  }
  return true;
}

bool AirQueue::isDue(uint64_t nowUs) const {
  uint64_t d;
  return deadline(d) && nowUs >= d;
}

size_t AirQueue::takePacket(Frame *out, uint64_t &firstUs) {
  firstUs = frames_.empty() ? 0 : frames_.at(0).atUs;
  size_t room = room_;
  size_t n = 0;
  while (!frames_.empty()) {
    const size_t len = recordLen(frames_.at(0).frame);
    if (len > room) {
      break;
    }
    Queued q;
    frames_.pop(&q);
    forget(q.frame);
    room -= len;
    out[n++] = q.frame;
  }
  return n;
}

size_t AirQueue::clear() {
  const size_t n = frames_.size();
  frames_.clear();
  bytes_ = 0;
  urgent_ = 0;
  return n;
}

}  // namespace wireless_can
