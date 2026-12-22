#include "wireless_can/announcer.h"

namespace wireless_can {

void Announcer::begin(const AnnouncerConfig &config, uint64_t nowUs) {
  config_ = config;
  startedUs_ = nowUs;
  lastHelloUs_ = 0;
  sentHello_ = false;
  soon_ = false;
  seq_ = 0;
}

void Announcer::setNetworkId(uint32_t networkId) {
  config_.networkId = networkId;
  soon_ = true;
}

bool Announcer::due(uint64_t nowUs) const {
  return soon_ || !sentHello_ || (nowUs >= lastHelloUs_ && nowUs - lastHelloUs_ >= HELLO_INTERVAL_US);
}

uint64_t Announcer::nextDueUs() const {
  if (soon_ || !sentHello_) {
    return 0;
  }
  return lastHelloUs_ + HELLO_INTERVAL_US;
}

size_t Announcer::poll(uint64_t nowUs, uint8_t (&out)[MAX_PAYLOAD]) {
  if (!due(nowUs)) {
    return 0;
  }
  sentHello_ = true;
  soon_ = false;
  lastHelloUs_ = nowUs;
  Hello h;
  h.role = config_.role;
  h.nodeId = config_.nodeId;
  h.uptimeS = nowUs > startedUs_ ? static_cast<uint32_t>((nowUs - startedUs_) / 1000000) : 0;
  h.swMajor = config_.swMajor;
  h.swMinor = config_.swMinor;
  h.maxPayload = MAX_PAYLOAD;
  return encodeHello(nextHeader(Kind::Hello, nowUs), h, out);
}

Header Announcer::nextHeader(Kind kind, uint64_t timeUs) {
  Header h;
  h.kind = kind;
  h.networkId = config_.networkId;
  h.bootId = config_.bootId;
  h.seq = seq_++;
  h.timeUs = static_cast<uint32_t>(timeUs);
  return h;
}

}  // namespace wireless_can
