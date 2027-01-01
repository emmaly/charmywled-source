# Charmy for WLED

Optional Charmy support for WLED lights. A usermod, compiled into WLED 16.0.1 with one
patch, to its update page, that links a light to a Twitch channel, so that the channel's Charmy
([ch.army](https://ch.army)) can control it and react to it, as far as its owner allows.
It is not made or endorsed by the WLED project.

This repository holds the source code of each released version: one commit and one
tag for each, such as `v0.4.0`. Issues and pull requests are not taken here. For help, or
to report a problem, ask on [Discord](https://ch.army/discord).

It is tested on lights with an ESP32-C3 and up to 250 LEDs. Other chips and longer strips are
not tested.

## Use it

1. Get the firmware from this repository's releases, or make it: `go run ./cmd/build`.
   That needs Go, git, and podman, and writes to `dist/`.
2. In WLED, open Config, Security & Updates, Manual OTA Update, and choose the file
   for the light's chip. Settings and presets stay. Stock WLED goes back on the same way.
3. Open `http://<light>/charmy` and press Connect.

Charmy is off until then: no connection, and no memory used for one.

## Update a light

Open Config, Security & Updates, Manual OTA Update on the light. From 0.4.0 on, that page
says which Charmy version is newest and installs it with one button. Your browser gets the
file from this repository's `firmware` branch, so it needs the internet. A light on an older
version needs 0.4.0 by manual upload first.

If the light has a settings PIN, use that path and not "Update WLED" on the main page, where
WLED does not accept the PIN.

## Before you give a light away

Hold the light's button for over 10 seconds and let go, or use Factory reset under "Give this
light away" on `http://<light>/charmy`, which also unlinks it on Charmy. Either is made to erase
the Wi-Fi password, presets, and Charmy link from the chip, and to keep only the LED setup. It is
done, within a minute, when the Wi-Fi network `WLED-AP` (password `wled1234`) appears. Do not
unplug the light before that.

The reset in 0.4.0 has not been tested on a light yet, so check it: plug the light into a computer
and run `go run ./cmd/giveaway -port <port>`, which reads the whole chip and looks for what you
name. It needs `esptool`. Or erase the whole chip over USB with `esptool erase_flash`, and install
the firmware again.

## What is here

| Path | What |
|---|---|
| `usermod/` | The usermod. `agent` is the connection, `tls` wraps BearSSL, `page` serves `/charmy`, `apply` changes the lights, `store` keeps settings, `wledlists` reads WLED's lists, `reset` finishes a factory reset |
| `usermod/core/` | Parsing, frames, and reports: plain C++ with no Arduino |
| `coretest/` | `go test ./coretest` compiles the core with sanitizers and tests it |
| `testdata/` | Wire fixtures copied from the server's code, the authority on the protocol |
| `cmd/build` | Builds firmware from pinned sources |
| `build/wled.patch` | The change to WLED's update page |
| `cmd/publish` | Puts a tested build where the update page looks |
| `cmd/boardtest` | Sends every kind of command to a real light and checks the result |
| `cmd/giveaway` | Checks over USB that a reset light holds nothing about its owner |
| `cmd/anchors` | Writes the public roots the light trusts |

`DEPENDENCIES.md` lists the third-party code.

## License

EUPL-1.2 or later, the license of WLED. See `LICENSE`. The firmware also holds WLED, the
libraries that WLED is built with, and BearSSL, whose license is in `LICENSES/BearSSL.txt`.
`cmd/build` fetches the source of each at the version the firmware is built from.
