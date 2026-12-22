// Which peers a lookup accepts, by peer index: any, only one, or all but
// one. The forwarding rules ask "did this come from another peer?" (Except)
// or "from this peer?" (Only); WirelessCAN's Rust passes closures instead.
#pragma once

#include <stdint.h>

namespace wireless_can {

struct PeerFilter {
  enum class Mode : uint8_t { Any, Only, Except };

  Mode mode = Mode::Any;
  uint8_t peer = 0;

  static PeerFilter any() { return PeerFilter(); }
  static PeerFilter only(uint8_t p) { return PeerFilter{Mode::Only, p}; }
  static PeerFilter except(uint8_t p) { return PeerFilter{Mode::Except, p}; }

  bool accepts(uint8_t p) const {
    switch (mode) {
      case Mode::Only:
        return p == peer;
      case Mode::Except:
        return p != peer;
      case Mode::Any:
        break;
    }
    return true;
  }
};

}  // namespace wireless_can
