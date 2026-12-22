#include "wireless_can/peers.h"

#include <string.h>

namespace wireless_can {

namespace {

uint64_t since(uint64_t nowUs, uint64_t thenUs) { return nowUs > thenUs ? nowUs - thenUs : 0; }

}  // namespace

bool operator==(const Mac &a, const Mac &b) { return memcmp(a.b, b.b, sizeof a.b) == 0; }

bool Peer::isOnline(uint64_t nowUs) const {
  return hasHello_ && since(nowUs, lastHelloUs_) < OFFLINE_US;
}

uint16_t Peer::lastHeardMs(uint64_t nowUs) const {
  if (!heard_) {
    return UINT16_MAX;
  }
  const uint64_t ms = since(nowUs, lastPacketUs_) / 1000;
  return ms > UINT16_MAX ? UINT16_MAX : static_cast<uint16_t>(ms);
}

uint64_t Peer::offlineFor(uint64_t nowUs) const {
  return since(nowUs, hasHello_ ? lastHelloUs_ : addedUs_);
}

void Peer::heard(int8_t rssi, uint64_t nowUs) {
  heard_ = true;
  lastPacketUs_ = nowUs;
  rssiDbm = rssi;
}

void Peer::bind(uint32_t boot) {
  if (bootId != boot) {
    bootId = boot;
    helloNow_ = true;
  }
}

const Peer *PeerTable::get(size_t index) const {
  return index < MAX_PEERS && used_[index] ? &peers_[index] : nullptr;
}

Peer *PeerTable::slot(size_t index) {
  return index < MAX_PEERS && used_[index] ? &peers_[index] : nullptr;
}

int PeerTable::find(const Mac &mac) const {
  for (size_t i = 0; i < MAX_PEERS; i++) {
    if (used_[i] && peers_[i].mac == mac) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

size_t PeerTable::count() const {
  size_t n = 0;
  for (bool u : used_) {
    n += u ? 1 : 0;
  }
  return n;
}

size_t PeerTable::onlineCount(uint64_t nowUs) const {
  size_t n = 0;
  for (size_t i = 0; i < MAX_PEERS; i++) {
    n += used_[i] && peers_[i].isOnline(nowUs) ? 1 : 0;
  }
  return n;
}

Admit PeerTable::admit(const Mac &mac, uint32_t bootId, uint64_t nowUs) {
  Admit a;
  const int known = find(mac);
  if (known >= 0) {
    a.kind = Admit::Kind::Known;
    a.index = static_cast<size_t>(known);
    return a;
  }
  bool found = false;
  for (size_t i = 0; i < MAX_PEERS && !found; i++) {
    if (!used_[i]) {
      a.index = i;
      found = true;
    }
  }
  if (!found) {
    // The peer offline longest, if that's long enough; the first on a tie.
    uint64_t longest = 0;
    for (size_t i = 0; i < MAX_PEERS; i++) {
      const uint64_t off = peers_[i].offlineFor(nowUs);
      if (off > REPLACE_AFTER_US && (!found || off > longest)) {
        a.index = i;
        longest = off;
        found = true;
      }
    }
    if (!found) {
      return a;  // Full
    }
    a.replaced = true;
    a.replacedMac = peers_[a.index].mac;
  }
  Peer p;
  p.mac = mac;
  p.bootId = bootId;
  p.addedUs_ = nowUs;
  p.txSeq_ = seqFloor_;
  p.helloNow_ = true;
  peers_[a.index] = p;
  used_[a.index] = true;
  a.kind = Admit::Kind::Added;
  return a;
}

bool PeerTable::onAnnounce(size_t index, const Header &header, const Announce &announce,
                           int8_t rssiDbm, uint64_t nowUs) {
  Peer *p = slot(index);
  if (p == nullptr || p->seq_.isRetired(header.bootId)) {
    return false;
  }
  p->heard(rssiDbm, nowUs);
  p->hasRole = true;
  p->role = announce.role;
  p->nodeId = announce.nodeId;
  p->bind(header.bootId);
  return true;
}

Verdict PeerTable::onPacket(size_t index, const Header &header, int8_t rssiDbm, uint64_t nowUs) {
  Peer *p = slot(index);
  if (p == nullptr) {
    Verdict v;
    v.kind = Verdict::Kind::Duplicate;
    return v;
  }
  const Verdict v = p->seq_.check(header.bootId, header.seq);
  switch (v.kind) {
    case Verdict::Kind::Retired:
      return v;
    case Verdict::Kind::Duplicate:
      p->stats.packetsDuplicate++;
      break;
    case Verdict::Kind::InOrder:
      p->stats.packetsLost += v.lost;
      p->stats.packetsRx++;
      break;
    case Verdict::Kind::Fresh:
      p->stats.packetsRx++;
      break;
  }
  p->heard(rssiDbm, nowUs);
  if (v.accepted()) {
    p->bind(header.bootId);
  }
  return v;
}

void PeerTable::onHello(size_t index, const Hello &hello, uint64_t nowUs) {
  Peer *p = slot(index);
  if (p == nullptr) {
    return;
  }
  p->hasRole = true;
  p->role = hello.role;
  p->nodeId = hello.nodeId;
  p->hasHello_ = true;
  p->lastHelloUs_ = nowUs;
}

uint32_t PeerTable::nextSeq(size_t index) {
  Peer *p = slot(index);
  if (p == nullptr) {
    return seqFloor_;
  }
  const uint32_t seq = p->txSeq_++;
  if (p->txSeq_ > seqFloor_) {
    seqFloor_ = p->txSeq_;
  }
  return seq;
}

void PeerTable::helloAll() {
  for (size_t i = 0; i < MAX_PEERS; i++) {
    if (used_[i]) {
      peers_[i].helloNow_ = true;
    }
  }
}

bool PeerTable::takeHello(size_t &index) {
  for (size_t i = 0; i < MAX_PEERS; i++) {
    if (used_[i] && peers_[i].helloNow_) {
      peers_[i].helloNow_ = false;
      index = i;
      return true;
    }
  }
  return false;
}

bool PeerTable::helloPending() const {
  for (size_t i = 0; i < MAX_PEERS; i++) {
    if (used_[i] && peers_[i].helloNow_) {
      return true;
    }
  }
  return false;
}

}  // namespace wireless_can
