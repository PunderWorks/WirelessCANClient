#include "wireless_can/engine.h"

#include <new>
#include <type_traits>
#include <string.h>

namespace wireless_can {

namespace {

StationConfig stationConfig(const Config &c, uint32_t bootId) {
  StationConfig s;
  s.networkId = c.networkId;
  memcpy(s.key.b, c.key, sizeof s.key.b);
  s.bootId = bootId;
  s.role = c.mode == Mode::Monitor ? Role::Monitor
           : c.mode == Mode::Node  ? Role::AirNode
                                   : Role::Gateway;
  s.nodeId = c.nodeId;
  s.swMajor = c.swMajor;
  s.swMinor = c.swMinor;
  s.batchUs = c.batchUs;
  return s;
}

}  // namespace

// Station and Gateway hold no resources, so neither needs destroying before
// the storage is reused.
static_assert(std::is_trivially_destructible<Station>::value, "Station must not need destroying");
static_assert(std::is_trivially_destructible<Gateway>::value, "Gateway must not need destroying");

void Engine::start(const Config &config, uint32_t bootId, MonitorRing *monitor, NodeRing *nodeRx,
                   NodeRing *nodeTx, uint64_t nowUs) {
  mode_ = config.mode;
  monitor_ = monitor;
  nodeRx_ = config.mode == Mode::Monitor ? nullptr : nodeRx;
  nodeTx_ = config.mode == Mode::Monitor ? nullptr : nodeTx;
  nodeRxIgnored_ = 0;
  const StationConfig sc = stationConfig(config, bootId);
  if (mode_ == Mode::Gateway) {
    new (&core_.gateway) Gateway(sc, nowUs);
  } else {
    new (&core_.station) Station(sc, nowUs, this);
  }
}

void Engine::stop() {
  mode_ = Mode::Off;
  monitor_ = nullptr;
  nodeRx_ = nullptr;
  nodeTx_ = nullptr;
}

Station *Engine::station() {
  switch (mode_) {
    case Mode::Gateway:
      return &core_.gateway.air();
    case Mode::Monitor:
    case Mode::Node:
      return &core_.station;
    case Mode::Off:
      break;
  }
  return nullptr;
}

const Station *Engine::station() const { return const_cast<Engine *>(this)->station(); }

void Engine::onAirPacket(const Mac &mac, const uint8_t *payload, size_t len, int8_t rssiDbm,
                         uint64_t nowUs) {
  if (mode_ == Mode::Gateway) {
    core_.gateway.onAirPacket(mac, payload, len, rssiDbm, nowUs, this);
  } else if (station() != nullptr) {
    core_.station.onAirPacket(mac, payload, len, rssiDbm, nowUs);
  }
}

void Engine::onAirFrame(const ReceivedFrame &rf) {
  if (monitor_ != nullptr) {
    monitor_->push(rf);
  }
  if (mode_ == Mode::Node) {
    toNode(rf.frame);
  }
}

void Engine::onNodeFrame(const ReceivedFrame &rf) { toNode(rf.frame); }

void Engine::toNode(const Frame &f) {
  if (nodeRx_ == nullptr) {
    return;
  }
  if (!isDronecan(f)) {
    nodeRxIgnored_++;
    return;
  }
  nodeRx_->push(f);
}

void Engine::onWireFrame(const Frame &frame, uint64_t nowUs) {
  if (mode_ == Mode::Gateway && core_.gateway.onWireFrame(frame, nowUs)) {
    toNode(frame);
  }
}

void Engine::pullOwnFrames(uint64_t nowUs) {
  if (nodeTx_ == nullptr) {
    return;
  }
  Frame f;
  while (nodeTx_->read(&f, 1) == 1) {
    if (mode_ == Mode::Gateway) {
      core_.gateway.sendOwn(f, nowUs);
    } else {
      core_.station.queueForAir(f, nowUs);
    }
  }
}

bool Engine::pollAir(uint64_t nowUs, uint8_t (&out)[MAX_PAYLOAD], Outgoing &where) {
  Station *s = station();
  return s != nullptr && s->pollAir(nowUs, out, where);
}

void Engine::onAirSent(bool acknowledged) {
  Station *s = station();
  if (s != nullptr) {
    s->onAirSent(acknowledged);
  }
}

bool Engine::takeRemoved(Mac &mac) {
  Station *s = station();
  return s != nullptr && s->takeRemoved(mac);
}

uint64_t Engine::nextDeadline() const {
  const Station *s = station();
  return s != nullptr ? s->nextDeadline() : UINT64_MAX;
}

bool Engine::nextWireFrame(uint64_t nowUs, Frame &out) {
  return mode_ == Mode::Gateway && core_.gateway.nextWireFrame(nowUs, out);
}

bool Engine::hasWireFrames() const {
  return mode_ == Mode::Gateway && core_.gateway.hasWireFrames();
}

LinkStats Engine::snapshot(uint64_t nowUs) const {
  LinkStats out;
  out.mode = mode_;
  const Station *s = station();
  if (s == nullptr) {
    return out;
  }
  if (mode_ == Mode::Gateway) {
    const GatewayStats g = core_.gateway.stats();
    out.air = g.air;
    out.wireTxDropped = g.wireTxDropped;
    out.loopSuspect = g.loopSuspect;
  } else {
    out.air = s->stats();
  }
  out.nodeRxIgnored = nodeRxIgnored_;
  for (size_t i = 0; i < MAX_PEERS; i++) {
    const Peer *p = s->peers().get(i);
    if (p == nullptr) {
      continue;
    }
    PeerInfo &info = out.peers[out.peerCount++];
    info.mac = p->mac;
    info.hasRole = p->hasRole;
    info.role = p->role;
    info.nodeId = p->nodeId;
    info.bootId = p->bootId;
    info.rssiDbm = p->rssiDbm;
    info.online = p->isOnline(nowUs);
    info.lastHeardMs = p->lastHeardMs(nowUs);
    info.stats = p->stats;
  }
  return out;
}

}  // namespace wireless_can
