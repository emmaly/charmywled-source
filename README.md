# Charmy for WLED

Optional Charmy support for WLED lights. A usermod, compiled into an unmodified
WLED 16.0.1, that links a light to a Twitch channel, so that the channel's Charmy
([ch.army](https://ch.army)) can control it and react to it, as far as its owner allows.
It is not made or endorsed by the WLED project.

This repository holds the source code of each released version: one commit and one
tag for each, such as `v0.3.0`. Issues and pull requests are not taken here. For help, or
to report a problem, ask on [Discord](https://ch.army/discord).

It is tested on a MagWLED-1 (ESP32-C3) with 51 LEDs. Other chips and longer strips are not
tested.

## Use it

1. Get the firmware from this repository's releases, or make it: `go run ./cmd/build`.
   That needs Go, git, and podman, and writes to `dist/`.
2. In WLED, open Config, Security & Updates, Manual OTA Update, and choose the file
   for the light's chip. Settings and presets stay. Stock WLED goes back on the same way.
3. Open `http://<light>/charmy` and press Connect.

Charmy is off until then: no connection, and no memory used for one.

## Before you give a light away

WLED's factory reset does not erase everything in this version. The link to Charmy, and the
chip's own copy of the Wi-Fi password, stay on the light. Press Disconnect on
`http://<light>/charmy`, then erase the whole chip over USB with `esptool erase_flash`, and
install the firmware again.

## What is here

| Path | What |
|---|---|
| `usermod/` | The usermod. `agent` is the connection, `tls` wraps BearSSL, `page` serves `/charmy`, `apply` changes the lights, `store` keeps settings, `wledlists` reads WLED's lists |
| `usermod/core/` | Parsing, frames, and reports: plain C++ with no Arduino |
| `coretest/` | `go test ./coretest` compiles the core with sanitizers and tests it |
| `testdata/` | Wire fixtures copied from the server's code, the authority on the protocol |
| `cmd/build` | Builds firmware from pinned sources |
| `cmd/boardtest` | Sends every kind of command to a real light and checks the result |
| `cmd/anchors` | Writes the public roots the light trusts |

`DEPENDENCIES.md` lists the third-party code.

## License

EUPL-1.2 or later, the license of WLED. See `LICENSE`. The firmware also holds WLED, the
libraries that WLED is built with, and BearSSL, whose license is in `LICENSES/BearSSL.txt`.
`cmd/build` fetches the source of each at the version the firmware is built from.
