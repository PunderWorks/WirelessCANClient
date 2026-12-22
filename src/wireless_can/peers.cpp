#include "wireless_can/peers.h"

#include <string.h>

namespace wireless_can {

bool operator==(const Mac &a, const Mac &b) { return memcmp(a.b, b.b, sizeof a.b) == 0; }

bool isUnicast(const Mac &m) { return (m.b[0] & 1) == 0 && m != Mac(); }

bool Peer::isOnline(uint64_t nowUs) const {
  return hasHello && (nowUs < lastHelloUs_ || nowUs - lastHelloUs_ < OFFLINE_US);
}

uint16_t Peer::lastHeardMs(uint64_t nowUs) const {
  if (!heard_) {
    return UINT16_MAX;
  }
  const uint64_t ms = nowUs > lastPacketUs_ ? (nowUs - lastPacketUs_) / 1000 : 0;
  return ms > UINT16_MAX ? UINT16_MAX : static_cast<uint16_t>(ms);
}

PeerListError PeerTable::set(const Mac *macs, size_t count) {
  if (count > MAX_PEERS) {
    return PeerListError::TooMany;
  }
  for (size_t i = 0; i < count; i++) {
    if (!isUnicast(macs[i])) {
      return PeerListError::NotUnicast;
    }
    for (size_t j = 0; j < i; j++) {
      if (macs[j] == macs[i]) {
        return PeerListError::Duplicate;
      }
    }
  }
  for (size_t i = 0; i < MAX_PEERS; i++) {
    peers_[i] = Peer();
    if (i < count) {
      peers_[i].mac = macs[i];
    }
  }
  count_ = count;
  return PeerListError::None;
}

int PeerTable::find(const Mac &mac) const {
  for (size_t i = 0; i < count_; i++) {
    if (peers_[i].mac == mac) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

size_t PeerTable::onlineCount(uint64_t nowUs) const {
  size_t n = 0;
  for (size_t i = 0; i < count_; i++) {
    if (peers_[i].isOnline(nowUs)) {
      n++;
    }
  }
  return n;
}

Verdict PeerTable::onPacket(size_t index, const Header &header, int8_t rssiDbm, uint64_t nowUs) {
  if (index >= count_) {
    Verdict dup;
    dup.kind = Verdict::Kind::Duplicate;
    return dup;
  }
  Peer &p = peers_[index];
  if (p.heard_ && nowUs >= p.lastPacketUs_ && nowUs - p.lastPacketUs_ >= OFFLINE_US) {
    p.seq_.reset();
  }
  p.heard_ = true;
  p.lastPacketUs_ = nowUs;
  p.rssiDbm = rssiDbm;
  const Verdict v = p.seq_.check(header.bootId, header.seq);
  switch (v.kind) {
    case Verdict::Kind::Duplicate:
      p.stats.packetsDuplicate++;
      break;
    case Verdict::Kind::InOrder:
      p.stats.packetsLost += v.lost;
      p.stats.packetsRx++;
      break;
    case Verdict::Kind::Fresh:
      p.stats.packetsRx++;
      break;
  }
  return v;
}

void PeerTable::onHello(size_t index, const Hello &hello, uint64_t nowUs) {
  if (index >= count_) {
    return;
  }
  Peer &p = peers_[index];
  p.hasHello = true;
  p.role = hello.role;
  p.nodeId = hello.nodeId;
  p.lastHelloUs_ = nowUs;
}

void PeerTable::onRejected(size_t index) {
  if (index < count_) {
    peers_[index].stats.packetsRejected++;
  }
}

void PeerTable::onForeign(size_t index) {
  if (index < count_) {
    peers_[index].stats.packetsForeign++;
  }
}

}  // namespace wireless_can
