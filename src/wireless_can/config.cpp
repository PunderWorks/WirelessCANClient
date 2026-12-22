#include "wireless_can/config.h"

namespace wireless_can {

namespace {

// Null, or big enough for one entry.
template <typename Ring>
bool storageOk(const void *storage, size_t bytes) {
  return storage == nullptr || bytes >= Ring::bytesFor(1);
}

}  // namespace

Error checkConfig(const Config &c) {
  if (c.mode == Mode::Off) {
    return Error::None;
  }
  if (c.mode != Mode::Monitor && c.mode != Mode::Node && c.mode != Mode::Gateway) {
    return Error::BadConfig;
  }
  bool keySet = false;
  for (uint8_t b : c.key) {
    keySet = keySet || b != 0;
  }
  if (c.networkId == 0 || !keySet || c.nodeId > 127 || c.batchUs > kMaxBatchUs) {
    return Error::BadConfig;
  }
  if (!storageOk<MonitorRing>(c.monitorStorage, c.monitorBytes) ||
      !storageOk<NodeRing>(c.nodeRxStorage, c.nodeRxBytes)) {
    return Error::BadConfig;
  }
  if (c.mode == Mode::Gateway &&
      (c.twaiTxPin < 0 || c.twaiRxPin < 0 || c.twaiTxPin == c.twaiRxPin ||
       c.twaiTxQueueLen == 0 || c.twaiRxQueueLen == 0)) {
    return Error::BadConfig;
  }
  if (c.taskCore < 0) {
    return Error::BadConfig;
  }
  return Error::None;
}

}  // namespace wireless_can
