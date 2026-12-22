// The monitor's ring of received frames: written from the Wi-Fi task, read
// from the application's loop. Single producer, single consumer, no locks:
// the producer never waits, and when the ring is full it overwrites the
// oldest entry. The consumer notices what it missed and counts it.
//
// Storage comes from the caller (Amidala puts it in PSRAM). Each slot carries
// a stamp written around the entry, so the consumer can tell when the
// producer lapped it mid-read and throw that copy away (as SeqLock does).
#pragma once

#include <atomic>

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/receiver.h"

namespace wireless_can {

// Atomics on the ESP32s: the ESP32-C3 (RV32IMC) has no atomic
// instructions, and ESP-IDF builds the ESP32-S3 with
// -mdisable-hardware-atomics. On both, ESP-IDF implements std::atomic in
// software, each operation inside a critical section a few cycles long
// (interrupts off, and a cross-core spinlock on the S3), so ATOMIC_*_LOCK_FREE
// is 1, not 2. That still never makes the Wi-Fi task wait on the loop: the
// section is never held across this library's code, only around one load,
// store or exchange. Nothing here relies on hardware atomics.

class MonitorRing {
public:
  struct Slot {
    std::atomic<uint32_t> stamp;
    ReceivedFrame entry;
  };

  // The bytes storage needs for `entries` entries, alignment slack
  // included.
  static constexpr size_t bytesFor(size_t entries) {
    return entries * sizeof(Slot) + alignof(Slot) - 1;
  }

  // Uses `bytes` of `storage` (any alignment) for the largest power of two
  // of slots that fits, and returns that capacity, which may be 0 (then
  // every frame is dropped and counted). Not safe while either side runs.
  size_t init(void *storage, size_t bytes);
  size_t capacity() const { return mask_ + (slots_ != nullptr ? 1 : 0); }

  // Producer side.
  void push(const ReceivedFrame &e);

  // Consumer side. Copies up to `max` of the oldest entries into `out`, in
  // order, and returns how many.
  size_t read(ReceivedFrame *out, size_t max);
  // Entries overwritten before the consumer read them, since init(). Wraps.
  uint32_t dropped() const { return dropped_; }
  // Entries waiting, at most capacity(). A snapshot: the producer may add more.
  size_t pending() const;

private:
  friend struct MonitorRingTest;  // test/test_monitor_ring: crosses the index wrap

  Slot *slots_ = nullptr;
  uint32_t mask_ = 0;
  // Entries ever pushed (producer writes, consumer reads); wraps.
  std::atomic<uint32_t> head_{0};
  // Consumer only.
  uint32_t tail_ = 0;
  uint32_t dropped_ = 0;
};

}  // namespace wireless_can
