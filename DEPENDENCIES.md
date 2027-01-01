# Dependencies

No third-party Go modules: the tools use only the standard library. What the
firmware is built from is third-party, and each item has an entry below, written
before it lands. A version bump is a new review. `cmd/build/deps_test.go` fails
when a pin in the code has no entry here, or when a `go.sum` appears.

## Entries

### WLED

- Kind: fetched source
- Source: https://github.com/wled/WLED
- Version: v16.0.1
- Hash: commit `29b389df1c1aaec6ff53aea742d17063b985906c`, pinned in `cmd/build/main.go`
- Used by: `cmd/build`. It is the firmware that our usermod is compiled into.
- Transitive: 9 libraries and one platform, below
- Date: 2026-12-24
- What was checked: only the parts the usermod touches (web server handlers, PIN,
  presets, names, update). It was not read in full: Emmaly already runs WLED in the
  house, and this is its released source. We change only its update page, with
  `build/wled.patch`. License EUPL-1.2.
- Why it is worth it: it is the product.

### WLED's own build inputs

- Kind: fetched by PlatformIO from WLED's `platformio.ini`
- Source: tasmota/platform-espressif32 2024.06.00 (Arduino core 2.0.18, ESP-IDF 4.4.8)
  with its toolchain, esptool, SCons, and mklittlefs packages; NeoPixelBus,
  IRremoteESP8266, ESPAsyncWebServerWLED, AsyncTCP, AsyncMqttClient, QuickEspNow,
  esp_dmx, AnimatedGIF, GifDecoder, arduinoFFT; and the npm packages of WLED's web page build
- Hash: none of ours. WLED pins them by version, tag, or commit, and
  `package-lock.json` holds the npm hashes.
- Used by: `cmd/build`, in a container that sees only the build's own folders
- Reviewed by: nobody. They are what WLED's released firmware is built from.
- Date: 2026-12-24
- What was checked: the npm install scripts are off in our container.

### BearSSL

- Kind: fetched source
- Source: https://www.bearssl.org/bearssl-0.6.tar.gz
- Version: 0.6
- Hash: SHA-256 `6705bba1714961b41a728dfc5debbe348d2966c117649392f8c8139efc83ff14`,
  pinned in `cmd/build/main.go`
- Transitive: 0
- Used by: `usermod/tls.cpp`, for TLS 1.2 to the server. The framework's own TLS
  cannot do it.
- Date: 2026-12-24
- What was checked: all 78 files that the linker keeps, about 18,000 lines. No
  network, process, file, or environment access, and no code that runs at load. No
  flaw found that a hostile server can reach with our settings: TLS 1.2, ECDHE
  with AES-GCM or ChaCha20, no renegotiation, RSA of 2048 bits or more. The tarball
  matches the `v0.6` tag. The compiled forms of the handshake and certificate
  bytecode were not checked against their sources, and curve and AES tables were not
  recomputed. License MIT.
- Fixes since 0.6: none reaches this configuration. `7bea48e` (2026) fixes an
  out-of-bounds write in CBC suites, which we do not use. Never turn on a CBC suite
  without moving to it.
- Known limits: no revocation checks, and the clock comes from plain SNTP.
- Why it is worth it: TLS is not something to write ourselves, and the alternative
  is to rebuild the ESP32 framework.

### node base image

- Kind: container image
- Source: docker.io/library/node, `22-bookworm`
- Hash: `sha256:43ec2f95b8038531965a53e6f0ac513eaf732ca2e94684e3f68f8720884201a7`,
  pinned in `build/Containerfile`
- Used by: `cmd/build`. WLED's build runs Node.js, and PlatformIO runs on its Python.
- Date: 2026-12-24
- What was checked: an official image. `python3-venv` comes from Debian's signed
  repositories and is not pinned.

### PlatformIO

- Kind: Python packages
- Source: https://pypi.org
- Version: platformio 6.1.17, the version WLED pins, and its 22 dependencies
- Hash: a SHA-256 for each in `build/requirements.txt`, which pip enforces
- Transitive: 22
- Used by: `cmd/build`, only in the container
- Reviewed by: nobody. It is a build tool with a deep tree, kept in the container.
- Date: 2026-12-24
- What was checked: versions and hashes only
- Why it is worth it: WLED builds with nothing else.

### Public root certificates

- Kind: fetched data
- Source: the system's `ca-certificates`, read by `cmd/anchors`
- Hash: the SHA-256 fingerprint of each root, pinned in `cmd/anchors/main.go`
- Used by: `usermod/anchors.cpp`, the only authorities a light trusts
- Date: 2026-12-24
- What was checked: the two Google roots against https://pki.goog. The others are the
  copies in Mozilla's store.
