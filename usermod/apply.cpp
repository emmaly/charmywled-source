#include "apply.h"

#include "wledlists.h"


namespace charmy {
namespace {

// WLED changes its state in its web server's task too, with this lock held.
class JsonLock {
 public:
  JsonLock() : ok_(requestJSONBufferLock(JSON_LOCK_PRESET_LOAD)) {}
  ~JsonLock() { if (ok_) releaseJSONBufferLock(); }
  explicit operator bool() const { return ok_; }

 private:
  bool ok_;
};

bool Selected(const Segment& s) { return s.isActive() && s.isSelected(); }

// An empty list in a place leaves that color as it is.
void AddColors(JsonObject seg, const Command& c) {
  if (c.color[0] < 0 && c.color[1] < 0 && c.color[2] < 0) return;
  JsonArray all = seg.createNestedArray("col");
  for (int32_t v : c.color) {
    JsonArray one = all.createNestedArray();
    for (int shift = 16; v >= 0 && shift >= 0; shift -= 8) one.add(v >> shift & 255);
  }
}

bool AnySelected() {
  for (size_t i = 0; i < strip.getSegmentsNum(); i++)
    if (Selected(strip.getSegment(i))) return true;
  return false;
}

// A transition for one change is put back when it ends. One of no length, or
// one for a change that changed nothing, never starts, so never ends.
void KeepTransition() {
  if (transitionActive) return;
  strip.setTransition(transitionDelay);
  jsonTransitionOnce = false;
}

// Without a fade of its own, a change must not take one that is still running.
void OwnTransition() {
  strip.setTransition(transitionDelay);
  jsonTransitionOnce = false;
}

bool HasPalette(int id) {
  if (id < FIXED_PALETTE_COUNT) return true;
  return id <= WLED_CUSTOM_PALETTE_ID_BASE && WLED_CUSTOM_PALETTE_ID_BASE - id < static_cast<int>(customPalettes.size());
}

bool TakesOn(Op op) { return op == Op::Color || op == Op::Fx || op == Op::Pal || op == Op::Preset; }

// Turns the light on at the brightness it had.
void AddOn(JsonObject root, int maxPercent) {
  root["on"] = true;
  root["bri"] = Capped(briLast ? briLast : 128, maxPercent);
}

bool HasEffect(int id) {
  char name[8];
  return id < strip.getModeCount() && extractModeName(id, JSON_mode_names, name, 7) && strcmp(name, "RSVD");
}

}  // namespace

Refusal Lights::Do(const Command& c, uint8_t rows, int maxPercent) {
  if (light_) Light();  // what the last command still had to do comes first
  // A flash turns on a light that is off, which is for the power row to allow.
  if (c.op == Op::Flash && !bri && !(rows >> Power & 1)) return Refusal::NotAllowed;
  if (c.op == Op::Fx && !HasEffect(c.fx)) return Refusal::NotFound;
  if ((c.op == Op::Fx || c.op == Op::Pal) && c.pal >= 0 && !HasPalette(c.pal)) return Refusal::NotFound;
  Refusal r = Refusal::None;
  {
    JsonLock lock;
    if (!lock) return Refusal::Busy;
    mine_ = true;
    if (c.op == Op::Flash) r = Flash(c, maxPercent);
    // What the light showed before a flash is what the others change.
    else if (flash_.On()) PutBack();
    if (c.on == 1 && !bri && !(rows >> Power & 1) && TakesOn(c.op)) r = Refusal::NotAllowed;
    else if (c.op != Op::Flash && c.op != Op::Preset) r = Simple(c, maxPercent);
    mine_ = false;
  }
  return c.op == Op::Preset && r == Refusal::None ? Preset(c, maxPercent) : r;
}

Refusal Lights::Simple(const Command& c, int maxPercent) {
  // Nothing to do. WLED would cut short a fade that is running.
  if ((c.op == Op::On && bri) || (c.op == Op::Off && !bri)) return Refusal::None;
  Refusal r = Refusal::None;
  JsonObject root = pDoc->to<JsonObject>();
  if (c.fade >= 0) root[F("tt")] = (c.fade + 50) / 100;
  bool seg = false;
  switch (c.op) {
    case Op::On:
    case Op::Off:
    case Op::Toggle: {
      bool on = c.op == Op::On || (c.op == Op::Toggle && !bri);
      if (on) AddOn(root, maxPercent);
      else root["on"] = false;
      break;
    }
    case Op::Bri:
      root["on"] = true;
      root["bri"] = Capped(ToByte(c.bri), maxPercent);
      break;
    case Op::Color:
      AddColors(root.createNestedObject("seg"), c);
      seg = true;
      break;
    case Op::Fx: {
      JsonObject s = root.createNestedObject("seg");
      s["fx"] = c.fx;
      s["fxdef"] = true;  // its own defaults, if this is not the effect that runs
      for (int i = 0; i < kSets; i++)
        if (c.set[i] >= 0 && i < Check1) s[kSetKeys[i]] = c.set[i];
        else if (c.set[i] >= 0) s[kSetKeys[i]] = c.set[i] == 1;  // WLED takes no number here
      if (c.pal >= 0) s["pal"] = c.pal;
      AddColors(s, c);
      seg = true;
      break;
    }
    case Op::Pal:
      root.createNestedObject("seg")["pal"] = c.pal;
      seg = true;
      break;
    default: r = Refusal::Unsupported;
  }
  if (seg && !AnySelected()) r = Refusal::Failed;
  if (c.on == 1 && !bri && TakesOn(c.op)) AddOn(root, maxPercent);
  if (r == Refusal::None) {
    // No-notify: lights that follow this one by WLED's sync do not change.
    uint16_t running = strip.getTransition();
    bool once = jsonTransitionOnce;
    updated_ = false;
    OwnTransition();
    deserializeState(root, CALL_MODE_NO_NOTIFY);
    if (updated_) {
      KeepTransition();
    } else {  // nothing changed, so a fade that is running goes on
      strip.setTransition(running);
      jsonTransitionOnce = once;
    }
  }
  return r;
}

// The network task has looked the preset up.
Refusal Lights::Preset(const Command& c, int maxPercent) {
  bool own = c.fade >= 0 || c.on == 1;
  if (own) {
    JsonLock lock;
    if (!lock) return Refusal::Busy;
    WaitForLeds();
    if (!readObjectFromFileUsingId(getPresetsFileName(), c.preset, pDoc)) return Refusal::NotFound;
    JsonObject root = pDoc->as<JsonObject>();
    own = root["win"].isNull() && root[F("playlist")].isNull();
    if (own) Load(root, c, maxPercent);
  }
  if (!own) {
    OwnTransition();
    applyPreset(c.preset, CALL_MODE_NO_NOTIFY);
    handlePresets();  // now, not on the next loop, so the next command comes after it
    if (c.on == 1) {
      light_ = maxPercent;
      lightAt_ = millis();
    }
  }
  return Refusal::None;
}

// Applies a preset that was read, with what the command adds to it: a preset has
// a transition time of its own, and may have been saved with the light off.
void Lights::Load(JsonObject root, const Command& c, int maxPercent) {
  unloadPlaylist();
  root.remove("ps");  // as WLED does, so a preset cannot load another
  if (c.fade >= 0) root[F("tt")] = (c.fade + 50) / 100;
  if (c.on == 1) {
    uint8_t own = root["bri"] | 0;
    if (!own && !bri) AddOn(root, maxPercent);
    else root["on"] = true;
  }
  OwnTransition();
  deserializeState(root, CALL_MODE_NO_NOTIFY, c.preset);
  currentPreset = c.preset;
  KeepTransition();
}

Refusal Lights::Flash(const Command& c, int maxPercent) {
  // A nightlight changes the light by itself, and someone may be falling asleep.
  if (nightlightActive || !AnySelected()) return Refusal::Failed;
  if (flash_.On() && !Showing()) PutBack();
  if (!flash_.On()) {
    was_.clear();
    for (size_t i = 0; i < strip.getSegmentsNum(); i++) {
      const Segment& s = strip.getSegment(i);
      if (Selected(s)) was_.push_back({static_cast<uint8_t>(i), s.mode, s.colors[0], 0});
    }
    briWas_ = bri;
    briLastWas_ = briLast;
    presetWas_ = currentPreset;
    bri_ = Capped(bri ? bri : briLast ? briLast : 128, maxPercent);
  }
  strip.suspend();
  strip.waitForIt();
  strip.setTransition(0);
  for (Was& w : was_) w.now = strip.getSegment(w.segment).setColor(0, c.color[0]).setMode(FX_MODE_STATIC).colors[0];
  strip.resume();
  bri = bri_;
  stateChanged = true;
  stateUpdated(CALL_MODE_NO_NOTIFY);
  strip.setTransition(transitionDelay);
  flash_.Start(millis(), c.ms);
  changed_ = ended_ = false;
  return Refusal::None;
}

// Whether the light still shows the flash, so nobody has changed it since.
bool Lights::Showing() const {
  if (bri != bri_) return false;
  for (const Was& w : was_) {
    if (w.segment >= strip.getSegmentsNum()) return false;
    const Segment& s = strip.getSegment(w.segment);
    if (!s.isActive() || s.mode != FX_MODE_STATIC || s.colors[0] != w.now) return false;
  }
  return true;
}

// What someone changed during the flash stays, and the rest is put back. A preset
// may have set the flash's own Solid, so a segment it colored is all the preset's.
void Lights::PutBack() {
  bool all = Showing();
  uint8_t preset = all ? presetWas_ : currentPreset;
  flash_.Stop();
  strip.suspend();
  strip.waitForIt();
  strip.setTransition(0);
  for (const Was& w : was_) {
    if (w.segment >= strip.getSegmentsNum()) continue;
    Segment& s = strip.getSegment(w.segment);
    if (!s.isActive()) continue;
    bool ours = s.colors[0] == w.now;
    if (ours) s.setColor(0, w.color);
    if (s.mode == FX_MODE_STATIC && (ours || !preset)) s.setMode(w.mode);
  }
  strip.resume();
  bool dim = bri == bri_;
  if (dim) bri = briWas_;
  stateChanged = true;
  // Lights that follow this one were told of the change with the flash in it.
  stateUpdated(all ? CALL_MODE_NO_NOTIFY : CALL_MODE_DIRECT_CHANGE);
  if (dim) briLast = briLastWas_;
  else if (!bri) briLast = briWas_ ? briWas_ : briLastWas_;  // turned off by hand
  currentPreset = preset;
  strip.setTransition(transitionDelay);
}

void Lights::Tick() {
  if (!loop_) loop_ = xTaskGetCurrentTaskHandle();
  if (light_ && millis() - lightAt_ > 100) Light();
  if (!flash_.On()) return;
  if (changed_.exchange(false) && !Showing()) ended_ = true;
  if (!ended_ && !flash_.Over(millis()) && !nightlightActive) return;
  JsonLock lock;
  if (!lock) return;  // the next loop tries again
  mine_ = true;
  PutBack();
  mine_ = false;
}

// Turns on what a preset left off. That is a little later, since WLED may have
// had to wait before it applied the preset.
void Lights::Light() {
  if (bri) { light_ = 0; return; }
  JsonLock lock;
  if (!lock) return;
  JsonObject root = pDoc->to<JsonObject>();
  AddOn(root, light_);
  light_ = 0;
  mine_ = true;
  deserializeState(root, CALL_MODE_NO_NOTIFY);
  mine_ = false;
}

Look Lights::Now() const {
  int id = strip.getFirstSelectedSegId();
  const Segment& s = strip.getSegment(id);
  Look l{bri, static_cast<int32_t>(s.colors[0] & 0xffffff), s.mode, id, currentPreset};
  if (!flash_.On()) return l;
  l.bri = briWas_;
  l.preset = presetWas_;
  for (const Was& w : was_) {
    if (w.segment != id) continue;
    l.color = w.color & 0xffffff;
    l.fx = w.mode;
  }
  return l;
}

void Lights::Changed() {
  // WLED also changes its state from its web server's task, not always with the
  // lock held. Only the loop's own calls can be from a command.
  if (xTaskGetCurrentTaskHandle() == loop_ && mine_) updated_ = true;
  else changed_ = true;
}

}  // namespace charmy
