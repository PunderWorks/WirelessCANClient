// A ring between two threads: one producer, one consumer, in caller storage
// (Amidala puts it in PSRAM). The producer never waits. It uses one of two
// pushes, never both on one ring:
// - push() overwrites the oldest entry when the ring is full. The consumer
//   notices what it missed and counts it (dropped()). For streams where the
//   newest matter most: the monitor, frames for the application's node.
// - tryPush() refuses an entry when the ring is full, and counts it
//   (refused()). For a sender that can offer it again: CanBus::send().
//
// Each slot carries a stamp written around the entry, so the consumer can
// tell when the producer lapped it mid-read and throw that copy away (as
// SeqLock does). T must be trivially copyable.
//
// Atomics on the ESP32s: the ESP32-C3 (RV32IMC) has no atomic instructions,
// and ESP-IDF builds the ESP32-S3 with -mdisable-hardware-atomics. On both,
// ESP-IDF implements std::atomic in software, each operation inside a
// critical section a few cycles long (interrupts off, and a cross-core
// spinlock on the S3), so ATOMIC_*_LOCK_FREE is 1, not 2. That still never
// makes one side wait on the other's work: the section is held only around
// one load, store or exchange, never across this library's code.
#pragma once

#include <atomic>
#include <new>
#include <type_traits>

#include <stddef.h>
#include <stdint.h>

namespace wireless_can {

template <typename T>
class SpscRing {
  static_assert(std::is_trivially_copyable<T>::value, "SpscRing needs a trivially copyable T");

public:
  struct Slot {
    std::atomic<uint32_t> stamp;
    T entry;
  };

  // The bytes storage needs for `entries` entries, alignment slack included.
  static constexpr size_t bytesFor(size_t entries) {
    return entries * sizeof(Slot) + alignof(Slot) - 1;
  }

  // Uses `bytes` of `storage` (any alignment) for the largest power of two of
  // slots that fits, and returns that capacity, which may be 0 (then every
  // entry is dropped or refused, and counted). Not safe while either side
  // runs.
  size_t init(void *storage, size_t bytes);
  size_t capacity() const { return slots_ != nullptr ? mask_ + 1 : 0; }

  // Producer side.
  void push(const T &e);
  bool tryPush(const T &e);
  // Entries tryPush() refused because the ring was full. Wraps. Readable
  // from either side.
  uint32_t refused() const { return refused_.load(std::memory_order_relaxed); }

  // Consumer side. Copies up to `max` of the oldest entries into `out`, in
  // order, and returns how many.
  size_t read(T *out, size_t max);
  // Entries push() overwrote before the consumer read them. Wraps.
  uint32_t dropped() const { return dropped_; }
  // Entries waiting, at most capacity(). A snapshot.
  size_t pending() const;

private:
  friend struct SpscRingTest;  // test/test_spsc_ring: crosses the index wrap

  // A slot's stamp while entry `i` is being written, and once it's written.
  // Distinct for indexes less than 2^31 apart, far more than any capacity.
  static uint32_t writing(uint32_t i) { return 2 * i + 1; }
  static uint32_t written(uint32_t i) { return 2 * i + 2; }

  void write(uint32_t w, const T &e);

  Slot *slots_ = nullptr;
  uint32_t mask_ = 0;
  // Entries ever pushed (producer writes) and read (consumer writes); wrap.
  std::atomic<uint32_t> head_{0};
  std::atomic<uint32_t> tail_{0};
  std::atomic<uint32_t> refused_{0};
  // Consumer only.
  uint32_t dropped_ = 0;
};

template <typename T>
size_t SpscRing<T>::init(void *storage, size_t bytes) {
  slots_ = nullptr;
  mask_ = 0;
  head_.store(0, std::memory_order_relaxed);
  tail_.store(0, std::memory_order_relaxed);
  refused_.store(0, std::memory_order_relaxed);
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

template <typename T>
void SpscRing<T>::write(uint32_t w, const T &e) {
  if (slots_ != nullptr) {
    Slot &s = slots_[w & mask_];
    s.stamp.store(writing(w), std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    s.entry = e;
    s.stamp.store(written(w), std::memory_order_release);
  }
  head_.store(w + 1, std::memory_order_release);
}

template <typename T>
void SpscRing<T>::push(const T &e) {
  write(head_.load(std::memory_order_relaxed), e);
}

template <typename T>
bool SpscRing<T>::tryPush(const T &e) {
  const uint32_t w = head_.load(std::memory_order_relaxed);
  if (w - tail_.load(std::memory_order_acquire) >= capacity()) {
    refused_.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  write(w, e);
  return true;
}

template <typename T>
size_t SpscRing<T>::read(T *out, size_t max) {
  const uint32_t cap = static_cast<uint32_t>(capacity());
  uint32_t tail = tail_.load(std::memory_order_relaxed);
  size_t n = 0;
  while (n < max) {
    const uint32_t head = head_.load(std::memory_order_acquire);
    if (tail == head) {
      break;
    }
    if (head - tail > cap) {
      // Lapped: everything older than the last `cap` entries is gone.
      dropped_ += head - tail - cap;
      tail = head - cap;
      continue;
    }
    const Slot &s = slots_[tail & mask_];
    const uint32_t s1 = s.stamp.load(std::memory_order_acquire);
    if (s1 == written(tail)) {
      T copy = s.entry;
      std::atomic_thread_fence(std::memory_order_acquire);
      if (s.stamp.load(std::memory_order_relaxed) == s1) {
        out[n++] = copy;
        tail++;
        continue;
      }
    }
    // The producer overwrote it, or is overwriting it, with a newer entry.
    dropped_++;
    tail++;
  }
  // Release: a slot's last read happens before tryPush() may reuse it.
  tail_.store(tail, std::memory_order_release);
  return n;
}

template <typename T>
size_t SpscRing<T>::pending() const {
  const uint32_t waiting =
      head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_relaxed);
  const uint32_t cap = static_cast<uint32_t>(capacity());
  return waiting > cap ? cap : waiting;
}

}  // namespace wireless_can
