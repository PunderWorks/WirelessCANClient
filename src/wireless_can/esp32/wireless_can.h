// WirelessCan: the library's public class on an ESP32. A punder_can::CanBus
// for the application's node (node and gateway modes), the monitor ring, and
// the stats, with a task of its own carrying the network (docs/design.md,
// "Threads" and "Public API"). Compiled only for ESP-IDF targets.
//
// begin(), end(), send(), receive(), readMonitor(), stats(), state(),
// mode() and macInUse() are for one thread: the application's loop. One
// WirelessCan runs at a time on a device, and never alongside WCBClient.
#pragma once

#if defined(ESP_PLATFORM)

#include <atomic>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <punder_can/bus_monitor.h>
#include <punder_can/types.h>

#include "wireless_can/config.h"
#include "wireless_can/engine.h"
#include "wireless_can/esp32/twai_wire.h"
#include "wireless_can/seqlock.h"

namespace wireless_can {

struct Stats {
  Mode mode = Mode::Off;
  // The air side, gateway forwarding, and the peers.
  LinkStats link;
  // Packets the ESP-NOW callback couldn't queue for the task.
  uint32_t packetQueueDropped = 0;
  // Frames the monitor and node rings overwrote before they were read.
  uint32_t monitorDropped = 0;
  uint32_t nodeRxDropped = 0;
  // send() calls refused because the send ring was full.
  uint32_t nodeTxRefused = 0;
  // Gateway: the wire, the same counters as Esp32TwaiBus::stats().
  punder_can::BusStats wire;
  // The least free stack the task has had, in bytes (for sizing
  // Config::taskStackBytes).
  uint32_t taskStackFreeMin = 0;
};

class WirelessCan : public punder_can::CanBus {
public:
  // As Esp32TwaiBus. kRecovering: the gateway's wire is bus-off and
  // recovering (the air still works). kFailed: begin() failed; it stays so
  // until begin() or end().
  enum class State : uint8_t { kOff, kRunning, kRecovering, kFailed };

  WirelessCan() {}
  ~WirelessCan() override { end(); }
  WirelessCan(const WirelessCan &) = delete;
  WirelessCan &operator=(const WirelessCan &) = delete;

  // Starts in config.mode; Mode::Off starts nothing and returns None. Wi-Fi
  // must already be started (any mode); the library never changes its mode
  // or channel. The application may change the mode while it runs (turn a
  // soft AP on or off): ESP-NOW follows it, as long as the channel stays the
  // network's. Each begin() is a new boot to the peers. If already running,
  // it ends first. Synchronous: on an error everything it set up is undone,
  // and the state is kFailed.
  Error begin(const Config &config);
  // Stops the task and waits for it to exit, uninstalls TWAI, unregisters
  // the ESP-NOW callbacks and the peers it added, and leaves ESP-NOW itself
  // running for WCBClient. Harmless twice or before begin().
  void end();

  // punder_can::CanBus. Node: to the air. Gateway: to the wire and the air.
  // Never echoed back. False when not running in node or gateway mode, or
  // the send ring is full (the node offers it again).
  bool send(const CanardCANFrame &frame) override;
  // The next DroneCAN (29-bit data) frame for the application's node,
  // without waiting.
  bool receive(CanardCANFrame *frame);

  State state() const { return static_cast<State>(state_.load()); }
  Mode mode() const { return mode_; }

  // Up to `max` of the oldest frames received over the air.
  size_t readMonitor(ReceivedFrame *out, size_t max);
  // False if a snapshot couldn't be read (the task kept writing it).
  bool stats(Stats &out) const;
  // The MAC ESP-NOW sends from, for display (WCBClient may have changed it
  // from the factory MAC).
  void macInUse(uint8_t out[6]) const;

private:
  // One received ESP-NOW packet on its way from the Wi-Fi task to ours.
  struct RxPacket {
    uint8_t mac[6];
    int8_t rssi;
    uint8_t len;
    uint8_t data[MAX_PAYLOAD];
  };
  // The task's view, published for stats().
  struct TaskStats {
    LinkStats link;
    punder_can::BusStats wire;
    uint32_t stackFreeMin;
  };

  static constexpr size_t kPacketQueueLen = 16;
  static constexpr size_t kSendRingFrames = 64;
  static constexpr size_t kMaxAddedPeers = MAX_PEERS + 1;  // and the broadcast peer

  static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len);
  static void onSent(const esp_now_send_info_t *info, esp_now_send_status_t status);
  static void taskMain(void *self);
  static void alertMain(void *self);

  Error start(const Config &config);
  // Undoes whatever begin() set up; safe at any point of it.
  void teardown();
  void run();
  void wake();
  // Moves the library's ESP-NOW peers to the interface the current Wi-Fi
  // mode sends on, if it changed (the application turned its soft AP on or
  // off).
  void followWifiMode();
  bool ensurePeer(const uint8_t mac[6]);
  void forgetPeer(const uint8_t mac[6]);
  void sendNextPacket(uint64_t nowUs);
  void finishSend(uint64_t nowUs);
  void serviceWire(uint64_t nowUs);
  void publish(uint64_t nowUs);
  uint32_t waitTicks(uint64_t nowUs) const;

  static std::atomic<WirelessCan *> active_;
  static std::atomic<int> inCallback_;

  Mode mode_ = Mode::Off;
  std::atomic<uint8_t> state_{static_cast<uint8_t>(State::kOff)};
  // Written by the task, read by macInUse() from the loop.
  std::atomic<wifi_interface_t> ifidx_{WIFI_IF_STA};

  Engine engine_;
  TwaiWire wire_;
  MonitorRing monitor_;
  NodeRing nodeRx_;
  NodeRing nodeTx_;
  alignas(NodeRing::Slot) uint8_t sendStore_[NodeRing::bytesFor(kSendRingFrames)];
  SeqLock<TaskStats> published_;

  // Read by the ESP-NOW callbacks to wake the task.
  std::atomic<TaskHandle_t> task_{nullptr};
  // Tasks started, each giving exited_ once when it ends.
  int tasks_ = 0;
  QueueHandle_t packets_ = nullptr;
  SemaphoreHandle_t exited_ = nullptr;
  std::atomic<bool> stop_{false};
  bool callbacks_ = false;
  uint8_t txBuf_[MAX_PAYLOAD];

  // Peers this library registered with ESP-NOW, to remove at end().
  uint8_t added_[kMaxAddedPeers][6] = {};
  size_t addedCount_ = 0;

  // The packet in flight: ESP-NOW reports each send once.
  bool airBusy_ = false;
  bool airUnicast_ = false;
  uint64_t airSentUs_ = 0;
  // 0: no report; 1: acknowledged; 2: failed.
  std::atomic<uint8_t> sendReport_{0};

  std::atomic<uint32_t> packetQueueDropped_{0};
  std::atomic<uint32_t> rxForeign_{0};
  std::atomic<uint32_t> rxRejected_{0};
};

}  // namespace wireless_can

#endif  // ESP_PLATFORM
