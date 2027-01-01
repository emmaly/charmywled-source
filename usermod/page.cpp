#include "page.h"

#include <memory>

#include "page_html.h"
#include "reset.h"
#include "wled.h"

namespace charmy {
namespace {

const char* const kPhases[] = {"off", "unlinked", "starting", "linking", "confirm", "connecting", "connected", "refused"};
const char* const kTroubles[] = {"", "wifi", "time", "server", "certificate", "answer", "busy", "boards", "lights", "expired", "memory", "saved"};

class Page final : public AsyncWebHandler {
 public:
  Page(Agent& a, std::atomic<bool>& reset) : agent_(a), reset_(reset) {}

  bool canHandle(AsyncWebServerRequest* r) override {
    bool page = r->method() == HTTP_GET && r->url() == "/charmy";
    bool api = r->method() == HTTP_POST && r->url() == "/charmy/api";
    if (api) r->addInterestingHeader("Origin");  // the server drops the rest
    return page || api;
  }
  // The server only reads a form for a handler that says no.
  bool isRequestHandlerTrivial() override { return false; }

  void handleRequest(AsyncWebServerRequest* r) override {
    if (r->method() == HTTP_GET) {
      // No other site may put this page in a frame and borrow a click on it.
      auto* a = r->beginResponse_P(200, "text/html; charset=utf-8", kPageHtml);
      a->addHeader("Content-Security-Policy",
                   "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; "
                   "base-uri 'none'; form-action 'none'; frame-ancestors 'none'");
      a->addHeader("X-Frame-Options", "DENY");
      a->addHeader("Referrer-Policy", "no-referrer");
      a->addHeader("Cache-Control", "no-cache");
      r->send(a);
      return;
    }
    if (!SameOrigin(r->host().c_str(), r->header("Origin").c_str())) return Say(r, 403, "{\"error\":\"origin\"}");
    String act = Arg(r, "do");
    if (act == "pin") checkSettingsPIN(Arg(r, "pin").c_str());
    if (strlen(settingsPIN) && !correctPIN) return Say(r, 401, "{\"error\":\"pin\"}");
    bool ok = true;
    if (act == "log") return ShowLog(r);
    if (act != "status" && act != "pin") {
      lastEditTime = millis();
      ok = Do(r, act);
    }
    Show(r, ok);
  }

 private:
  static String Arg(AsyncWebServerRequest* r, const char* name) {
    auto* p = r->getParam(String(name), true);
    return p ? p->value() : String();
  }

  bool Do(AsyncWebServerRequest* r, const String& act) {
    if (act == "connect") return agent_.StartLink();
    if (act == "cancel") return agent_.CancelLink();
    if (act == "keep") return agent_.KeepLink();
    if (act == "reset") return AskForReset() && (reset_ = true);
    if (act == "disconnect") return agent_.Disconnect();
    if (act == "on") return agent_.Switch(true);
    if (act == "off") return agent_.Switch(false);
    if (act == "server") return agent_.SetServer(Arg(r, "server").c_str());
    if (act == "allow") {
      long rows = Arg(r, "rows").toInt(), max = Arg(r, "max").toInt();
      return rows >= 0 && rows < 256 && max >= 1 && max <= 100 && agent_.Allow(rows, max, Arg(r, "name").c_str());
    }
    return false;
  }

  void Show(AsyncWebServerRequest* r, bool ok) {
    Status s;
    agent_.Get(s);
    char b[1024];
    Writer w(b, sizeof b);
    w.Raw("{\"ok\":").Raw(ok ? "true" : "false");
    w.Raw(",\"phase\":").Str(kPhases[static_cast<int>(s.phase)], 16);
    w.Raw(",\"trouble\":").Str(kTroubles[static_cast<int>(s.trouble)], 16);
    w.Raw(",\"channel\":").Str(s.settings.channel, 32);
    w.Raw(",\"newChannel\":").Str(s.newChannel, 32);
    w.Raw(",\"code\":").Str(s.code, 16).Raw(",\"url\":").Str(s.url, kMaxUrl);
    w.Raw(",\"server\":").Str(s.settings.server, 71);
    w.Raw(",\"name\":").Str(s.settings.name, 32).Raw(",\"wledName\":").Str(serverDescription, 32);
    w.Raw(",\"rows\":").Num(s.settings.rows).Raw(",\"max\":").Num(s.settings.maxBri);
    w.Raw(",\"pin\":").Raw(strlen(settingsPIN) ? "true" : "false").Raw("}");
    Say(r, w.Ok() ? 200 : 500, w.Ok() ? b : "{}");
  }

  // [[seconds ago, operation, value, name, refusal], ...], the newest first.
  void ShowLog(AsyncWebServerRequest* r) {
    Done log[kLog];
    int n = agent_.Log(log);
    std::unique_ptr<char[]> b(new char[2560]);
    Writer w(b.get(), 2560);
    w.Raw("[");
    for (int i = 0; i < n; i++) {
      const Done& d = log[i];
      char name[33] = "";
      if (d.op == Op::Fx && d.value >= 0 && d.value < strip.getModeCount()) extractModeName(d.value, JSON_mode_names, name, 32);
      if (d.op == Op::Pal && d.value >= 0 && d.value < 256) extractModeName(d.value, JSON_palette_names, name, 32);
      w.Raw(i ? ",[" : "[").Num((millis() - d.at) / 1000).Raw(",").Str(OpKey(d.op), 16).Raw(",").Num(d.value);
      w.Raw(",").Str(name, 32).Raw(",").Str(RefusalCode(d.refusal), 16).Raw("]");
    }
    w.Raw("]");
    Say(r, 200, w.Ok() ? b.get() : "[]");
  }

  static void Say(AsyncWebServerRequest* r, int code, const char* body) {
    auto* a = r->beginResponse(code, "application/json", body);
    a->addHeader("Cache-Control", "no-store");
    r->send(a);
  }

  Agent& agent_;
  std::atomic<bool>& reset_;
};

}  // namespace

void ServePage(Agent& agent, std::atomic<bool>& reset) { server.addHandler(new Page(agent, reset)); }

}  // namespace charmy
