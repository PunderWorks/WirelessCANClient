// The monitor's ring of received frames: filled by the receiving side, read
// from the application's loop. When full, the oldest frame is overwritten
// and counted (SpscRing::push).
#pragma once

#include "wireless_can/received_frame.h"
#include "wireless_can/spsc_ring.h"

namespace wireless_can {

using MonitorRing = SpscRing<ReceivedFrame>;

}  // namespace wireless_can
