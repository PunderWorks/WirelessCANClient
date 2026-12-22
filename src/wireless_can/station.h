// One device's link to the air, in any role (WirelessCAN docs/firmware.md,
// "Discovery"): it decodes and authenticates packets, finds peers, says
// ANNOUNCE every second and HELLO to each peer every second, and sends
// batched frames to every online peer, each copy sealed for its receiver's
// boot. The same rules as WirelessCAN's Gateway (src/core/src/gateway.rs),
// less the wire: the Gateway (gateway.h) adds that, and monitor and node
// modes use a Station alone.
//
// It holds no hardware and never blocks. The caller feeds it what ESP-NOW
// receives, sends what pollAir() writes, and wakes it at nextDeadline().
// Single-threaded: the library's task owns it. Times are a monotonic
// microsecond clock (64 bits, no wrap).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/air_queue.h"
#include "wireless_can/frame.h"
#include "wireless_can/peers.h"
#include "wireless_can/protocol.h"
#include "wireless_can/received_frame.h"
#include "wireless_can/ring.h"

namespace wireless_can {

// How often the ANNOUNCE and the round of HELLOs go out.
constexpr uint64_t HELLO_INTERVAL_US = 1000000;

struct StationConfig {
  uint32_t networkId = 0;
  Key key;
  // Random and nonzero at each boot.
  uint32_t bootId = 0;
  // Sent in ANNOUNCE and HELLO.
  Role role = Role::Gateway;
  // This device's DroneCAN node ID; 0 if it has none.
  uint8_t nodeId = 0;
  uint8_t swMajor = 0;
  uint8_t swMinor = 0;
  // The batching window for frames going to the air.
  uint32_t batchUs = 1000;
};

// Counters since start. They wrap.
struct StationStats {
  // Frames sent in FRAMES packets (each counted once, however many peers got
  // it).
  uint32_t framesToAir = 0;
  // Frames received in accepted FRAMES packets.
  uint32_t framesFromAir = 0;
  // Frames for the air dropped because the air queue was full.
  uint32_t airQueueDropped = 0;
  // Frames dropped because no peer was online to send them to.
  uint32_t framesNoPeer = 0;
  // Unicasts the radio reported as not acknowledged.
  uint32_t airTxFailed = 0;
  // Packets without our magic: WCB or other ESP-NOW traffic.
  uint32_t packetsForeign = 0;
  // Our packets that were malformed, for another network, failed their tag,
  // or came from a peer's retired boot.
  uint32_t packetsRejected = 0;
  // Newcomers ignored because the peer table was full.
  uint32_t peersFull = 0;
};

// What pollAir() wrote, and where it goes.
struct Outgoing {
  // An ANNOUNCE to broadcast; otherwise a HELLO or FRAMES for `to`.
  bool broadcast = false;
  Mac to;
  size_t len = 0;
};

// Told about frames crossing the air. Called from inside onAirPacket() and
// pollAir(), on the station's thread.
class StationListener {
public:
  // A frame of an accepted FRAMES packet, in order.
  virtual void onAirFrame(const ReceivedFrame &rf) = 0;
  // A batch just taken for the air (before any copy is sent).
  virtual void onSentToAir(const Frame *frames, size_t count, uint64_t nowUs) {
    (void)frames;
    (void)count;
    (void)nowUs;
  }

protected:
  ~StationListener() = default;
};

class Station {
public:
  // `listener` may be null (nothing wants the frames) and must outlive the
  // station.
  Station(const StationConfig &config, uint64_t nowUs, StationListener *listener);

  // Queues a frame for the air.
  void queueForAir(const Frame &frame, uint64_t nowUs);

  // An ESP-NOW payload received from `mac`. Accepted frames go to the
  // listener.
  void onAirPacket(const Mac &mac, const uint8_t *payload, size_t len, int8_t rssiDbm,
                   uint64_t nowUs);

  // Writes the next packet due, if any, into `out` and says where it goes.
  // Call when the radio is free, until it returns false. The ANNOUNCE goes
  // first, then HELLOs, then frames. Frames due with no peer online are
  // dropped (and counted).
  bool pollAir(uint64_t nowUs, uint8_t (&out)[MAX_PAYLOAD], Outgoing &where);

  // The radio's report for one unicast.
  void onAirSent(bool acknowledged);

  // A peer MAC replaced in the table since the last call, for the radio to
  // unregister. False if none.
  bool takeRemoved(Mac &mac);

  // When pollAir() next has something to send: 0 if anything is owed now,
  // else the next round or the air queue's deadline, whichever is sooner.
  uint64_t nextDeadline() const;

  // True once past `graceUs` since starting, while a peer that carries
  // traffic (a gateway or air node, not a monitor, which comes and goes)
  // isn't online.
  bool peerMissing(uint64_t nowUs, uint64_t graceUs) const;

  StationStats stats() const;
  const PeerTable &peers() const { return peers_; }
  const StationConfig &config() const { return config_; }
  // A batch is waiting to go to more peers.
  bool hasStaged() const { return stagedTo_ != 0; }

private:
  // Sequence-checks a FRAMES or HELLO from peer `index`. True to accept it.
  bool track(size_t index, const Header &header, int8_t rssiDbm, uint64_t nowUs);
  // The peer at `index` was replaced: it gets nothing more, and the radio
  // forgets it.
  void forget(size_t index, const Mac &mac);
  void stage(uint64_t nowUs);
  bool nextStaged(uint8_t (&out)[MAX_PAYLOAD], Outgoing &where);
  // The header and binding of the next unicast to peer `index`, which
  // exists; fills where.to.
  Header unicastHeader(size_t index, Kind kind, uint64_t timeUs, uint32_t &binding,
                       Outgoing &where);
  Header header(Kind kind, uint32_t seq, uint64_t timeUs) const;

  StationConfig config_;
  StationListener *listener_;
  PeerTable peers_;
  AirQueue air_;
  uint32_t announceSeq_ = 0;
  uint64_t startedUs_;
  bool hadRound_ = false;
  uint64_t lastRoundUs_ = 0;
  bool announceNow_ = false;
  // The batch on its way to the peers online when it was taken: peer
  // indexes still to send it to, one bit each (0: none staged).
  Frame staged_[MAX_RECORDS_PER_PACKET];
  size_t stagedCount_ = 0;
  uint64_t stagedFirstUs_ = 0;
  uint8_t stagedTo_ = 0;
  Ring<Mac, MAX_PEERS> removed_;
  StationStats stats_;
};

}  // namespace wireless_can
