#include "wireless_can/monitor.h"

namespace wireless_can {

PeerListError Monitor::begin(const MonitorConfig &config, uint64_t nowUs) {
  enabled_.store(false, std::memory_order_relaxed);
  lock();
  const PeerListError err = receiver_.configure(config.networkId, config.peers, config.peerCount);
  if (err == PeerListError::None) {
    ring_.init(config.ringStorage, config.ringBytes);
    publish();
  }
  unlock();
  if (err != PeerListError::None) {
    return err;
  }
  AnnouncerConfig a;
  a.networkId = config.networkId;
  a.bootId = config.bootId;
  a.role = Role::Monitor;
  a.nodeId = config.nodeId;
  a.swMajor = config.swMajor;
  a.swMinor = config.swMinor;
  announcer_.begin(a, nowUs);
  helloSoon_.store(false, std::memory_order_relaxed);
  busyDropped_.store(0, std::memory_order_relaxed);
  enabled_.store(config.enabled, std::memory_order_release);
  return PeerListError::None;
}

void Monitor::onReceive(const Mac &from, const uint8_t *data, size_t len, int8_t rssiDbm,
                        uint64_t nowUs) {
  if (!enabled_.load(std::memory_order_acquire)) {
    return;
  }
  if (busy_.test_and_set(std::memory_order_acquire)) {
    busyDropped_.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  if (receiver_.onPacket(from, data, len, rssiDbm, nowUs, &sink_) ==
      Receiver::Result::AcceptedFresh) {
    helloSoon_.store(true, std::memory_order_relaxed);
  }
  publish();
  unlock();
}

size_t Monitor::poll(uint64_t nowUs, uint8_t (&out)[MAX_PAYLOAD]) {
  if (!enabled()) {
    return 0;
  }
  if (helloSoon_.exchange(false, std::memory_order_relaxed)) {
    announcer_.helloSoon();
  }
  return announcer_.poll(nowUs, out);
}

bool Monitor::stats(MonitorStats &out) const {
  Snapshot s;
  if (!snapshot_.read(s)) {
    return false;
  }
  out.totals = s.totals;
  out.peers = s.peers;
  out.busyDropped = busyDropped_.load(std::memory_order_relaxed);
  out.ringDropped = ring_.dropped();
  return true;
}

void Monitor::setEnabled(bool enabled) {
  if (enabled && !this->enabled()) {
    announcer_.helloSoon();
  }
  enabled_.store(enabled, std::memory_order_release);
}

PeerListError Monitor::setPeers(const Mac *peers, size_t count) {
  lock();
  const PeerListError err = receiver_.configure(receiver_.networkId(), peers, count);
  if (err == PeerListError::None) {
    publish();
  }
  unlock();
  return err;
}

void Monitor::setNetworkId(uint32_t networkId) {
  lock();
  const PeerTable &t = receiver_.peers();
  Mac macs[MAX_PEERS];
  const size_t n = t.size();
  for (size_t i = 0; i < n; i++) {
    macs[i] = t.at(i).mac;
  }
  receiver_.configure(networkId, macs, n);  // the same list: can't fail
  publish();
  unlock();
  announcer_.setNetworkId(networkId);
}

void Monitor::lock() {
  // Only the loop waits here, and only while onReceive() finishes one packet
  // on the other core. On a single core the Wi-Fi task runs each callback to
  // completion before the loop runs again, so the loop never finds the flag
  // held; the Wi-Fi task may find it held by the loop, and then drops the
  // packet instead of waiting. No deadlock either way.
  while (busy_.test_and_set(std::memory_order_acquire)) {
  }
}

void Monitor::publish() {
  Snapshot s;
  s.totals = receiver_.totals();
  s.peers = receiver_.peers();
  snapshot_.write(s);
}

}  // namespace wireless_can
