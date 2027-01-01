#include "events.h"

#include <cstring>

namespace charmy {
namespace {
struct Named { const char *kind, *now, *before; };
constexpr Named kTold[] = {{"turned_on", "bri", nullptr}, {"turned_off", "bri", nullptr}, {"bri_changed", "bri", "prev_bri"},
                           {"color_changed", "color", "prev_color"}, {"fx_changed", "fx", "prev_fx"},
                           {"preset_applied", "preset", nullptr}, {"button", "btn", nullptr}};
static_assert(sizeof kTold / sizeof kTold[0] == static_cast<size_t>(Told::kCount), "a name for each");
constexpr const char* kOrigins[] = {"local", "command", "sync"};
constexpr const char* kPresses[] = {"", "short", "double", "long"};

int Percent(uint8_t bri) {
  int p = (bri * 100 + 127) / 255;
  return bri && !p ? 1 : p;
}

void Value(Writer& w, const char* key, int32_t v, bool color) {
  w.Raw(",\"").Raw(key).Raw("\":");
  if (!color) { w.Num(v); return; }
  char hex[10] = "\"#000000\"";
  for (int i = 0; i < 6; i++) hex[7 - i] = "0123456789abcdef"[v >> (4 * i) & 15];
  w.Raw(hex);
}
}  // namespace

size_t WriteEvent(char* b, size_t cap, const Event& e, uint32_t seq) {
  const Named& n = kTold[static_cast<int>(e.kind)];
  bool color = e.kind == Told::Color;
  Writer w(b, cap);
  w.Raw("{\"type\":\"event\",\"kind\":\"").Raw(n.kind).Raw("\",\"seq\":").Num(seq);
  w.Raw(",\"origin\":\"").Raw(kOrigins[static_cast<int>(e.origin)]).Raw("\"");
  if (e.origin == Origin::Command) w.Raw(",\"cmd\":").Str(e.cmd, kMaxId);
  Value(w, n.now, e.now, color);
  if (n.before) Value(w, n.before, e.before, color);
  if (e.kind == Told::Button) w.Raw(",\"press\":\"").Raw(kPresses[e.before]).Raw("\"");
  w.Raw("}");
  return w.Ok() ? w.Len() : 0;
}

void Watch::Note(uint32_t now, Origin o, const char* cmd) {
  noted_ = now;
  known_ = true;
  if (o == Origin::Command) {
    strncpy(cmd_, cmd, kMaxId);
    origin_ = o;
  } else if (origin_ != Origin::Command) origin_ = o;
}

int Watch::Tick(uint32_t now, const Look& look, Hush hush, Event out[kMost]) {
  if (hush > hush_) hush_ = hush;
  if (!(look == last_) || hush < before_) {
    last_ = look;
    moved_ = now;
    moving_ = true;
  }
  before_ = hush;
  bool still = now - moved_ >= kStillMs;
  if (!began_) {  // what it shows once it has started is what changes count from
    if (!moving_) { moving_ = true; moved_ = now; return 0; }
    if (!still) return 0;
    began_ = true;
    base_ = look;
  }
  if (!still || (known_ && now - noted_ < kStillMs)) return 0;
  int n = 0;
  if (moving_ && (hush_ == Hush::None || (hush_ == Hush::Playlist && !look.preset))) {
    auto tell = [&](Told k, int32_t v, int32_t before) {
      out[n] = Event{k, origin_, "", v, before};
      if (origin_ == Origin::Command) memcpy(out[n].cmd, cmd_, sizeof cmd_);
      n++;
    };
    int bri = Percent(look.bri), was = Percent(base_.bri);
    if (bri && !was) tell(Told::On, bri, 0);
    else if (!bri && was) tell(Told::Off, was, 0);
    else if (bri != was && hush_ == Hush::None) tell(Told::Bri, bri, was);
    if (look.segment == base_.segment && hush_ == Hush::None) {  // else another one is looked at now
      if (look.color != base_.color) tell(Told::Color, look.color, base_.color);
      if (look.fx != base_.fx) tell(Told::Fx, look.fx, base_.fx);
    }
    if (look.preset && look.preset != base_.preset) tell(Told::Preset, look.preset, 0);
  }
  base_ = look;
  moving_ = known_ = false;
  origin_ = Origin::Local;
  hush_ = hush;
  return n;
}

Press Presses::Tick(uint32_t now, bool down) {
  constexpr uint32_t kBounce = 50, kLong = 600, kDouble = 350;
  if (down) {
    if (!down_) { down_ = true; told_ = false; since_ = now; }
    if (told_ || now - since_ <= kLong) return Press::None;
    told_ = true;
    waits_ = false;
    return Press::Long;
  }
  if (down_) {
    down_ = false;
    if (told_ || now - since_ < kBounce) return Press::None;
    if (waits_) { waits_ = false; return Press::Double; }
    waits_ = true;
    up_ = now;
    return Press::None;
  }
  if (!waits_ || now - up_ <= kDouble) return Press::None;
  waits_ = false;
  return Press::Short;
}

}  // namespace charmy
