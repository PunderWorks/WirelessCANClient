// The network's peers: the MACs this device accepts packets from, and what it
// knows about each. The same rules as WirelessCAN's src/core/src/peers.rs.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/protocol.h"
#include "wireless_can/sequence.h"

namespace wireless_can {

// The most peers, which is also LinkStatus's cap.
constexpr size_t MAX_PEERS = 6;
// A peer whose last HELLO is older than this is offline: no frames are sent
// to it, and its sequence tracking starts over when it's heard again.
constexpr uint64_t OFFLINE_US = 3000000;

struct Mac {
  uint8_t b[6] = {0};
};

bool operator==(const Mac &a, const Mac &b);
inline bool operator!=(const Mac &a, const Mac &b) { return !(a == b); }

// Not broadcast, multicast (group bit) or all zero.
bool isUnicast(const Mac &m);

enum class PeerListError : uint8_t {
  None = 0,
  TooMany,
  Duplicate,
  // Broadcast, multicast or all zero: not a station address.
  NotUnicast,
};

// Counters for one peer since it was configured. They wrap.
struct PeerStats {
  // Accepted packets (not duplicates), of any kind.
  uint32_t packetsRx = 0;
  // Sequence gaps.
  uint32_t packetsLost = 0;
  uint32_t packetsDuplicate = 0;
  // Ours, but malformed or for another network.
  uint32_t packetsRejected = 0;
  // Not ours (no WirelessCAN magic): WCB or other ESP-NOW traffic.
  uint32_t packetsForeign = 0;
};

struct Peer {
  Mac mac;
  // From its last HELLO; false until one arrives.
  bool hasHello = false;
  Role role = Role::Gateway;
  uint8_t nodeId = 0;
  // Of the last packet received from it.
  int8_t rssiDbm = 0;
  PeerStats stats;

  // Heard a HELLO within OFFLINE_US.
  bool isOnline(uint64_t nowUs) const;
  // Milliseconds since the last packet of any kind, saturating at 65,535
  // (also when never heard), as LinkStatus reports it.
  uint16_t lastHeardMs(uint64_t nowUs) const;

private:
  friend class PeerTable;
  bool heard_ = false;
  uint64_t lastPacketUs_ = 0;
  uint64_t lastHelloUs_ = 0;
  SequenceTracker seq_;
};

// The configured peers, in configuration order. Times are a monotonic
// microsecond clock that doesn't wrap (64 bits).
class PeerTable {
public:
  // Replaces the peer list, forgetting everything known about the old one.
  // On an error the table is unchanged.
  PeerListError set(const Mac *macs, size_t count);

  size_t size() const { return count_; }
  // Peer `i`, for i < size().
  const Peer &at(size_t i) const { return peers_[i]; }
  // The index of the peer with this MAC, or -1.
  int find(const Mac &mac) const;
  size_t onlineCount(uint64_t nowUs) const;

  // Records a packet from peer `index` and classifies it: drop a Duplicate
  // (also returned for an index out of range), accept the rest. Tracking
  // starts over when the peer has been silent for OFFLINE_US, so a long
  // silence can't make its new packets look old.
  Verdict onPacket(size_t index, const Header &header, int8_t rssiDbm, uint64_t nowUs);
  // Records an accepted HELLO from peer `index`.
  void onHello(size_t index, const Hello &hello, uint64_t nowUs);
  // Count a packet from peer `index` that was rejected, or wasn't ours.
  // Ignored for an index out of range.
  void onRejected(size_t index);
  void onForeign(size_t index);

private:
  Peer peers_[MAX_PEERS];
  size_t count_ = 0;
};

}  // namespace wireless_can
