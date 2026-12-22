// SipHash-2-4 (Aumasson and Bernstein, 2012): a keyed MAC for short
// messages, with a 128-bit key and a 64-bit result. Wire protocol v2 tags
// every packet with it (WirelessCAN docs/firmware.md, "Authentication"): the
// tag is SipHash-2-4(key, binding u32 LE || packet up to the tag), sent as the
// 64-bit result little-endian.
//
// The input can arrive in pieces (update() as often as needed), so the
// binding and the packet don't need copying into one buffer.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace wireless_can {

constexpr size_t SIPHASH_KEY_LEN = 16;

class SipHash24 {
public:
  // The key's 16 bytes, k0 then k1, each little-endian, as in the paper.
  explicit SipHash24(const uint8_t (&key)[SIPHASH_KEY_LEN]);

  // Adds `len` bytes (any length, including 0).
  void update(const uint8_t *data, size_t len);
  // Adds a u32, little-endian (the binding).
  void updateU32(uint32_t v);
  // The result for everything added so far. The hasher can't be used after.
  uint64_t finish();

  // The whole computation for one buffer.
  static uint64_t hash(const uint8_t (&key)[SIPHASH_KEY_LEN], const uint8_t *data, size_t len);

private:
  void compress(uint64_t m);

  uint64_t v0_, v1_, v2_, v3_;
  // Bytes not yet compressed (fewer than 8), and the total length.
  uint8_t tail_[8];
  size_t tailLen_ = 0;
  uint64_t total_ = 0;
};

}  // namespace wireless_can
