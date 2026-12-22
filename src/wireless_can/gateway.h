// A gateway: one wired segment's link to the air (WirelessCAN docs/firmware.md,
// "Forwarding rules"; src/core/src/gateway.rs).
//
// - Frames from the wire go to the air.
// - Frames from the air go to the wire, never back to the air (split
//   horizon).
// - The device's own node sends to both.
// - Echoes are dropped, so a second gateway on the same wire (a wiring fault)
//   can't loop. Two short histories decide what an echo is (loop_detect.h):
//   - from the wire, a frame this gateway put there from the air, or one it
//     still has queued from the air (another gateway got there first: the
//     queued copy is cancelled);
//   - from the air, a frame this gateway sent to the air (its own frame came
//     back), or one it already has from a different peer.
//
// The air side (discovery, HELLO/ANNOUNCE, batching, sealing) is a Station
// with the gateway role, reached through air(). Single-threaded, like the
// Station.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/frame.h"
#include "wireless_can/loop_detect.h"
#include "wireless_can/station.h"
#include "wireless_can/wire_queue.h"

namespace wireless_can {

// Counters since start. They wrap.
struct GatewayStats {
  StationStats air;
  // Frames from the air dropped because the wire queue was full.
  uint32_t wireTxDropped = 0;
  // Echoes dropped: frames seen again where they shouldn't be, which means
  // another gateway is on this wire.
  uint32_t loopSuspect = 0;
};

// Receives the frames from the air that the gateway accepts for the wire:
// the device's own node, which TWAI can't show the frames this gateway
// transmits.
class NodeSink {
public:
  virtual void onNodeFrame(const ReceivedFrame &rf) = 0;

protected:
  ~NodeSink() = default;
};

class Gateway final : private StationListener {
public:
  // config.role is ignored: always Role::Gateway.
  Gateway(const StationConfig &config, uint64_t nowUs);
  Gateway(const Gateway &) = delete;
  Gateway &operator=(const Gateway &) = delete;

  // A frame received from the local bus. Returns false if it was dropped as
  // an echo.
  bool onWireFrame(const Frame &frame, uint64_t nowUs);
  // A frame from this device's own node: TWAI doesn't hear its own frames, so
  // it goes to the wire and the air.
  void sendOwn(const Frame &frame, uint64_t nowUs);
  // An ESP-NOW payload received from `mac`. Accepted frames are queued for
  // the wire and, if `node` isn't null, handed to it.
  void onAirPacket(const Mac &mac, const uint8_t *payload, size_t len, int8_t rssiDbm,
                   uint64_t nowUs, NodeSink *node = nullptr);
  // The next frame to put on the local bus; false if none. Call when the
  // TWAI can take one (keep at most one in its transmit buffer, so priority
  // order holds).
  bool nextWireFrame(uint64_t nowUs, Frame &out);
  bool hasWireFrames() const { return !wire_.empty(); }

  // The air side: pollAir(), onAirSent(), takeRemoved(), nextDeadline(),
  // peers(), peerMissing().
  Station &air() { return station_; }
  const Station &air() const { return station_; }

  GatewayStats stats() const;

private:
  void onAirFrame(const ReceivedFrame &rf) override;
  void onSentToAir(const Frame *frames, size_t count, uint64_t nowUs) override;

  static StationConfig asGateway(StationConfig c);

  Station station_;
  WireQueue wire_;
  // Frames put on the wire from the air, tagged with their peer's index.
  History putOnWire_;
  // Frames sent to the air.
  History sentToAir_;
  // The node to hand accepted frames to during onAirPacket().
  NodeSink *node_ = nullptr;
  uint32_t loopSuspect_ = 0;
};

}  // namespace wireless_can
