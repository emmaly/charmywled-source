#include "reset.h"

#include <Preferences.h>
#include <esp_partition.h>
#include <nvs_flash.h>

#include "wled.h"
#include "wledlists.h"

namespace charmy {
namespace {

// kMark is a file that goes with WLED's reset. The key kMarked stays, so the key
// with no file, and none of WLED's either, means that the files were erased.
// kWiping is there from when the files are clean until all is. It holds the LED
// setup, since what is erased then is the only other place that has it.
constexpr char kMark[] = "/charmy.mark", kWiping[] = "/charmy.wiping", kConfig[] = "/cfg.json";
constexpr char kSpace[] = "charmy-led", kMarked[] = "marked", kSetup[] = "setup", kAsked[] = "wipe";
constexpr size_t kMostSetup = 3900;  // NVS holds a string of 4,000 bytes
constexpr int kTries = 3;

bool WriteFile(const char* name, const String& text) {
  File f = WLED_FS.open(name, "w");
  if (!f) return false;
  f.print(text);
  f.close();
  f = WLED_FS.open(name, "r");  // only what can be read back was written
  if (!f) return false;
  bool ok = f.readString() == text;
  f.close();
  return ok;
}

String ReadFile(const char* name) {
  File f = WLED_FS.open(name, "r");
  if (!f) return String();
  String s = f.readString();
  f.close();
  return s;
}

bool Flag(const char* key) {
  Preferences p;
  if (!p.begin(kSpace, true)) return false;
  bool on = p.getBool(key, false);
  p.end();
  return on;
}

bool SetFlag(const char* key) {
  Preferences p;
  if (!p.begin(kSpace, false)) return false;
  bool ok = p.putBool(key, true) > 0;
  p.end();
  return ok;
}

String KeptSetup() {
  Preferences p;
  String s;
  if (!p.begin(kSpace, true)) return s;
  if (p.isKey(kSetup)) s = p.getString(kSetup);
  p.end();
  return s;
}

// Forgets the one before if this one does not fit, so an old setup never comes
// back in its place.
void KeepSetup(const String& s) {
  Preferences p;
  if (!p.begin(kSpace, false)) return;
  if (s.length() > kMostSetup || p.putString(kSetup, s) != s.length()) {
    p.remove(kSetup);
    Serial.println("Charmy: this LED setup is too large to keep through a reset by the button");
  }
  p.end();
}

// The LED part of WLED's settings, with nothing about its owner: no presets on
// the buttons, no outputs to other devices, and no free text.
bool ReadSetup(String& setup) {
  if (!requestJSONBufferLock(JSON_LOCK_CFG_SER)) return false;
  StaticJsonDocument<192> only;
  for (const char* k : {"led", "com", "btn", "relay"}) only["hw"][k] = true;
  WaitForLeds();
  if (WLED_FS.exists(kConfig) && readObjectFromFile(kConfig, nullptr, pDoc, &only)) {
    JsonObject hw = (*pDoc)["hw"];
    JsonArray ins = hw["led"]["ins"];
    for (int i = static_cast<int>(ins.size()) - 1; i >= 0; i--) {
      int type = ins[i]["type"] | 0;
      if (type >= TYPE_VIRTUAL_MIN && type <= TYPE_VIRTUAL_MAX) ins.remove(i);
      else ins[i].as<JsonObject>().remove("text");
    }
    for (JsonObject b : hw["btn"]["ins"].as<JsonArray>()) b.remove("macros");
    if (ins.size()) serializeJson(*pDoc, setup);
  }
  releaseJSONBufferLock();
  return true;
}

// Erases every sector and reads it back. A format leaves the old bytes for
// anyone with a cable.
bool EraseFiles() {
  const esp_partition_t* part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
  if (!part) return false;
  WLED_FS.end();
  bool ok = true;
  for (size_t at = 0; at < part->size; at += SPI_FLASH_SEC_SIZE) {
    uint32_t b[64];
    ok = esp_partition_erase_range(part, at, SPI_FLASH_SEC_SIZE) == ESP_OK && ok;
    for (size_t i = 0; i < SPI_FLASH_SEC_SIZE; i += sizeof b) {
      ok = esp_partition_read(part, at + i, b, sizeof b) == ESP_OK && ok;
      for (uint32_t v : b) ok = ok && v == UINT32_MAX;
    }
    delay(1);
  }
  return WLED_FS.begin(true) && ok;
}

// Charmy's link and settings, and the chip's own copy of the Wi-Fi password.
bool EraseKeys() {
  nvs_flash_deinit();
  bool ok = nvs_flash_erase() == ESP_OK;
  return nvs_flash_init() == ESP_OK && ok;
}

template <typename F>
bool Try(F step) {
  for (int i = 0; i < kTries; i++)
    if (step()) return true;
  return false;
}

// Each part may be stopped by a power cut, and the next start goes on: before
// kWiping is written there are still no files, and after it, it says so.
bool Wipe(bool files, String setup) {
  Serial.println("Charmy: finishing a factory reset");
#if WLED_WATCHDOG_TIMEOUT > 0
  WLED::instance().disableWatchdog();
#endif
  // WLED writes new files if this fails, so their absence would not say it again.
  bool ok = true;
  if (files) ok = Try([] { return SetFlag(kAsked); }) && Try(EraseFiles) && Try([&] { return WriteFile(kWiping, setup); });
  ok = ok && Try(EraseKeys);
  if (!ok) {
    Serial.println("Charmy: the storage could not be erased");
    return false;
  }
  if (setup.length()) {
    Try([&] { return WriteFile(kConfig, setup); });
    KeepSetup(setup);
  }
  if (WriteFile(kMark, "1")) SetFlag(kMarked);
  WLED_FS.remove(kWiping);
  delay(100);
  ESP.restart();
  return false;
}

}  // namespace

bool FinishReset() {
  if (!WLED_FS.totalBytes()) return !Flag(kAsked);  // no files to go by
  if (WLED_FS.exists(kWiping)) return Wipe(false, ReadFile(kWiping));
  bool config = WLED_FS.exists(kConfig), gone = !config && !WLED_FS.exists("/wsec.json") && !WLED_FS.exists(kMark);
  if (Flag(kAsked) || (gone && Flag(kMarked))) {
    // The kept one first: after a try that failed, the files hold WLED's defaults.
    String setup = KeptSetup();
    if (!setup.length() && config) ReadSetup(setup);
    return Wipe(true, setup);
  }
  // New here, or someone deleted the mark.
  if ((WLED_FS.exists(kMark) || WriteFile(kMark, "1")) && !Flag(kMarked)) SetFlag(kMarked);
  return true;
}

bool AskForReset() { return SetFlag(kAsked); }

bool KeepLedSetup() {
  String setup;
  if (!ReadSetup(setup)) return false;
  if (!setup.length() || setup == KeptSetup()) return true;
  WaitForLeds();
  KeepSetup(setup);
  return true;
}

}  // namespace charmy
