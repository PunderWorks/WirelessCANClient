# Changelog

What's changed in each WirelessCANClient release, newest first. Each entry is
also that release's notes: the GitHub release page shows it.

A version bump has to bring its entry: CI fails a PR when `library.json` names
a version with no dated entry here. Every entry is a release: there's no
"Unreleased" section, and the PR that bumps the version writes its entry. See
"Releases" in `AGENTS.md`.

## [0.2.0](https://github.com/PunderWorks/WirelessCANClient/releases/tag/v0.2.0) - 2026-12-22

No API changes: update the tag in `lib_deps` to `#v0.2.0`. Still not run on hardware.

### Added
- **Your soft AP can come and go while the library runs.** Turn it on (`WIFI_AP_STA`) for a web page or a firmware update and off again (`WIFI_STA`), or switch to and from `WIFI_AP`: ESP-NOW follows the mode. Start the AP on the network's channel, since the two share the radio. Joining a router moves the radio to the router's channel and takes the device off the network. (#18)
- **`examples/node`**: a PunderCAN node over the air with no CAN hardware, for boards like lights or a periscope. CI now builds node mode for the S3 and C3. (#18)
- **Air nodes in the simulated network tests.** Gateways find them by role and node ID. Their frames reach every bus and every other air node exactly once. They hear every bus once, and two of them talk with no gateway. (#18)

### Fixed
- **ESP-NOW no longer stops sending if the Wi-Fi mode changes after `begin()`.** It used to pick its interface once at `begin()`, so switching to or from AP-only left it on an interface that no longer existed. (#18)

## [0.1.0](https://github.com/PunderWorks/WirelessCANClient/releases/tag/v0.1.0) - 2026-12-21

The first release. Everything is in, but it hasn't been run on hardware yet, so expect fixes in 0.1.x after the first bench run.

### Added
- **Three ways to join a WirelessCAN network from an ESP32**, through one `WirelessCan` class and its `Config`:
  - **Node**: a PunderCAN `CanBus` whose frames go over ESP-NOW, so an ESP32 with no CAN hardware runs a full DroneCAN node.
  - **Gateway**: bridges the ESP32's own CAN bus (TWAI) to the air, with the boards' forwarding rules (split horizon and loop detection).
  - **Monitor**: a ring of received frames that your loop pulls from, plus link statistics for each peer.

  `examples/monitor` and `examples/gateway` show each one. (#13)
- **A background task carries the network**, so a loop that stalls for seconds doesn't drop the device off it. The task does the receiving, discovery, HELLOs and forwarding. Your loop only calls `send`, `receive`, `readMonitor` and `stats`. (#13)
- **Wire protocol v2**, shared with the WirelessCAN boards:
  - A network ID and a 16-byte key.
  - A SipHash-2-4 tag on every packet.
  - Sequence numbers per receiver that refuse replays and a restarted peer's old boot.

  The tests match WirelessCAN's golden packets byte for byte. (#5, #10)
- **Discovery**: peers find each other with ANNOUNCE and HELLO, with no MAC configured anywhere. The peer table holds 6. A peer that has been offline for over 30 s gives up its place to a newcomer. (#10, #11)
- **Forwarding that matches the boards**. Our tests replay every scenario of the board firmware's simulated-network test. (#6, #11)
- **`checkConfig()`** catches a bad `Config` before `begin()`: network ID 0, an all-zero key, a node ID over 127, a gateway without two distinct TWAI pins, and more. (#13)

### Notes
- **Before `begin(Mode::Gateway)`, end anything else that holds the TWAI driver** (an `Esp32TwaiBus`, say), or `begin()` returns `Error::Twai`. The other modes never touch TWAI. (#15)
- **WirelessCAN and WCBClient don't run at the same time.** `begin()` registers the ESP-NOW callbacks itself, and `end()` leaves ESP-NOW usable for WCBClient. The library never sets the MAC, and it leaves Wi-Fi setup to your application. (#2, #13)
- Needs PunderCAN v0.11.0. (#12)
