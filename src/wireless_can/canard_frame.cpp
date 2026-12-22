#include "wireless_can/canard_frame.h"

namespace wireless_can {

bool frameFromCanard(uint32_t canardId, const uint8_t *data, uint8_t len, Frame &out) {
  if ((canardId & CANARD_FLAG_ERR) != 0) {
    return false;
  }
  const bool extended = (canardId & CANARD_FLAG_EFF) != 0;
  const uint32_t id = canardId & MAX_EXTENDED_ID;
  if ((canardId & CANARD_FLAG_RTR) != 0) {
    return Frame::makeRemote(id, extended, len, out);
  }
  return Frame::makeData(id, extended, data, len, out);
}

uint32_t canardIdOf(const Frame &f) {
  uint32_t id = f.id;
  if (f.extended) {
    id |= CANARD_FLAG_EFF;
  }
  if (f.remote) {
    id |= CANARD_FLAG_RTR;
  }
  return id;
}

}  // namespace wireless_can
