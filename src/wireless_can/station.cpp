#include "wireless_can/station.h"

namespace wireless_can {

namespace {

uint64_t since(uint64_t nowUs, uint64_t thenUs) { return nowUs > thenUs ? nowUs - thenUs : 0; }

}  // namespace

static_assert(MAX_PEERS <= 8, "the staged batch keeps one bit per peer in a uint8_t");
static_assert(AirQueue::maxFramesFor(FRAMES_ROOM) == MAX_RECORDS_PER_PACKET,
              "a staged batch holds one packet's worth of frames");

Station::Station(const StationConfig &config, uint64_t nowUs, StationListener *listener)
    : config_(config),
      listener_(listener),
      air_(FRAMES_ROOM, config.batchUs),
      startedUs_(nowUs) {}

void Station::queueForAir(const Frame &frame, uint64_t nowUs) { air_.push(frame, nowUs); }

void Station::onAirPacket(const Mac &mac, const uint8_t *payload, size_t len, int8_t rssiDbm,
                          uint64_t nowUs) {
  Receiver me;
  me.networkId = config_.networkId;
  me.key = config_.key;
  me.bootId = config_.bootId;
  Packet p;
  const DecodeError err = decode(payload, len, me, p);
  if (err == DecodeError::Foreign) {
    stats_.packetsForeign++;
    return;
  }
  if (err != DecodeError::None) {
    stats_.packetsRejected++;
    return;
  }
  // Admission comes before the body: a full table drops even an ANNOUNCE.
  const Admit admit = peers_.admit(mac, p.header.bootId, nowUs);
  if (admit.kind == Admit::Kind::Full) {
    stats_.peersFull++;
    return;
  }
  if (admit.replaced) {
    forget(admit.index, admit.replacedMac);
  }
  const size_t index = admit.index;
  switch (p.header.kind) {
    case Kind::Announce:
      if (!peers_.onAnnounce(index, p.header, p.announce, rssiDbm, nowUs)) {
        stats_.packetsRejected++;
      }
      return;
    case Kind::Hello:
      if (track(index, p.header, rssiDbm, nowUs)) {
        peers_.onHello(index, p.hello, nowUs);
      }
      return;
    case Kind::Frames:
      break;
  }
  if (!track(index, p.header, rssiDbm, nowUs)) {
    return;
  }
  const Peer &peer = *peers_.get(index);
  ReceivedFrame rf;
  rf.rxUs = nowUs;
  rf.senderTimeUs = p.header.timeUs;
  rf.seq = p.header.seq;
  rf.rssiDbm = rssiDbm;
  rf.peerIndex = static_cast<uint8_t>(index);
  rf.peerNodeId = peer.nodeId;
  rf.peer = peer.mac;
  FrameReader reader(p);
  while (reader.next(rf.frame)) {
    stats_.framesFromAir++;
    if (listener_ != nullptr) {
      listener_->onAirFrame(rf);
    }
  }
}

bool Station::track(size_t index, const Header &header, int8_t rssiDbm, uint64_t nowUs) {
  const Verdict v = peers_.onPacket(index, header, rssiDbm, nowUs);
  if (v.kind == Verdict::Kind::Retired) {
    stats_.packetsRejected++;
  }
  return v.accepted();
}

void Station::forget(size_t index, const Mac &mac) {
  stagedTo_ = static_cast<uint8_t>(stagedTo_ & ~(1u << index));
  removed_.push(mac);  // at most MAX_PEERS between calls is plenty; a full ring drops it
}

bool Station::takeRemoved(Mac &mac) { return removed_.pop(&mac); }

bool Station::pollAir(uint64_t nowUs, uint8_t (&out)[MAX_PAYLOAD], Outgoing &where) {
  if (!hadRound_ || since(nowUs, lastRoundUs_) >= HELLO_INTERVAL_US) {
    hadRound_ = true;
    lastRoundUs_ = nowUs;
    announceNow_ = true;
    peers_.helloAll();
  }
  if (announceNow_) {
    announceNow_ = false;
    Announce a;
    a.role = config_.role;
    a.nodeId = config_.nodeId;
    where = Outgoing();
    where.broadcast = true;
    where.len = encodeAnnounce(header(Kind::Announce, announceSeq_++, nowUs), a, config_.key, out);
    return true;
  }
  size_t index = 0;
  if (peers_.takeHello(index)) {
    Hello h;
    h.role = config_.role;
    h.nodeId = config_.nodeId;
    h.uptimeS = static_cast<uint32_t>(since(nowUs, startedUs_) / 1000000);
    h.swMajor = config_.swMajor;
    h.swMinor = config_.swMinor;
    h.maxPayload = MAX_PAYLOAD;
    uint32_t boot = 0;
    const Header hdr = unicastHeader(index, Kind::Hello, nowUs, boot, where);
    where.len = encodeHello(hdr, h, config_.key, boot, out);
    return true;
  }
  if (stagedTo_ == 0 && air_.isDue(nowUs)) {
    stage(nowUs);
  }
  return nextStaged(out, where);
}

void Station::stage(uint64_t nowUs) {
  uint8_t to = 0;
  for (size_t i = 0; i < MAX_PEERS; i++) {
    const Peer *p = peers_.get(i);
    if (p != nullptr && p->isOnline(nowUs)) {
      to = static_cast<uint8_t>(to | (1u << i));
    }
  }
  if (to == 0) {
    stats_.framesNoPeer += static_cast<uint32_t>(air_.clear());
    return;
  }
  stagedCount_ = air_.takePacket(staged_, stagedFirstUs_);
  stats_.framesToAir += static_cast<uint32_t>(stagedCount_);
  if (listener_ != nullptr) {
    listener_->onSentToAir(staged_, stagedCount_, nowUs);
  }
  stagedTo_ = to;
}

bool Station::nextStaged(uint8_t (&out)[MAX_PAYLOAD], Outgoing &where) {
  if (stagedTo_ == 0) {
    return false;
  }
  size_t index = 0;
  while ((stagedTo_ & (1u << index)) == 0) {
    index++;
  }
  stagedTo_ = static_cast<uint8_t>(stagedTo_ & ~(1u << index));
  uint32_t boot = 0;
  const Header hdr = unicastHeader(index, Kind::Frames, stagedFirstUs_, boot, where);
  where.len = encodeFrames(hdr, staged_, stagedCount_, config_.key, boot, out);
  return true;
}

Header Station::unicastHeader(size_t index, Kind kind, uint64_t timeUs, uint32_t &binding,
                              Outgoing &where) {
  const uint32_t seq = peers_.nextSeq(index);
  const Peer &p = *peers_.get(index);
  where = Outgoing();
  where.to = p.mac;
  binding = p.bootId;
  return header(kind, seq, timeUs);
}

Header Station::header(Kind kind, uint32_t seq, uint64_t timeUs) const {
  Header h;
  h.kind = kind;
  h.networkId = config_.networkId;
  h.bootId = config_.bootId;
  h.seq = seq;
  h.timeUs = static_cast<uint32_t>(timeUs);
  return h;
}

void Station::onAirSent(bool acknowledged) {
  if (!acknowledged) {
    stats_.airTxFailed++;
  }
}

uint64_t Station::nextDeadline() const {
  if (announceNow_ || stagedTo_ != 0 || peers_.helloPending()) {
    return 0;
  }
  const uint64_t round = hadRound_ ? lastRoundUs_ + HELLO_INTERVAL_US : 0;
  uint64_t due = 0;
  if (air_.deadline(due) && due < round) {
    return due;
  }
  return round;
}

bool Station::peerMissing(uint64_t nowUs, uint64_t graceUs) const {
  if (since(nowUs, startedUs_) < graceUs) {
    return false;
  }
  for (size_t i = 0; i < MAX_PEERS; i++) {
    const Peer *p = peers_.get(i);
    const bool monitor = p != nullptr && p->hasRole && p->role == Role::Monitor;
    if (p != nullptr && !monitor && !p->isOnline(nowUs)) {
      return true;
    }
  }
  return false;
}

StationStats Station::stats() const {
  StationStats s = stats_;
  s.airQueueDropped = air_.dropped();
  return s;
}

}  // namespace wireless_can
