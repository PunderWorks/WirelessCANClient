# WirelessCANClient

[![CI](https://github.com/PunderWorks/WirelessCANClient/actions/workflows/ci.yml/badge.svg)](https://github.com/PunderWorks/WirelessCANClient/actions/workflows/ci.yml)

Join a [WirelessCAN](https://github.com/PunderWorks/WirelessCAN) network from an ESP32. WirelessCAN
boards carry CAN frames over ESP-NOW between bus segments that have no wire between them, such as
a droid's removable dome. This library does the same in software, so an ESP32 can join the network
without CAN hardware:

- **Node**: run a full [PunderCAN](https://github.com/PunderWorks/PunderCAN) DroneCAN node over the
  air.
- **Gateway**: bridge the ESP32's own CAN bus (TWAI) to the air, as a WirelessCAN board does.
- **Monitor**: receive every frame on the network, with link statistics, for logging.

It owns the ESP32's ESP-NOW callbacks, so it doesn't run alongside
[WCBClient](https://github.com/greghulette/WCBClient) on the same device. It never sets the MAC.

## Status

**Complete, but not yet run on hardware.** Everything is in: wire protocol v2 (a shared key and a
SipHash-2-4 tag on every packet, checked byte for byte against WirelessCAN's golden packets),
discovery, the gateway's forwarding rules and loop detection (checked by a simulated network
ported from the board firmware), and the ESP32 adapter. The adapter compiles for the ESP32-S3
and C3, but nobody has run it on a bench yet. The protocol is specified in WirelessCAN's
[docs/firmware.md](https://github.com/PunderWorks/WirelessCAN/blob/main/docs/firmware.md)
("Wire protocol" and "Client library"), and this library's design is in
[docs/design.md](docs/design.md).

## Use

Add it to `lib_deps` with a tag, for example
`https://github.com/PunderWorks/WirelessCANClient.git#v0.2.0`. Start Wi-Fi first (any mode):
ESP-NOW rides its channel, and the library never changes the channel. Then:

```cpp
#include <wireless_can/esp32/wireless_can.h>

static wireless_can::WirelessCan wcan;
static uint8_t monitorStorage[wireless_can::MonitorRing::bytesFor(256)];

wireless_can::Config config;
config.mode = wireless_can::Mode::Monitor;  // or Node, or Gateway (with TWAI pins)
config.networkId = 0x5EED0001;              // the same on every member, never 0
memcpy(config.key, key, 16);                // the network's 128-bit key, never all zero
config.monitorStorage = monitorStorage;
config.monitorBytes = sizeof monitorStorage;
wcan.begin(config);
```

In node and gateway modes, `WirelessCan` is a `punder_can::CanBus`, so a PunderCAN node runs on it
as it would on `Esp32TwaiBus`. See [examples/](examples/) for a node, a monitor and a gateway.

A node needs only the radio: no CAN transceiver and no TWAI pins. It sends and receives like any
other member, but forwards nothing. Its frames reach every gateway, which puts them on its bus, and
every other air node directly. It hears every bus once. It suits small boards that hang off the
droid with no wire to a bus, such as lights or a periscope.

The device can keep its own soft AP (for a web page or firmware updates), and turn it on and off
while the library runs. Start the AP on the network's channel: ESP-NOW and the AP share the radio,
so they share a channel.

## Development

```
pio test -e native    # unit tests, no hardware
scripts/coverage.sh   # the same, with a coverage report in coverage/ (needs gcovr)
```

`test/vectors/packets.json` is a copy of WirelessCAN's `protocol/vectors/packets.json`. When the
protocol changes there, copy the new file over it and run `python3 scripts/make_golden_header.py`
to regenerate `test/test_protocol/golden_packets.h`. Don't edit the header by hand.

What changed in each release is in [CHANGELOG.md](CHANGELOG.md). A version bump brings its
entry (CI checks), and `python3 -m unittest scripts/test_changelog.py` tests the checker.

See [AGENTS.md](AGENTS.md) for the rules.

## License

MIT. See [LICENSE](LICENSE).
