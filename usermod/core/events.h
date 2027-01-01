// Turns what the light shows, looked at on every loop, into events.
#pragma once
#include "wire.h"

namespace charmy {

enum class Origin : uint8_t { Local, Command, Sync };
// What changes the light by itself now. A playlist leaves no preset only when
// someone else changed the light, so power is still told during one.
enum class Hush : uint8_t { None, Playlist, All };
enum class Press : uint8_t { None, Short, Double, Long };
enum class Told : uint8_t { On, Off, Bri, Color, Fx, Preset, Button, kCount };

struct Event {
  Told kind;
  Origin origin;
  char cmd[kMaxId + 1];  // with Origin::Command
  int32_t now, before;   // percent, 0xRRGGBB, or ID; for a button, its ID and a Press
};
// Returns the length written, or 0 when it does not fit.
size_t WriteEvent(char* b, size_t cap, const Event& e, uint32_t seq);

// What the light is set to, not a frame of an effect or of a fade.
struct Look {
  uint8_t bri;  // 0 is off
  int32_t color;
  int fx, segment;  // of the first selected segment, which color is too
  int preset;       // 0 is none
  bool operator==(const Look& o) const {
    return bri == o.bri && color == o.color && fx == o.fx && segment == o.segment && preset == o.preset;
  }
};

// Watch tells of a change once it has been still for kStillMs, so a dragged
// slider is one event. Changes that a command had a part in are the command's,
// which is what keeps two flows from starting each other forever.
class Watch {
 public:
  static constexpr uint32_t kStillMs = 500;
  static constexpr int kMost = 5;  // events of one change
  void Note(uint32_t now, Origin o, const char* cmd);  // who made the change that comes
  // Returns how many events it wrote. What is not still when a hush ends is hushed.
  int Tick(uint32_t now, const Look& look, Hush hush, Event out[kMost]);

 private:
  Look base_{}, last_{};
  uint32_t moved_ = 0, noted_ = 0;
  Origin origin_ = Origin::Local;
  char cmd_[kMaxId + 1] = "";
  bool began_ = false, known_ = false, moving_ = false;
  Hush hush_ = Hush::None, before_ = Hush::None;
};

// Presses classes the presses of one push button, by WLED's own times. A short
// one is known only after the time for a second.
class Presses {
 public:
  Press Tick(uint32_t now, bool down);

 private:
  uint32_t since_ = 0, up_ = 0;
  bool down_ = false, told_ = false, waits_ = false;
};

}  // namespace charmy
