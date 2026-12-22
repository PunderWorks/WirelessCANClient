// The receive pipeline: one ESP-NOW payload in, accepted frames out. It
// decodes, checks the network ID and the sender, tracks sequence numbers and
// HELLOs in the peer table, and counts what it drops. The same rules as
// WirelessCAN's Gateway::on_air_packet (src/core/src/gateway.rs), without the
// forwarding.
//
// Single-threaded: Monitor (monitor.h) is the thread-safe wrapper.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/frame.h"
#include "wireless_can/peers.h"

namespace wireless_can {

// One frame received over the air, with where and when it came from.
struct ReceivedFrame {
  // This device's clock (us) when the packet arrived.
  uint64_t rxUs = 0;
  // The sender's clock (us, wrapping) when it received the packet's first
  // frame from its bus.
  uint32_t senderTimeUs = 0;
  // The packet's sequence number.
  uint16_t seq = 0;
  int8_t rssiDbm = 0;
  // The peer it came through: its index in the peer list, its MAC, and its
  // DroneCAN node ID from its last HELLO (0 if none yet).
  uint8_t peerIndex = 0;
  uint8_t peerNodeId = 0;
  Mac peer;
  Frame frame;
};

// Counters over all senders since the peer list or network ID last changed.
// They wrap.
struct ReceiveTotals {
  // Accepted packets and the frames in them.
  uint32_t packetsRx = 0;
  uint32_t framesRx = 0;
  // Repeats of a packet already accepted (the sum over peers).
  uint32_t packetsDuplicate = 0;
  // Not our magic: WCB or other ESP-NOW traffic, from anyone.
  uint32_t packetsForeign = 0;
  // Ours, but malformed, for another network, or from a MAC not in the peer
  // list.
  uint32_t packetsRejected = 0;
};

// Receives the accepted frames of a packet.
class FrameSink {
public:
  virtual ~FrameSink() {}
  virtual void onFrame(const ReceivedFrame &f) = 0;
};

class Receiver {
public:
  // What one packet did.
  enum class Result : uint8_t {
    Foreign,
    Rejected,
    Duplicate,
    // Accepted, from a peer heard for the first time or since it restarted
    // (or since a long silence): answer with a HELLO now.
    AcceptedFresh,
    Accepted,
  };

  // Replaces the network ID and the peer list, forgetting the old peers and
  // zeroing the totals. On an error nothing changes.
  PeerListError configure(uint32_t networkId, const Mac *peers, size_t count);

  // Handles one ESP-NOW payload from `from`. Each accepted frame goes to
  // `sink` (which may be null) in packet order.
  Result onPacket(const Mac &from, const uint8_t *data, size_t len, int8_t rssiDbm,
                  uint64_t nowUs, FrameSink *sink);

  uint32_t networkId() const { return networkId_; }
  const PeerTable &peers() const { return peers_; }
  const ReceiveTotals &totals() const { return totals_; }

private:
  Result reject(int peer);

  uint32_t networkId_ = 0;
  PeerTable peers_;
  ReceiveTotals totals_;
};

}  // namespace wireless_can
