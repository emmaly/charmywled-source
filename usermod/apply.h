// Carries out commands on WLED. Everything here runs in WLED's own loop, but
// for Changed.
#pragma once
#include <atomic>
#include <vector>

#include "core/control.h"
#include "core/events.h"
#include "wled.h"

namespace charmy {

class Lights {
 public:
  Refusal Do(const Command& c, uint8_t rows, int maxPercent);
  void Tick();     // ends a flash that is over
  void Changed();  // WLED's state changed, from any task
  Look Now() const;  // what the light is set to, which a flash only covers

 private:
  struct Was {
    uint8_t segment, mode;
    uint32_t color, now;  // before, and in the flash
  };
  Refusal Flash(const Command& c, int maxPercent);
  Refusal Simple(const Command& c, int maxPercent);
  Refusal Preset(const Command& c, int maxPercent);
  void Load(JsonObject root, const Command& c, int maxPercent);
  bool Showing() const;
  void PutBack();
  void Light();

  FlashTime flash_;
  std::vector<Was> was_;
  uint8_t bri_ = 0, briWas_ = 0, briLastWas_ = 0, presetWas_ = 0;
  int light_ = 0;         // the highest percent to turn on at, when that is still to do
  uint32_t lightAt_ = 0;
  bool ended_ = false;    // someone changed the light during the flash
  bool updated_ = false;  // whether a command changed anything
  bool mine_ = false;     // used only in the loop's task
  std::atomic<TaskHandle_t> loop_{nullptr};
  std::atomic<bool> changed_{false};
};

}  // namespace charmy
