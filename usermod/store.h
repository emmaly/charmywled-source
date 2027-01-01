// What the light remembers, in the ESP32's NVS storage and never in cfg.json,
// which WLED shows to the network and lets any website change.
#pragma once
#include "core/wire.h"

namespace charmy {

constexpr char kDefaultServer[] = "ch.army";

struct Settings {
  char server[72] = "";  // host or host:port, always reached over HTTPS
  char token[kMaxToken + 1] = "";
  char channel[33] = "";
  char light[17] = "";
  char name[33 * 4] = "";  // empty: WLED's own name
  uint8_t rows = 0;        // a bit for each Row, all off at first
  uint8_t maxBri = 100;  // percent, 1 to 100
  bool on = false;
};

void Load(Settings& s);
bool Save(const Settings& s);

// Whether s can be a server: a host name or IPv4 address, and maybe a port.
bool GoodServer(const char* s);

}  // namespace charmy
