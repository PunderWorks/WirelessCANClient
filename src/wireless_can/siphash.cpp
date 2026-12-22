#include "wireless_can/siphash.h"

namespace wireless_can {

namespace {

uint64_t rotl(uint64_t x, unsigned b) { return (x << b) | (x >> (64 - b)); }

uint64_t le64(const uint8_t *p) {
  uint64_t v = 0;
  for (unsigned i = 0; i < 8; i++) {
    v |= static_cast<uint64_t>(p[i]) << (8 * i);
  }
  return v;
}

void sipRound(uint64_t &v0, uint64_t &v1, uint64_t &v2, uint64_t &v3) {
  v0 += v1;
  v1 = rotl(v1, 13);
  v1 ^= v0;
  v0 = rotl(v0, 32);
  v2 += v3;
  v3 = rotl(v3, 16);
  v3 ^= v2;
  v0 += v3;
  v3 = rotl(v3, 21);
  v3 ^= v0;
  v2 += v1;
  v1 = rotl(v1, 17);
  v1 ^= v2;
  v2 = rotl(v2, 32);
}

}  // namespace

SipHash24::SipHash24(const uint8_t (&key)[SIPHASH_KEY_LEN]) {
  const uint64_t k0 = le64(key);
  const uint64_t k1 = le64(key + 8);
  v0_ = k0 ^ 0x736f6d6570736575ULL;  // "somepseu"
  v1_ = k1 ^ 0x646f72616e646f6dULL;  // "dorandom"
  v2_ = k0 ^ 0x6c7967656e657261ULL;  // "lygenera"
  v3_ = k1 ^ 0x7465646279746573ULL;  // "tedbytes"
}

void SipHash24::compress(uint64_t m) {
  v3_ ^= m;
  sipRound(v0_, v1_, v2_, v3_);
  sipRound(v0_, v1_, v2_, v3_);
  v0_ ^= m;
}

void SipHash24::update(const uint8_t *data, size_t len) {
  total_ += len;
  while (len > 0) {
    if (tailLen_ == 0 && len >= 8) {
      compress(le64(data));
      data += 8;
      len -= 8;
      continue;
    }
    tail_[tailLen_++] = *data++;
    len--;
    if (tailLen_ == 8) {
      compress(le64(tail_));
      tailLen_ = 0;
    }
  }
}

void SipHash24::updateU32(uint32_t v) {
  const uint8_t b[4] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8),
                        static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 24)};
  update(b, sizeof b);
}

uint64_t SipHash24::finish() {
  // The last block: the leftover bytes, then the length mod 256 in the top
  // byte.
  uint64_t b = static_cast<uint64_t>(total_ & 0xFF) << 56;
  for (size_t i = 0; i < tailLen_; i++) {
    b |= static_cast<uint64_t>(tail_[i]) << (8 * i);
  }
  compress(b);
  v2_ ^= 0xFF;
  for (unsigned i = 0; i < 4; i++) {
    sipRound(v0_, v1_, v2_, v3_);
  }
  return v0_ ^ v1_ ^ v2_ ^ v3_;
}

uint64_t SipHash24::hash(const uint8_t (&key)[SIPHASH_KEY_LEN], const uint8_t *data, size_t len) {
  SipHash24 h(key);
  h.update(data, len);
  return h.finish();
}

}  // namespace wireless_can
