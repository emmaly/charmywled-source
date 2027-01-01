#include "store.h"

#include <Preferences.h>

#include "wledlists.h"

namespace charmy {
namespace {
constexpr char kSpace[] = "charmy";
void Get(Preferences& p, const char* key, char* to, size_t cap) {
  if (!p.isKey(key) || !p.getString(key, to, cap)) to[0] = 0;
}
bool Put(Preferences& p, const char* key, const char* v) {
  if (*v) return p.putString(key, v) > 0;
  return !p.isKey(key) || p.remove(key);
}
}  // namespace

void Load(Settings& s) {
  s = Settings();
  Preferences p;
  if (p.begin(kSpace, true)) {
    Get(p, "server", s.server, sizeof s.server);
    Get(p, "token", s.token, sizeof s.token);
    Get(p, "channel", s.channel, sizeof s.channel);
    Get(p, "light", s.light, sizeof s.light);
    Get(p, "name", s.name, sizeof s.name);
    s.rows = p.getUChar("rows", 0);
    s.maxBri = p.getUChar("maxbri", 100);
    s.on = p.getBool("on", false);
    p.end();
  }
  if (s.maxBri < 1 || s.maxBri > 100) s.maxBri = 100;
  if (!GoodServer(s.server)) strcpy(s.server, kDefaultServer);
}

bool Save(const Settings& s) {
  Preferences p;
  if (!p.begin(kSpace, false)) return false;
  // A write may be cut short. A token that is being forgotten goes first, so it is
  // never left beside another server; then permissions, so a new token never has
  // more than its owner allowed.
  WaitForLeds();
  bool ok = (*s.token || Put(p, "token", "")) && p.putUChar("rows", s.rows) && p.putUChar("maxbri", s.maxBri) && p.putBool("on", s.on) &&
            Put(p, "server", strcmp(s.server, kDefaultServer) ? s.server : "") && Put(p, "name", s.name) &&
            Put(p, "channel", s.channel) && Put(p, "light", s.light) && Put(p, "token", s.token);
  p.end();
  return ok;
}

bool GoodServer(const char* s) {
  size_t n = 0;
  for (; s[n] && s[n] != ':'; n++) {
    char c = s[n];
    if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '-' && c != '.') return false;
  }
  if (n < 1 || n > 63 || s[0] == '.' || s[0] == '-') return false;
  if (!s[n]) return true;
  size_t d = strspn(s + n + 1, "0123456789");
  if (d < 1 || d > 5 || s[n + 1 + d]) return false;
  long port = atol(s + n + 1);
  return port >= 1 && port <= 65535;
}

}  // namespace charmy
