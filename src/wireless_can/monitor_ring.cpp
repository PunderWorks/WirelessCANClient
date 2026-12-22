#include "wireless_can/monitor_ring.h"

#include <new>

namespace wireless_can {

namespace {

// A slot's stamp while entry `i` is being written, and once it's written.
// Distinct for indexes less than 2^31 apart, far more than any capacity.
uint32_t writing(uint32_t i) { return 2 * i + 1; }
uint32_t written(uint32_t i) { return 2 * i + 2; }

}  // namespace

size_t MonitorRing::init(void *storage, size_t bytes) {
  slots_ = nullptr;
  mask_ = 0;
  head_.store(0, std::memory_order_relaxed);
  tail_ = 0;
  dropped_ = 0;
  if (storage == nullptr) {
    return 0;
  }
  const uintptr_t start = reinterpret_cast<uintptr_t>(storage);
  const uintptr_t aligned = (start + alignof(Slot) - 1) & ~(uintptr_t(alignof(Slot)) - 1);
  if (aligned - start >= bytes) {
    return 0;
  }
  size_t fits = (bytes - (aligned - start)) / sizeof(Slot);
  if (fits > (size_t(1) << 30)) {
    fits = size_t(1) << 30;
  }
  if (fits == 0) {
    return 0;
  }
  size_t cap = 1;
  while (cap * 2 <= fits) {
    cap *= 2;
  }
  slots_ = reinterpret_cast<Slot *>(aligned);
  for (size_t i = 0; i < cap; i++) {
    Slot *s = new (&slots_[i]) Slot;
    s->stamp.store(1, std::memory_order_relaxed);  // odd: never matches written()
  }
  mask_ = static_cast<uint32_t>(cap - 1);
  return cap;
}

void MonitorRing::push(const ReceivedFrame &e) {
  const uint32_t w = head_.load(std::memory_order_relaxed);
  if (slots_ != nullptr) {
    Slot &s = slots_[w & mask_];
    s.stamp.store(writing(w), std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    s.entry = e;
    s.stamp.store(written(w), std::memory_order_release);
  }
  head_.store(w + 1, std::memory_order_release);
}

size_t MonitorRing::read(ReceivedFrame *out, size_t max) {
  const uint32_t cap = static_cast<uint32_t>(capacity());
  size_t n = 0;
  while (n < max) {
    const uint32_t head = head_.load(std::memory_order_acquire);
    if (tail_ == head) {
      break;
    }
    if (head - tail_ > cap) {
      // Lapped: everything older than the last `cap` entries is gone.
      dropped_ += head - tail_ - cap;
      tail_ = head - cap;
      continue;
    }
    const Slot &s = slots_[tail_ & mask_];
    const uint32_t s1 = s.stamp.load(std::memory_order_acquire);
    if (s1 == written(tail_)) {
      ReceivedFrame copy = s.entry;
      std::atomic_thread_fence(std::memory_order_acquire);
      if (s.stamp.load(std::memory_order_relaxed) == s1) {
        out[n++] = copy;
        tail_++;
        continue;
      }
    }
    // The producer overwrote it, or is overwriting it, with a newer entry.
    dropped_++;
    tail_++;
  }
  return n;
}

size_t MonitorRing::pending() const {
  const uint32_t waiting = head_.load(std::memory_order_acquire) - tail_;
  const uint32_t cap = static_cast<uint32_t>(capacity());
  return waiting > cap ? cap : waiting;
}

}  // namespace wireless_can
