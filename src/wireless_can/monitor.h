// Monitor mode: receive every frame on the network, with link statistics,
// for an application to poll (Amidala's CAN monitor and logs).
//
// Two threads use it:
// - The Wi-Fi task calls onReceive() from the ESP-NOW receive callback. It
//   never waits: frames go into the ring (drop-oldest), and stats into a
//   snapshot (SeqLock).
// - The application's loop calls everything else. poll() hands it the HELLOs
//   to broadcast, read() drains the ring, stats() copies the snapshot, and
//   the setters change settings live.
//
// A setter holds a flag for a few microseconds while it swaps the settings.
// A packet that arrives then is dropped and counted (busyDropped), rather
// than making the Wi-Fi task wait.
#pragma once

#include <atomic>

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/announcer.h"
#include "wireless_can/monitor_ring.h"
#include "wireless_can/receiver.h"
#include "wireless_can/seqlock.h"

namespace wireless_can {

struct MonitorConfig {
  bool enabled = true;
  uint32_t networkId = 0;
  // Random at each boot.
  uint16_t bootId = 0;
  // Sent in this monitor's HELLO: its DroneCAN node ID (0 if none) and
  // software version.
  uint8_t nodeId = 0;
  uint8_t swMajor = 0;
  uint8_t swMinor = 0;
  // The boards' MACs. Copied: the array needn't outlive begin().
  const Mac *peers = nullptr;
  size_t peerCount = 0;
  // The ring's storage (MonitorRing::bytesFor). It must outlive the
  // monitor.
  void *ringStorage = nullptr;
  size_t ringBytes = 0;
};

struct MonitorStats {
  ReceiveTotals totals;
  // Per link: at(i).stats, rssiDbm, nodeId, isOnline(now), lastHeardMs(now).
  PeerTable peers;
  // Packets dropped because a setter was running.
  uint32_t busyDropped = 0;
  // Frames overwritten in the ring before read() took them.
  uint32_t ringDropped = 0;
};

class Monitor {
public:
  // Loop side, before the ESP-NOW callback is registered. On an error in
  // the peer list nothing is set up and the monitor stays off.
  PeerListError begin(const MonitorConfig &config, uint64_t nowUs);
  // Frames the ring holds (a power of two, possibly 0), after begin().
  size_t ringCapacity() const { return ring_.capacity(); }

  // Wi-Fi task side: one ESP-NOW payload.
  void onReceive(const Mac &from, const uint8_t *data, size_t len, int8_t rssiDbm, uint64_t nowUs);

  // Loop side. Writes a HELLO into `out` when one is due and returns its
  // length (broadcast it), or 0. Bounded work; call it from the loop at any
  // rate.
  size_t poll(uint64_t nowUs, uint8_t (&out)[MAX_PAYLOAD]);
  // Copies up to `max` of the oldest received frames into `out`.
  size_t read(ReceivedFrame *out, size_t max) { return ring_.read(out, max); }
  // False only if the Wi-Fi task kept updating the stats throughout.
  bool stats(MonitorStats &out) const;

  // Live setters. A new peer list or network ID starts the stats over.
  void setEnabled(bool enabled);
  bool enabled() const { return enabled_.load(std::memory_order_relaxed); }
  PeerListError setPeers(const Mac *peers, size_t count);
  void setNetworkId(uint32_t networkId);

private:
  struct Snapshot {
    ReceiveTotals totals;
    PeerTable peers;
  };

  class RingSink : public FrameSink {
  public:
    explicit RingSink(MonitorRing &ring) : ring_(ring) {}
    void onFrame(const ReceivedFrame &f) override { ring_.push(f); }

  private:
    MonitorRing &ring_;
  };

  void lock();
  void unlock() { busy_.clear(std::memory_order_release); }
  void publish();

  Receiver receiver_;
  MonitorRing ring_;
  RingSink sink_{ring_};
  SeqLock<Snapshot> snapshot_;
  Announcer announcer_;
  std::atomic_flag busy_ = ATOMIC_FLAG_INIT;
  std::atomic<bool> enabled_{false};
  std::atomic<bool> helloSoon_{false};
  std::atomic<uint32_t> busyDropped_{0};
};

}  // namespace wireless_can
