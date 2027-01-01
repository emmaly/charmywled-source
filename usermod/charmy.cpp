// Charmy for WLED: a light that a Twitch streamer's Charmy can work with. Off
// until someone links it on its own page, http://<light>/charmy.
#include "agent.h"
#include "apply.h"
#include "page.h"
#include "reset.h"
#include "wled.h"

namespace {

class CharmyUsermod : public Usermod {
 public:
  void setup() override {
    stopped_ = !charmy::FinishReset();
    if (stopped_) return;
    agent_.Begin();
    Look();
    charmy::ServePage(agent_, reset_);
  }

  void loop() override {
    if (stopped_) return;
    lights_.Tick();
    uint32_t now = millis();
    if (synced_.exchange(false)) watch_.Note(now, charmy::Origin::Sync, "");
    charmy::Command c;
    uint8_t rows;
    int most;
    if (agent_.Take(c, rows, most)) {
      charmy::Look before = lights_.Now();
      charmy::Refusal r = lights_.Do(c, rows, most);
      agent_.Answer(c, r);
      // One that changed nothing, or a flash, has no part in a change near it. WLED
      // may apply a preset a little later.
      if (r == charmy::Refusal::None && (c.op == charmy::Op::Preset || !(lights_.Now() == before))) watch_.Note(now, charmy::Origin::Command, c.id);
    }
    charmy::Hush hush = nightlightActive ? charmy::Hush::All : currentPlaylist >= 0 ? charmy::Hush::Playlist : charmy::Hush::None;
    charmy::Event e[charmy::Watch::kMost];
    int n = watch_.Tick(now, lights_.Now(), hush, e);
    for (int i = 0; i < n; i++) agent_.Tell(e[i]);

    if (now - looked_ < 1000) return;
    looked_ = now;
    Look();
    if (saved_.exchange(false) && !charmy::KeepLedSetup()) saved_ = true;
    if (reset_) Reset(now);
  }

  // Only looks on: WLED still does what the button is set to do.
  bool handleButton(uint8_t b) override {
    if (stopped_) return false;
    uint8_t type = buttons[b].type;
    if (b >= sizeof presses_ / sizeof presses_[0] || (type != BTN_TYPE_PUSH && type != BTN_TYPE_PUSH_ACT_HIGH && type != BTN_TYPE_TOUCH)) return false;
    charmy::Press p = presses_[b].Tick(millis(), isButtonPressed(b));
    if (p == charmy::Press::None) return false;
    charmy::Event e{};
    e.kind = charmy::Told::Button;
    e.now = b;
    e.before = static_cast<int32_t>(p);
    agent_.Tell(e);
    return false;
  }

  void addToJsonInfo(JsonObject& root) override {
    if (stopped_) return;
    charmy::Status s;
    agent_.Get(s);
    static const char* const say[] = {"Off", "Not linked", "Linking", "Linking", "Linking", "Connecting", "Connected", "Link ended"};
    JsonObject u = root["u"];
    if (u.isNull()) u = root.createNestedObject("u");
    JsonArray a = u.createNestedArray("Charmy");
    a.add(String("<a href=\"/charmy\" target=\"_blank\">") + say[static_cast<int>(s.phase)] + "</a>");
  }

  void onStateChange(uint8_t mode) override {
    if (mode == CALL_MODE_NOTIFICATION) synced_ = true;
    lights_.Changed();
  }

  // WLED calls this when it saves its settings. Nothing of Charmy's goes there.
  void addToConfig(JsonObject&) override { saved_ = true; }

  void onUpdateBegin(bool begin) override { if (!stopped_) agent_.Hold(begin); }

 private:
  // The reset is certain by now. Ends the link on the server first, if that does
  // not take long.
  void Reset(uint32_t now) {
    if (!ending_) {
      ending_ = true;
      resetAt_ = now;
      agent_.CancelLink();
      agent_.Disconnect();
      return;
    }
    if (!agent_.Ending() || now - resetAt_ > 15000) ESP.restart();
  }

  void Look() {
    charmy::Seen s;
    memset(&s, 0, sizeof s);  // it is compared as bytes
    strlcpy(s.name, serverDescription, sizeof s.name);
    s.leds = strip.getLengthTotal();
    s.lists = presetsModifiedTime * 31 + strip.getModeCount() * 1009 + customPalettes.size();
    agent_.Look(s);
  }

  charmy::Agent agent_;
  charmy::Lights lights_;
  charmy::Watch watch_;
  charmy::Presses presses_[32];  // a button's ID is at most 31
  std::atomic<bool> synced_{false};
  std::atomic<bool> saved_{true}, reset_{false};
  bool stopped_ = false, ending_ = false;
  uint32_t looked_ = 0, resetAt_ = 0;
};

CharmyUsermod charmyUsermod;

}  // namespace

REGISTER_USERMOD(charmyUsermod);
