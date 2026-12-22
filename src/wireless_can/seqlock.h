// A value one writer updates and other threads read without blocking it: a
// sequence lock. The writer never waits; a reader retries if a write ran
// while it copied.
//
// T must be trivially copyable. A reader's copy may race a write; the
// sequence check throws such a copy away. This is the usual seqlock
// compromise (the C++ memory model calls the racing copy a data race), the
// same one the Linux kernel makes.
#pragma once

#include <atomic>
#include <type_traits>

#include <stdint.h>

namespace wireless_can {

template <typename T>
class SeqLock {
  static_assert(std::is_trivially_copyable<T>::value, "SeqLock needs a trivially copyable T");

public:
  // One writer at a time (the caller ensures it).
  void write(const T &v) {
    const uint32_t s = seq_.load(std::memory_order_relaxed);
    seq_.store(s + 1, std::memory_order_relaxed);  // odd: writing
    std::atomic_thread_fence(std::memory_order_release);
    value_ = v;
    seq_.store(s + 2, std::memory_order_release);
  }

  // Copies the value into `out`, retrying up to `tries` times while writes
  // keep interrupting. False (and `out` unspecified) if none succeeded.
  bool read(T &out, unsigned tries = 64) const {
    for (unsigned i = 0; i < tries; i++) {
      const uint32_t s1 = seq_.load(std::memory_order_acquire);
      if (s1 & 1) {
        continue;
      }
      out = value_;
      std::atomic_thread_fence(std::memory_order_acquire);
      if (seq_.load(std::memory_order_relaxed) == s1) {
        return true;
      }
    }
    return false;
  }

private:
  std::atomic<uint32_t> seq_{0};
  T value_{};
};

}  // namespace wireless_can
