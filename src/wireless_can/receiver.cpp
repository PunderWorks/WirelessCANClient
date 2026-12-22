#include "wireless_can/receiver.h"

namespace wireless_can {

PeerListError Receiver::configure(uint32_t networkId, const Mac *peers, size_t count) {
  const PeerListError err = peers_.set(peers, count);
  if (err != PeerListError::None) {
    return err;
  }
  networkId_ = networkId;
  totals_ = ReceiveTotals();
  return PeerListError::None;
}

Receiver::Result Receiver::reject(int peer) {
  totals_.packetsRejected++;
  if (peer >= 0) {
    peers_.onRejected(static_cast<size_t>(peer));
  }
  return Result::Rejected;
}

Receiver::Result Receiver::onPacket(const Mac &from, const uint8_t *data, size_t len,
                                    int8_t rssiDbm, uint64_t nowUs, FrameSink *sink) {
  const int peer = peers_.find(from);
  Packet p;
  const DecodeError err = decode(data, len, p);
  if (err == DecodeError::Foreign) {
    totals_.packetsForeign++;
    if (peer >= 0) {
      peers_.onForeign(static_cast<size_t>(peer));
    }
    return Result::Foreign;
  }
  if (err != DecodeError::None || p.header.networkId != networkId_ || peer < 0) {
    return reject(peer);
  }

  const size_t index = static_cast<size_t>(peer);
  const Verdict v = peers_.onPacket(index, p.header, rssiDbm, nowUs);
  if (!v.accepted()) {
    totals_.packetsDuplicate++;
    return Result::Duplicate;
  }
  totals_.packetsRx++;

  if (p.header.kind == Kind::Hello) {
    peers_.onHello(index, p.hello, nowUs);
  } else {
    ReceivedFrame rf;
    rf.rxUs = nowUs;
    rf.senderTimeUs = p.header.timeUs;
    rf.seq = p.header.seq;
    rf.rssiDbm = rssiDbm;
    rf.peerIndex = static_cast<uint8_t>(index);
    rf.peerNodeId = peers_.at(index).nodeId;
    rf.peer = from;
    FrameReader r(p);
    while (r.next(rf.frame)) {
      totals_.framesRx++;
      if (sink != nullptr) {
        sink->onFrame(rf);
      }
    }
  }
  return v.kind == Verdict::Kind::Fresh ? Result::AcceptedFresh : Result::Accepted;
}

}  // namespace wireless_can
