// Reads preset IDs and names from WLED's presets.json as it streams by, so the
// file is never held in memory: {"0":{},"3":{"on":true,"n":"Party",...},...}
#pragma once
#include "report.h"

namespace charmy {

class PresetScanner {
 public:
  // Takes one byte. True when e now holds a named preset, with an ID of 1 to 250.
  bool Take(char c, Entry& e);

 private:
  void Put(char c);
  void PutCode(uint32_t cp);
  char text_[sizeof(Entry::name)];  // the string being read, cut to fit
  char name_[sizeof(Entry::name)];
  size_t n_ = 0;
  int depth_ = 0, id_ = 0;
  uint16_t high_ = 0, code_ = 0;
  uint8_t hex_ = 0;
  bool in_ = false, esc_ = false, key_ = false, isName_ = false;
};

}  // namespace charmy
