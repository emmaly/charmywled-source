#include "control.h"

namespace charmy {

Refusal Allowed(const Command& c, uint8_t rows) {
  auto on = [rows](Row r) { return (rows >> r & 1) != 0; };
  bool ok = false;
  switch (c.op) {
    case Op::None: return Refusal::Unsupported;
    case Op::On: case Op::Off: case Op::Toggle: case Op::Bri: ok = on(Power); break;
    case Op::Color: case Op::Pal: case Op::Flash: ok = on(Color); break;
    case Op::Fx: ok = on(Color) && (on(Strobe) || !Strobes(c.fx)); break;
    case Op::Preset: ok = on(Presets); break;
  }
  return ok ? Refusal::None : Refusal::NotAllowed;
}

bool Strobes(int fx) {
  switch (fx) {
    case 1:    // Blink: any speed, down to every other frame
    case 5:    // Random Colors: the whole light, up to 5 a second
    case 7:    // Dynamic: every LED, up to 20 a second
    case 22:   // Sparkle+: a third of the LEDs, each frame
    case 23:   // Strobe
    case 24:   // Strobe Rainbow
    case 25:   // Strobe Mega
    case 26:   // Blink Rainbow
    case 31:   // Chase Flash
    case 32:   // Chase Flash Rnd
    case 45:   // Fire Flicker: every LED, near full range, up to 25 a second
    case 57:   // Lightning
    case 68:   // Bpm: pulses up to about 4 a second
    case 78:   // Railway: every other LED trades places, over 10 times a second
    case 116:  // TV Simulator: hard cuts, up to 4 a second
      return true;
    default: return false;
  }
}

uint8_t ToByte(int percent) {
  if (percent <= 0) return 0;
  if (percent >= 100) return 255;
  return static_cast<uint8_t>((percent * 255 + 50) / 100);
}

uint8_t Capped(uint8_t bri, int maxPercent) {
  uint8_t most = ToByte(maxPercent);
  return bri > most ? most : bri;
}

bool Bucket::Take(uint32_t now) {
  if (began_) {
    uint32_t ms = now - last_;
    int64_t have = have_ + static_cast<int64_t>(ms) * rate_;
    have_ = have > most_ ? most_ : static_cast<int>(have);
  }
  began_ = true;
  last_ = now;
  if (have_ < 1000) return false;
  have_ -= 1000;
  return true;
}

}  // namespace charmy
