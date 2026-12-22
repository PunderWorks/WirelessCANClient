// A fixed-capacity FIFO with removal by index, for the forwarding queues. No
// heap. The same as WirelessCAN's src/core/src/ring.rs. Single-threaded.
#pragma once

#include <stddef.h>

namespace wireless_can {

template <typename T, size_t N>
class Ring {
  static_assert(N > 0, "a Ring needs room");

public:
  size_t size() const { return len_; }
  bool empty() const { return len_ == 0; }
  bool full() const { return len_ == N; }
  static constexpr size_t capacity() { return N; }

  // Appends `item`; false if the ring is full.
  bool push(const T &item) {
    if (full()) {
      return false;
    }
    items_[(head_ + len_) % N] = item;
    len_++;
    return true;
  }

  // The `i`th oldest item, for i < size().
  const T &at(size_t i) const { return items_[(head_ + i) % N]; }
  T &at(size_t i) { return items_[(head_ + i) % N]; }

  // Removes the `i`th oldest item into `out` (which may be null), keeping
  // the order of the rest. False if i is out of range.
  bool remove(size_t i, T *out = nullptr) {
    if (i >= len_) {
      return false;
    }
    if (out != nullptr) {
      *out = at(i);
    }
    if (i == 0) {
      head_ = (head_ + 1) % N;
    } else {
      for (size_t j = i; j + 1 < len_; j++) {
        at(j) = at(j + 1);
      }
    }
    len_--;
    return true;
  }

  bool pop(T *out = nullptr) { return remove(0, out); }

  void clear() {
    head_ = 0;
    len_ = 0;
  }

private:
  T items_[N] = {};
  size_t head_ = 0;
  size_t len_ = 0;
};

}  // namespace wireless_can
