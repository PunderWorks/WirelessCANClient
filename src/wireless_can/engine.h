// What the library's task does, in any mode, with no hardware: a Station
// (monitor, node) or a Gateway, and the rings to the application's loop.
// The ESP32 adapter (esp32/wireless_can.h) feeds it ESP-NOW packets and TWAI
// frames, sends what it says to send, and sleeps until nextDeadline().
//
// Where frames go:
// - Every frame from the air goes to the monitor ring (drop-oldest).
// - DroneCAN (extended data) frames go to the node's receive ring
//   (drop-oldest): in node mode every one from the air; in gateway mode the
//   ones accepted for the wire, and the ones heard on the wire. Other frames
//   are still forwarded, but not given to the node, as with Esp32TwaiBus.
// - Frames from the node's send ring go to the air (node), or to the wire
//   and the air (gateway). A monitor sends no frames.
//
// Single-threaded: only the task calls it, between start() and stop(). The
// rings are the only things shared with the loop.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/canard_frame.h"
#include "wireless_can/config.h"
#include "wireless_can/gateway.h"
#include "wireless_can/station.h"

namespace wireless_can {

// One peer, as stats report it.
struct PeerInfo {
  Mac mac;
  bool hasRole = false;
  Role role = Role::Gateway;
  uint8_t nodeId = 0;
  uint32_t bootId = 0;
  int8_t rssiDbm = 0;
  bool online = false;
  uint16_t lastHeardMs = UINT16_MAX;
  PeerStats stats;
};

// The task's counters and peers at one moment. They wrap.
struct LinkStats {
  Mode mode = Mode::Off;
  StationStats air;
  // Gateway only (see GatewayStats).
  uint32_t wireTxDropped = 0;
  uint32_t loopSuspect = 0;
  // Frames not given to the node because they aren't DroneCAN (standard ID
  // or remote). They are still forwarded and in the monitor ring.
  uint32_t nodeRxIgnored = 0;
  uint8_t peerCount = 0;
  PeerInfo peers[MAX_PEERS];
};

class Engine final : private StationListener, private GatewaySink {
public:
  Engine() {}
  Engine(const Engine &) = delete;
  Engine &operator=(const Engine &) = delete;

  // Starts in config.mode, which isn't Off and passed checkConfig(), as boot
  // `bootId`. Any ring may be null. The rings must outlive the engine's use
  // of them (until stop()).
  void start(const Config &config, uint32_t bootId, MonitorRing *monitor, NodeRing *nodeRx,
             NodeRing *nodeTx, uint64_t nowUs);
  void stop();
  Mode mode() const { return mode_; }

  // An ESP-NOW payload received from `mac`.
  void onAirPacket(const Mac &mac, const uint8_t *payload, size_t len, int8_t rssiDbm,
                   uint64_t nowUs);
  // Gateway: a frame received from the local bus.
  void onWireFrame(const Frame &frame, uint64_t nowUs);
  // Moves the frames the node sent (the send ring) on their way.
  void pullOwnFrames(uint64_t nowUs);

  // The air side: see Station.
  bool pollAir(uint64_t nowUs, uint8_t (&out)[MAX_PAYLOAD], Outgoing &where);
  void onAirSent(bool acknowledged);
  bool takeRemoved(Mac &mac);
  uint64_t nextDeadline() const;

  // Gateway: the next frame for the local bus (see Gateway::nextWireFrame).
  bool nextWireFrame(uint64_t nowUs, Frame &out);
  bool hasWireFrames() const;

  LinkStats snapshot(uint64_t nowUs) const;

private:
  void onAirFrame(const ReceivedFrame &rf) override;
  void onNodeFrame(const ReceivedFrame &rf) override;
  void toNode(const Frame &f);
  Station *station();
  const Station *station() const;

  Mode mode_ = Mode::Off;
  MonitorRing *monitor_ = nullptr;
  NodeRing *nodeRx_ = nullptr;
  NodeRing *nodeTx_ = nullptr;
  uint32_t nodeRxIgnored_ = 0;
  // A Station for monitor and node modes, a Gateway for gateway mode: only
  // one is live, so they share storage.
  union Core {
    Core() {}
    ~Core() {}
    Station station;
    Gateway gateway;
  } core_;
};

}  // namespace wireless_can
