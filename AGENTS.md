# WirelessCANClient — Agent Notes

## Purpose

A C++ library that lets an ESP32 join a WirelessCAN network: CAN frames carried over ESP-NOW
between the physical bus segments of a droid (body, dome plate, dome). WirelessCAN boards bridge
a wired CAN bus to the air; this library does the same in software, so a device with no CAN
hardware can still take part. It is the WirelessCAN counterpart of WCBClient.

Three modes (WirelessCAN `docs/firmware.md`, "Client library"):

- **Node**: `EspNowBus`, a PunderCAN `CanBus` whose frames go over the air, so any ESP32 runs a
  full PunderCAN node without CAN hardware.
- **Gateway**: TWAI plus the air with the boards' forwarding rules (split horizon, loop
  detection), so Amidala's body bus joins the network.
- **Monitor**: a pull-style ring of received frames with link statistics, for Amidala's CAN
  monitor and logs.

## The design lives in WirelessCAN

The wire protocol, forwarding rules, loop detection and this library's requirements are in
[WirelessCAN `docs/firmware.md`](https://github.com/PunderWorks/WirelessCAN/blob/main/docs/firmware.md).
Read it before changing anything here. Decisions specific to the library (threading, the public
API, what Amidala needs) are in [docs/design.md](docs/design.md): add to it rather than
re-deciding something already settled.

- **The wire protocol is shared with the board firmware** (Rust, in WirelessCAN). Change it only
  in WirelessCAN, with a version bump and updated golden vectors
  (`protocol/vectors/packets.json`, made by `protocol/vectors/make_packets.py`), then follow here.
  This library's tests must reproduce those vectors byte for byte.
- **Forwarding and loop detection must match the boards.** The reference is WirelessCAN's
  `wcan-core` (`gateway.rs`, `loop_detect.rs`, `wire_queue.rs`) and its simulated network test.
- DroneCAN types and node logic come from PunderCAN (a `library.json` dependency pinned by tag).
  Don't copy them here.

## Design principles

- **Portable core.** Packet codec, sequence tracking, peer table, batching, forwarding, loop
  detection and the monitor ring are plain C++14 with no Arduino or ESP-IDF headers, compiled and
  tested natively. The ESP-NOW and TWAI adapters stay thin, with no logic worth testing.
- **No heap after init.** Storage comes from template sizes or caller-provided buffers.
- **Pull, not callbacks, for the monitor.** Received frames go into a ring that the application
  polls from its loop.
- **The application's loop never carries the network.** A background task does the receiving,
  discovery, HELLOs and forwarding, so a loop that stalls for seconds (Amidala's does) doesn't take
  the device off the network. See [docs/design.md](docs/design.md).
- **WCB and WirelessCAN never at once** (Jessica, 2026-12-21, "for now"). On Amidala, turning one
  on turns the other off. So `begin()` registers the ESP-NOW receive and send callbacks itself,
  with no hook into WCBClient. WCB may have run earlier in the same boot, so `begin()` assumes
  nothing about ESP-NOW's state, and `end()` leaves ESP-NOW usable for WCBClient. The library
  never takes over Wi-Fi setup: the application brings Wi-Fi up (Amidala's soft AP), and ESP-NOW
  rides its channel.
- **Never set the MAC.** The library reports the MAC in use, for display only (v2 discovers peers,
  so nothing is configured by MAC). It may not be the factory MAC: WCBClient sets its own, and may
  have run earlier in the boot.
- Prefer small, focused classes and functions with clear responsibilities.

## Other repos

Separate Claude sessions work on WirelessCAN (board firmware and the protocol), PunderCAN and
Amidala (the main user of this library). Don't edit other repos from here: read them, and report
what they need to their session.

## Testing

```
pio test -e native
```

- All new logic gets unit tests in `test/`, on the native PlatformIO environment, with no
  hardware. Don't add test dependencies that need Arduino or physical devices.
- The native env builds with AddressSanitizer and UndefinedBehaviorSanitizer
  (`scripts/native_sanitizers.py`). Set `WCAN_NO_SANITIZERS=1` to build without them.
- Every bug fix gets a regression test that would have caught it.
- Coverage floor: 80 % of `src/` lines (Jessica, 2026-12-21), checked by CI's Coverage job with
  `scripts/coverage.sh --fail-under 80` (needs `pip install gcovr`). The ESP32 adapters in
  `src/wireless_can/esp32/` are left out, since they don't build natively. The floor catches
  regressions and is not a target; lowering it or growing the exclusions is Jessica's call.

## CI

`.github/workflows/ci.yml`. The only required check on `main` is `CI Result`, a final job that
passes only if every other job succeeded or was skipped. Add any new job to its `needs` list, or
that job won't block merges. Pin PlatformIO platforms by exact release URL, as PunderCAN does.

## Releases

**Every release has an entry in `CHANGELOG.md`, and that entry is its release notes**: the
GitHub release page shows it. This follows Amidala's scheme (its `scripts/changelog.py`), with the
version taken from `"version"` in `library.json`.

CI's `Changelog` job runs on every PR and fails if `library.json` names a version with no dated
entry (`python3 scripts/changelog.py check`). So a version bump brings its entry in the same PR.
Every entry is a release: there's no `## Unreleased` section (the check refuses one), so the
changelog only ever lists what shipped. Whoever bumps the version writes the entry from the PRs
since the last release (`git log --oneline vX.Y.Z..HEAD`). Lead with what a user must do (a
changed API, a new PunderCAN pin, a protocol change), then what's new, then fixes.

To cut a release:
1. Open a PR that bumps `"version"` in `library.json` and adds the entry, newest first, in the
   form `## [X.Y.Z](https://github.com/PunderWorks/WirelessCANClient/releases/tag/vX.Y.Z) - YYYY-MM-DD`.
   Use `###` headings inside it (Changed, Added, Fixed, Notes, ...), and give PR numbers.
   Write each paragraph or bullet on one line: the release page turns a line break into a break.
2. Once it lands, tag that commit and publish the release, with the notes taken from the
   changelog:
   ```
   git tag -a vX.Y.Z -m "WirelessCANClient X.Y.Z" && git push <remote> vX.Y.Z
   gh release create vX.Y.Z --repo PunderWorks/WirelessCANClient --verify-tag --title vX.Y.Z --notes-file <(python3 scripts/changelog.py notes X.Y.Z)
   ```
   Applications pin the tag (`...WirelessCANClient.git#vX.Y.Z`).
3. If you fix a typo in a published release's notes, fix it in `CHANGELOG.md` too, and
   `gh release edit vX.Y.Z --notes-file ...`, so the two agree.

## Git workflow

**All changes go through pull requests — never push directly to `main`.** History is linear:
rebase, never merge. Land PRs with `gh pr merge --rebase`. Push branches to the remote for
`PunderWorks/WirelessCANClient` (check `git remote -v`) and open PRs there.

Because PRs land by rebase, `git branch -d` and `--merged` won't recognize a landed branch.
Confirm via `git log --oneline` or `gh pr view <branch> --json state`, then
`git branch -D <branch>`.
