// WLED's presets, effects, and palettes, one at a time, for the report.
#pragma once
#include <FS.h>

#include "core/presets.h"

namespace charmy {

class Lists final : public Source {
 public:
  void Start();
  void End();  // closes the file
  bool Next(List l, Entry& e) override;

 private:
  fs::File file_;
  PresetScanner scan_;
  char buf_[256];
  size_t have_ = 0, at_ = 0;
  int next_[4] = {};
};

const char* WledVersion();
bool HasPreset(Lists& l, int id);  // reads the file, so not from the loop
bool Online();  // by Wi-Fi or by wire
// Waits, but not for long, until no LED data is on its way out: reading or
// writing flash during that shows as wrong colors on an ESP32-C3.
void WaitForLeds();

}  // namespace charmy
