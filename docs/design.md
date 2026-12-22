# WirelessCANClient design

The wire protocol, forwarding rules, discovery and loop detection are specified in WirelessCAN's
[docs/firmware.md](https://github.com/PunderWorks/WirelessCAN/blob/main/docs/firmware.md), shared
with the board firmware. This document covers what's specific to the library: how it's built,
which thread does what, its public API, and what Amidala, its first user, needs from it.

## Decisions

| Decision | Who, when |
|---|---|
| Wire protocol v2: a 128-bit network key, a SipHash-2-4 tag on every packet, peers discovered rather than listed by MAC. v1 never shipped, so there's no compatibility path. | Jessica, 2026-12-21 |
| Amidala is the body gateway, so gateway mode is needed from the start. Forwarding runs in its own FreeRTOS task, independent of Amidala's loop. | Jessica, 2026-12-21 |
| WCB and WirelessCAN never run at once on one device, "for now". The library registers the ESP-NOW callbacks itself. | Jessica, 2026-12-21 |
| 80 % line-coverage floor on `src/`, checked in CI. | Jessica, 2026-12-21 |
| One background task in every mode, not only gateway (see [Threads](#threads)). | Library, agreed with Amidala, 2026-12-21 |
| Settings change through `end()` then `begin()`, not individual setters. | Library, agreed with Amidala, 2026-12-21 |
| `begin()` returns `BadConfig` for network ID 0 or an all-zero key, since `Config` uses those to mean "unset". The boards refuse them too (WirelessCAN #20). | WirelessCAN, 2026-12-21 |

## Layers

- **Portable core** (`src/wireless_can/*.{h,cpp}`): codec, SipHash, peers and sequence tracking,
  the forwarding queues and loop detection, and the monitor ring. Plain C++14 with no Arduino or
  ESP-IDF headers, tested natively under AddressSanitizer and UndefinedBehaviorSanitizer. Two
  classes compose them, ported from WirelessCAN's `gateway.rs` and checked by a port of its
  simulated network test:
  - `Station`: the air side in any role. It verifies and decodes packets, runs discovery, sends
    ANNOUNCE and HELLO, batches frames and seals a copy for each online peer. Accepted frames go
    to a `StationListener` as `ReceivedFrame`s. Monitor mode (role Monitor, listener = the monitor
    ring) and node mode (role AirNode, listener = the node's receive ring) use it alone.
  - `Gateway`: a `Station` with the gateway role, plus the wire queue, split horizon and loop
    detection. Frames for the device's own node go to a `NodeSink`.
- **ESP32 adapter** (`src/wireless_can/esp32/`, compiled only for the chip): ESP-NOW, TWAI, the
  task, and the public `WirelessCan` class. Thin, with no logic worth testing. It reuses PunderCAN's
  `punderworksTiming()` for TWAI.

## Threads

Three contexts touch the library on the device:

| Context | What it does | Waits on |
|---|---|---|
| **Wi-Fi task** (ESP-IDF, core 0, high priority) | The ESP-NOW receive callback copies each packet (MAC, RSSI, bytes) into a FreeRTOS queue and returns. The send callback counts acknowledgements. | Nothing |
| **WirelessCAN task** (ours; core 0, priority 4 by default) | Takes packets from that queue and TWAI frames from the driver: verifies tags, runs discovery and sequence rules, sends ANNOUNCE and HELLO, forwards, batches FRAMES, and fills the rings. Blocks when there's nothing to do. | The packet queue, TWAI, and a wake-up from `send()` |
| **The application's loop** (Arduino, core 1) | `send()` and `receive()` for its own node, `readMonitor()`, `stats()`, `begin()` and `end()`. | Never on the network |

A task in every mode, rather than only in gateway mode, because in v2 a peer that stops sending
HELLOs goes offline after 3 s. If the loop sent them, a stalled loop would take even a monitor or
an air node off the network. It also keeps SipHash out of the Wi-Fi task.

**What crosses between them:**
- **Wi-Fi task to our task:** a FreeRTOS queue of raw packets. If it's full, the packet is dropped
  and counted.
- **Our task to the loop:**
  - the monitor ring (`MonitorRing`): one writer and one reader, drop-oldest, in caller storage;
  - the node's receive ring: the same kind, with an overflow counter;
  - stats (`SeqLock`).
- **The loop to our task:** the node's send ring. `send()` returns false when it's full, and the
  node offers the frame again on its next flush, as with TWAI.

**Atomics.** On the ESP32-S3 (built with `-mdisable-hardware-atomics`) and the ESP32-C3 (no atomic
instructions), ESP-IDF implements `std::atomic` in software, each operation inside a critical
section a few cycles long. That's still fine: no context ever waits on another's work, only on a
single load, store or exchange.

## Public API (draft)

```cpp
namespace wireless_can {

enum class Mode : uint8_t { Off, Monitor, Node, Gateway };

struct Config {
  Mode mode = Mode::Off;
  uint32_t networkId = 0;         // 0 is refused (BadConfig)
  uint8_t key[16] = {0};          // copied; the library never stores or prints it. All zero is refused
  uint8_t channel = 0;            // 0: the channel Wi-Fi is already on (Amidala's soft AP)

  // Sent in ANNOUNCE and HELLO.
  uint8_t nodeId = 0;             // 0 for a monitor without a DroneCAN node
  uint8_t swMajor = 0, swMinor = 0;

  // Caller storage, any memory the task may write (PSRAM is fine; never touched from an ISR).
  void *monitorStorage = nullptr; // MonitorRing::bytesFor(n); null: no monitor ring
  size_t monitorBytes = 0;
  void *nodeRxStorage = nullptr;  // frames for the application's node (Node and Gateway)
  size_t nodeRxBytes = 0;

  // Gateway only. TWAI uses PunderCAN's punderworksTiming() (1 Mbit/s, 80 % sample point) and
  // accepts every frame; 11-bit frames are dropped in software for the node, not filtered.
  int twaiTxPin = -1, twaiRxPin = -1;
  uint32_t twaiTxQueueLen = 32, twaiRxQueueLen = 64;  // as Esp32TwaiConfig
  uint32_t batchUs = 1000;

  // The task.
  int taskCore = 0;
  unsigned taskPriority = 4;      // above Amidala's audio (3), below Wi-Fi
  uint32_t taskStackBytes = 0;    // 0: the measured default (to be measured on an S3)
};

enum class Error : uint8_t { None, BadConfig, NoWiFi, EspNow, Twai, Task };

class WirelessCan : public punder_can::CanBus {
public:
  enum class State : uint8_t { kOff, kRunning, kRecovering, kFailed };  // as Esp32TwaiBus

  // Wi-Fi must already be started, in any mode (see "What begin() expects"). Synchronous: on an
  // error, everything it set up is undone before it returns, so the application can fall back
  // to Esp32TwaiBus.
  Error begin(const Config &config);
  // Synchronous and idempotent: stops the task and waits for it to exit, uninstalls TWAI,
  // unregisters the ESP-NOW callbacks and peers, and leaves ESP-NOW usable for WCBClient.
  // Harmless twice or before begin().
  void end();

  // punder_can::CanBus. Node: to the air. Gateway: to the wire and the air. Never echoed back.
  bool send(const CanardCANFrame &frame) override;
  // The next DroneCAN (29-bit) frame for the application's node, without waiting: from the air,
  // and in gateway mode from the wire too. Standard-ID frames are forwarded but not delivered here.
  bool receive(CanardCANFrame *frame);

  State state() const;
  Mode mode() const;

  // Monitor ring: every frame received over the air, oldest first.
  size_t readMonitor(ReceivedFrame *out, size_t max);
  // Totals, per-peer link stats, ring and queue overflow counters (the node receive ring's
  // included), and in gateway mode the wire's punder_can::BusStats, the same counters as
  // Esp32TwaiBus::stats().
  bool stats(Stats &out) const;
  // The Wi-Fi station MAC in use, for display.
  void macInUse(uint8_t out[6]) const;
};

}  // namespace wireless_can
```

### What `begin()` expects

- **Wi-Fi is started, in any mode** (`WIFI_AP`, `WIFI_STA` or `WIFI_AP_STA`), and stays up until
  after `end()`. The library never changes the Wi-Fi mode or channel; ESP-NOW rides the channel
  Wi-Fi is on. If Wi-Fi isn't started, `begin()` returns `Error::NoWiFi` and changes nothing.
- On Amidala, `setup()` starts its soft AP before anything else uses the radio. When its Wi-Fi
  setting is off, Amidala starts STA-only Wi-Fi on the configured channel itself before calling
  `begin()`, as WCBClient does.
- WCB isn't running. It may have run earlier in the boot, so `begin()` re-registers its callbacks
  and reads the MAC actually in use.
- `Mode::Off` means "don't start"; an application's own enable switch maps onto it, with off meaning
  `end()`.

### Changing settings

To change any setting live, the application calls `end()`, then `begin()` with the new config.
That takes a few milliseconds, never swaps settings under a running task, and uses the same path as
switching between WirelessCAN and plain TWAI or WCB.

## What Amidala needs

Agreed with the Amidala firmware session, 2026-12-21, which reviewed the API above.

- **A drop-in for `Esp32TwaiBus`.** Amidala's node takes a `punder_can::CanBus*`, and a mode switch
  is `node.stop()`, the old bus's `end()`, the new bus's `begin()`, then `node.start(id, &bus)`.
  - It falls back to `Esp32TwaiBus` the same way. A bus that fails to start stays failed until the
    setting changes.
  - TWAI has one driver, so only one of the two buses holds it at a time.
- **Same TWAI setup** as `Esp32TwaiBus`: 1 Mbit/s and PunderWorks' 80 % sample point
  (`punderworksTiming()`), accept-all, and the same queue lengths (32 transmit, 64 receive) as
  defaults. The same states, kOff, kRunning, kRecovering and kFailed, and the same
  `punder_can::BusStats` counters, so its Network page works unchanged in gateway mode.
- **DroneCAN frames only to the node.** Amidala's node gets 29-bit frames only, as with
  `Esp32TwaiBus`. Standard-ID frames are still forwarded over the air and shown in the monitor ring.
- **The task.**
  - Core, priority and stack size are `begin()` parameters, defaulting to core 0 and priority 4.
  - It blocks rather than polls.
  - The stack size will be measured with `uxTaskGetStackHighWaterMark` on an S3 and given to
    Amidala.
- **The node's receive ring** survives a 100 ms loop stall on a busy bus. Amidala reads at most 32
  frames per loop pass and plans 1024 frames in PSRAM. Overflow is counted, not silent.
- **Wi-Fi:** see [What `begin()` expects](#what-begin-expects).
- **Settings Amidala keeps:** enable, mode (off/monitor/gateway), network ID, and the key. The key
  is write-only in its UI and left out of backups. All apply live. The library persists nothing.
- **Builds:** for the ESP32-S3 and natively. Amidala wraps all CAN code in `#if AMIDALA_HAS_CAN`.
  It builds nothing until the library has a tag, and checks the header against its wiring first.
