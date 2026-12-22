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

**Not usable yet.** This is the skeleton: library manifest, the protocol constants, native tests
and CI. The design is in WirelessCAN's
[docs/firmware.md](https://github.com/PunderWorks/WirelessCAN/blob/main/docs/firmware.md)
("Wire protocol" and "Client library").

## Development

```
pio test -e native    # unit tests, no hardware
```

See [AGENTS.md](AGENTS.md) for the rules.

## License

MIT. See [LICENSE](LICENSE).
