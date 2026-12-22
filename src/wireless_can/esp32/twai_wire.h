// The gateway's wire: the TWAI controller carrying every frame, standard and
// extended, which PunderCAN's Esp32TwaiBus (DroneCAN frames only) can't.
// Same setup as Esp32TwaiBus (punderworksTiming(), accept-all, its queue
// lengths), and PunderCAN's BusMonitor keeps the same BusStats and handles
// bus-off the same way. Thin: no logic worth testing.
// Compiled only for ESP-IDF targets (ESP_PLATFORM).
#pragma once

#if defined(ESP_PLATFORM)

#include <driver/twai.h>
#include <punder_can/bus_monitor.h>

#include "wireless_can/frame.h"

namespace wireless_can {

class TwaiWire {
public:
  enum class State : uint8_t { kOff, kRunning, kRecovering };

  // Installs and starts the driver. False, with nothing installed, if it
  // won't.
  bool begin(int txPin, int rxPin, uint32_t txQueueLen, uint32_t rxQueueLen);
  void end();

  // Queues `f` for the bus without waiting. False if the bus isn't running
  // or the driver's queue is full.
  bool transmit(const Frame &f);
  // The next received frame, without waiting.
  bool receive(Frame &out);
  // Nothing waiting to go out: the next frame may be queued without
  // overtaking a more urgent one.
  bool idle() const;
  // Waits up to `ticks` for an alert (a frame received, the transmit queue
  // empty, an error state change). True if one came.
  bool waitAlert(uint32_t ticks);
  // Reads the controller's status into the stats and handles bus-off.
  void service(uint32_t nowMs);

  State state() const { return state_; }
  const punder_can::BusStats &stats() const { return monitor_.stats(); }

private:
  State state_ = State::kOff;
  punder_can::BusMonitor monitor_;
};

}  // namespace wireless_can

#endif  // ESP_PLATFORM
