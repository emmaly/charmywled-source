#include "wledlists.h"

#include "wled.h"

namespace charmy {

const char* WledVersion() { return versionString; }

bool Online() { return Network.isConnected(); }

void WaitForLeds() {
  for (int i = 0; i < 40 && strip.isUpdating(); i++) vTaskDelay(1);
}

void Lists::Start() {
  End();
  scan_ = PresetScanner();
  have_ = at_ = 0;
  memset(next_, 0, sizeof next_);
  WaitForLeds();
  if (WLED_FS.exists("/presets.json")) file_ = WLED_FS.open("/presets.json", "r");
}

void Lists::End() {
  if (file_) file_.close();
}

// This runs in the network task, so it reads only what WLED does not change
// while it runs. Palettes that a usermod adds come and go, and are left out.
bool Lists::Next(List l, Entry& e) {
  int& i = next_[static_cast<int>(l)];
  switch (l) {
    case List::Presets:
      while (file_) {
        while (at_ < have_) {
          if (scan_.Take(buf_[at_++], e)) return true;
        }
        WaitForLeds();
        have_ = file_.read(reinterpret_cast<uint8_t*>(buf_), sizeof buf_);
        at_ = 0;
        if (!have_ || have_ > sizeof buf_) { have_ = 0; End(); }
      }
      return false;
    case List::Effects:
      for (; i < strip.getModeCount(); i++) {
        if (!extractModeName(i, JSON_mode_names, e.name, 64) || !strcmp(e.name, "RSVD")) continue;
        e.id = i++;
        return true;
      }
      return false;
    case List::Palettes:
      if (i < FIXED_PALETTE_COUNT) {
        e.id = i++;
        if (!extractModeName(e.id, JSON_palette_names, e.name, 64)) strcpy(e.name, "?");
        return true;
      }
      if (i - FIXED_PALETTE_COUNT < static_cast<int>(customPalettes.size())) {
        int n = i++ - FIXED_PALETTE_COUNT;
        e.id = WLED_CUSTOM_PALETTE_ID_BASE - n;
        snprintf(e.name, sizeof e.name, "Custom %d", n);
        return true;
      }
      return false;
    case List::Has:
      for (; i < strip.getModeCount(); i++) {
        char text[256];
        strncpy_P(text, strip.getModeData(i), sizeof text - 1);
        text[sizeof text - 1] = 0;
        const char* at = strchr(text, '@');
        if (!at && i) continue;
        if (!at) {  // Solid, which WLED's page gives one color
          strcpy(e.name, ";!;");
          e.id = i++;
          return true;
        }
        size_t n = 0;
        for (int parts = 1; at[1 + n] && n < sizeof e.name - 1; n++)
          if (at[1 + n] == ';' && ++parts > 3) break;
        if (!n) continue;
        memcpy(e.name, at + 1, n);
        e.name[n] = 0;
        e.id = i++;
        return true;
      }
      return false;
    default: return false;
  }
}

bool HasPreset(Lists& l, int id) {
  l.Start();
  Entry e;
  bool has = false;
  while (!has && l.Next(List::Presets, e)) has = e.id == id;
  l.End();
  return has;
}

}  // namespace charmy
