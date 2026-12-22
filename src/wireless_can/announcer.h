// This device's side of the HELLO exchange: when to broadcast a HELLO, and
// the headers of everything it sends. Every peer broadcasts a HELLO at boot
// and once a second, and answers a new or restarted peer at once, so the
// link is up within milliseconds (docs/firmware.md, "HELLO"; WirelessCAN's
// Gateway::poll_air). The boards send FRAMES only to peers they've had a
// HELLO from, so even a monitor must say hello.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/protocol.h"

namespace wireless_can {

constexpr uint64_t HELLO_INTERVAL_US = 1000000;

struct AnnouncerConfig {
  uint32_t networkId = 0;
  // Random at each boot (the adapter takes it from the hardware RNG).
  uint16_t bootId = 0;
  Role role = Role::Monitor;
  // This device's DroneCAN node ID; 0 for a monitor without one.
  uint8_t nodeId = 0;
  uint8_t swMajor = 0;
  uint8_t swMinor = 0;
};

class Announcer {
public:
  // `nowUs` starts the uptime. The first HELLO is due at once.
  void begin(const AnnouncerConfig &config, uint64_t nowUs);
  // Takes effect from the next packet; sends a HELLO at once.
  void setNetworkId(uint32_t networkId);

  // A peer appeared or restarted: send a HELLO now rather than at the next
  // second.
  void helloSoon() { soon_ = true; }

  // Writes a HELLO into `out` if one is due, and returns its length (to
  // broadcast), or 0.
  size_t poll(uint64_t nowUs, uint8_t (&out)[MAX_PAYLOAD]);
  // When the next HELLO is due (now or in the past if it already is).
  uint64_t nextDueUs() const;

  // The header of the next packet sent, of either kind, numbering it.
  Header nextHeader(Kind kind, uint64_t timeUs);

private:
  bool due(uint64_t nowUs) const;

  AnnouncerConfig config_;
  uint64_t startedUs_ = 0;
  uint64_t lastHelloUs_ = 0;
  bool sentHello_ = false;
  bool soon_ = false;
  uint16_t seq_ = 0;
};

}  // namespace wireless_can
