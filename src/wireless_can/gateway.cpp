#include "wireless_can/gateway.h"

namespace wireless_can {

StationConfig Gateway::asGateway(StationConfig c) {
  c.role = Role::Gateway;
  return c;
}

Gateway::Gateway(const StationConfig &config, uint64_t nowUs)
    : station_(asGateway(config), nowUs, this) {}

bool Gateway::onWireFrame(const Frame &frame, uint64_t nowUs) {
  if (putOnWire_.take(frame, nowUs, PeerFilter::any()) ||
      wire_.takeFromAir(frame, PeerFilter::any())) {
    loopSuspect_++;
    return false;
  }
  station_.queueForAir(frame, nowUs);
  return true;
}

void Gateway::sendOwn(const Frame &frame, uint64_t nowUs) {
  wire_.push(frame, Origin::ownNode());
  station_.queueForAir(frame, nowUs);
}

void Gateway::onAirPacket(const Mac &mac, const uint8_t *payload, size_t len, int8_t rssiDbm,
                          uint64_t nowUs, GatewaySink *sink) {
  sink_ = sink;
  station_.onAirPacket(mac, payload, len, rssiDbm, nowUs);
  sink_ = nullptr;
}

void Gateway::onAirFrame(const ReceivedFrame &rf) {
  if (sink_ != nullptr) {
    sink_->onAirFrame(rf);
  }
  const PeerFilter other = PeerFilter::except(rf.peerIndex);
  if (sentToAir_.take(rf.frame, rf.rxUs, PeerFilter::any()) ||
      putOnWire_.take(rf.frame, rf.rxUs, other) || wire_.hasFromAir(rf.frame, other)) {
    loopSuspect_++;
    return;
  }
  wire_.push(rf.frame, Origin::air(rf.peerIndex));
  if (sink_ != nullptr) {
    sink_->onNodeFrame(rf);
  }
}

void Gateway::onSentToAir(const Frame *frames, size_t count, uint64_t nowUs) {
  for (size_t i = 0; i < count; i++) {
    sentToAir_.record(frames[i], 0, nowUs);
  }
}

bool Gateway::nextWireFrame(uint64_t nowUs, Frame &out) {
  Origin origin;
  if (!wire_.pop(out, origin)) {
    return false;
  }
  if (!origin.own) {
    putOnWire_.record(out, origin.peer, nowUs);
  }
  return true;
}

GatewayStats Gateway::stats() const {
  GatewayStats s;
  s.air = station_.stats();
  s.wireTxDropped = wire_.dropped();
  s.loopSuspect = loopSuspect_;
  return s;
}

}  // namespace wireless_can
