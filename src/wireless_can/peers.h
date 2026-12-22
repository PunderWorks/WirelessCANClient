// The network's peers, found by discovery (WirelessCAN docs/firmware.md,
// "Discovery"): who is out there, the boot their packets are bound to, and
// what this device knows about each. The same rules as WirelessCAN's
// src/core/src/peers.rs.
//
// Times are a monotonic microsecond clock that doesn't wrap (64 bits).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/protocol.h"
#include "wireless_can/sequence.h"

namespace wireless_can {

// The most peers, which is also LinkStatus's cap.
constexpr size_t MAX_PEERS = 6;
// A peer whose last HELLO is older than this is offline: no frames are sent
// to it.
constexpr uint64_t OFFLINE_US = 3000000;
// With the table full, a newcomer replaces a peer only if it has been offline
// this long.
constexpr uint64_t REPLACE_AFTER_US = 30000000;

struct Mac {
  uint8_t b[6] = {0};
};

bool operator==(const Mac &a, const Mac &b);
inline bool operator!=(const Mac &a, const Mac &b) { return !(a == b); }

// Counters for one peer, since it was added. They wrap.
struct PeerStats {
  // Accepted FRAMES and HELLOs.
  uint32_t packetsRx = 0;
  // Sequence gaps.
  uint32_t packetsLost = 0;
  uint32_t packetsDuplicate = 0;
};

struct Peer {
  Mac mac;
  // From its last ANNOUNCE or HELLO; hasRole is false until one arrives.
  bool hasRole = false;
  Role role = Role::Gateway;
  uint8_t nodeId = 0;
  // The boot ID the packets sent to it are bound to: from its latest
  // ANNOUNCE, HELLO or FRAMES.
  uint32_t bootId = 0;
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
  // How long it has been offline: since its last HELLO, or since it was
  // added if it has sent none.
  uint64_t offlineFor(uint64_t nowUs) const;
  void heard(int8_t rssi, uint64_t nowUs);
  // Binds the packets sent to it to `boot`, answering at once if that's a
  // change.
  void bind(uint32_t boot);

  uint64_t addedUs_ = 0;
  bool heard_ = false;
  uint64_t lastPacketUs_ = 0;
  bool hasHello_ = false;
  uint64_t lastHelloUs_ = 0;
  SequenceTracker seq_;
  // The sequence number of the next unicast to it.
  uint32_t txSeq_ = 0;
  // It's new, or it restarted: send it a HELLO now rather than at the next
  // second.
  bool helloNow_ = false;
};

// What PeerTable::admit() did.
struct Admit {
  enum class Kind : uint8_t {
    // Already a peer, at `index`.
    Known,
    // Added at `index`, in place of `replacedMac` if `replaced`.
    Added,
    // The table is full and no peer has been offline long enough to
    // replace.
    Full,
  };
  Kind kind = Kind::Full;
  size_t index = 0;
  bool replaced = false;
  Mac replacedMac;
};

// The peers found so far, each at a fixed index (0 to MAX_PEERS - 1) until it
// is replaced.
class PeerTable {
public:
  // The peer at `index`, or null if there is none.
  const Peer *get(size_t index) const;
  // The index of the peer with this MAC, or -1.
  int find(const Mac &mac) const;
  size_t count() const;
  size_t onlineCount(uint64_t nowUs) const;

  // Finds `mac`, or adds it (bound to `bootId`) in a free slot or in place of
  // the peer that has been offline longest, if that's over REPLACE_AFTER_US.
  // Call only for a packet whose tag verified.
  Admit admit(const Mac &mac, uint32_t bootId, uint64_t nowUs);

  // Records a verified ANNOUNCE from peer `index`, which binds the peer to
  // its boot ID unless that boot is retired. Returns false if it was ignored.
  bool onAnnounce(size_t index, const Header &header, const Announce &announce, int8_t rssiDbm,
                  uint64_t nowUs);
  // Records a verified FRAMES or HELLO from peer `index` and classifies it:
  // accept a Fresh or InOrder, drop the rest. An index with no peer is a
  // Duplicate.
  Verdict onPacket(size_t index, const Header &header, int8_t rssiDbm, uint64_t nowUs);
  // Records an accepted HELLO from peer `index`.
  void onHello(size_t index, const Hello &hello, uint64_t nowUs);

  // The sequence number for the next unicast to peer `index`.
  uint32_t nextSeq(size_t index);
  // Asks for a HELLO to every peer now (the once-a-second round).
  void helloAll();
  // Takes the next peer owed a HELLO into `index`: false if none is.
  bool takeHello(size_t &index);
  bool helloPending() const;

private:
  Peer *slot(size_t index);

  Peer peers_[MAX_PEERS];
  bool used_[MAX_PEERS] = {false};
  // Above every sequence number sent to any peer so far: where a new peer's
  // numbers start, so a peer dropped and found again never sees its numbers
  // go backwards.
  uint32_t seqFloor_ = 0;
};

}  // namespace wireless_can
