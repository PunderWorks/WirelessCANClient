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

**Not usable yet.** The portable core has the wire protocol codec (checked byte for byte against
WirelessCAN's golden packets), sequence tracking, the peer table, and monitor mode's logic: the
receive pipeline, a lock-free ring of received frames, link statistics and HELLOs. Node and gateway
logic and the ESP32 adapters come next. Wire protocol v2 (a shared key and a SipHash-2-4 tag on
every packet) replaces v1 before the first release; SipHash-2-4 is in. The design is in WirelessCAN's
[docs/firmware.md](https://github.com/PunderWorks/WirelessCAN/blob/main/docs/firmware.md)
("Wire protocol" and "Client library").

## Development

```
pio test -e native    # unit tests, no hardware
scripts/coverage.sh   # the same, with a coverage report in coverage/ (needs gcovr)
```

`test/vectors/packets.json` is a copy of WirelessCAN's `protocol/vectors/packets.json`. When the
protocol changes there, copy the new file over it and run `python3 scripts/make_golden_header.py`
to regenerate `test/test_protocol/golden_packets.h`. Don't edit the header by hand.

See [AGENTS.md](AGENTS.md) for the rules.

## License

MIT. See [LICENSE](LICENSE).
