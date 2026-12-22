// What WirelessCan::begin() takes, and the checks that need no hardware.
// Plain C++, so the checks are tested natively; the ESP32 adapter
// (esp32/wireless_can.h) adds the ones that ask the chip (Wi-Fi, cores,
// priorities). See docs/design.md, "Public API".
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wireless_can/frame.h"
#include "wireless_can/monitor_ring.h"
#include "wireless_can/spsc_ring.h"

namespace wireless_can {

enum class Mode : uint8_t { Off, Monitor, Node, Gateway };

// The frames for, and from, the application's DroneCAN node.
using NodeRing = SpscRing<Frame>;

struct Config {
  Mode mode = Mode::Off;
  // 0 is refused (BadConfig): it means "unset".
  uint32_t networkId = 0;
  // Copied into the task; the library never prints it. All zero is refused.
  uint8_t key[16] = {0};
  // 0: the channel Wi-Fi is on. Otherwise it must be that channel: the
  // library never changes it.
  uint8_t channel = 0;

  // Sent in ANNOUNCE and HELLO: 0 (no node, as for a monitor) or 1 to 127.
  uint8_t nodeId = 0;
  uint8_t swMajor = 0;
  uint8_t swMinor = 0;

  // Caller storage that the task writes (PSRAM is fine; nothing touches it
  // from an ISR). Null means none. Storage too small for one entry is
  // refused.
  // Every frame received over the air: MonitorRing::bytesFor(n).
  void *monitorStorage = nullptr;
  size_t monitorBytes = 0;
  // DroneCAN frames for the application's node (Node and Gateway):
  // NodeRing::bytesFor(n). Without it, receive() never has a frame.
  void *nodeRxStorage = nullptr;
  size_t nodeRxBytes = 0;

  // Gateway only. TWAI uses PunderCAN's punderworksTiming() (1 Mbit/s, 80 %
  // sample point) and accepts every frame. The driver must be free: end any
  // Esp32TwaiBus first (begin() returns Error::Twai otherwise). Other modes
  // never touch TWAI.
  int twaiTxPin = -1;
  int twaiRxPin = -1;
  uint32_t twaiTxQueueLen = 32;
  uint32_t twaiRxQueueLen = 64;
  // The batching window for frames going to the air.
  uint32_t batchUs = 1000;

  // The task.
  int taskCore = 0;
  unsigned taskPriority = 4;  // above Amidala's audio (3), below Wi-Fi
  // 0: the default, kDefaultTaskStackBytes.
  uint32_t taskStackBytes = 0;
};

constexpr uint32_t kDefaultTaskStackBytes = 6144;
// The longest batching window accepted.
constexpr uint32_t kMaxBatchUs = 100000;

enum class Error : uint8_t {
  None = 0,
  // Config refused: see checkConfig() and WirelessCan::begin().
  BadConfig,
  // Wi-Fi isn't started.
  NoWiFi,
  // ESP-NOW wouldn't start, or its callbacks or broadcast peer wouldn't
  // register.
  EspNow,
  // The TWAI driver wouldn't install or start (gateway). TWAI has one
  // driver: if something else holds it (an Esp32TwaiBus, say), begin()
  // returns this, so end that first.
  Twai,
  // The task, its queue or its signals couldn't be created.
  Task,
};

// The checks that need no hardware: None, or BadConfig. Mode::Off passes
// (begin() then starts nothing).
Error checkConfig(const Config &config);

}  // namespace wireless_can
