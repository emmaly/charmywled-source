#include "wire.h"

#include <cstring>
#include <initializer_list>

namespace charmy {
namespace {

// Reads one flat JSON object. Anything nested, escaped, or fractional is
// refused, since the hub never sends it to a light.
class Reader {
 public:
  Reader(const char* b, size_t n) : p_(b), e_(b + n) {}

  struct Value {
    enum { Str, Num, Lit } t;
    const char* s;  // Str: its bytes. Lit: the word.
    size_t n;
    int32_t num;
  };

  bool Open() { Ws(); return Eat('{'); }

  // Next reads a field. False at the end of the object or on an error; Done
  // tells them apart.
  bool Next(Value& k, Value& v) {
    Ws();
    if (first_ && Eat('}')) return End();
    if (!first_) {
      if (Eat('}')) return End();
      if (!Eat(',')) return false;
      Ws();
    }
    first_ = false;
    if (!String(k)) return false;
    Ws();
    if (!Eat(':')) return false;
    Ws();
    return Any(v);
  }
  bool Done() const { return done_; }

 private:
  void Ws() { while (p_ < e_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) p_++; }
  bool Eat(char c) { if (p_ < e_ && *p_ == c) { p_++; return true; } return false; }
  bool End() { Ws(); done_ = p_ == e_; return false; }
  bool String(Value& v) {
    if (!Eat('"')) return false;
    v.t = Value::Str;
    v.s = p_;
    while (p_ < e_ && *p_ != '"') {
      if (*p_ == '\\' || static_cast<unsigned char>(*p_) < 0x20) return false;
      p_++;
    }
    v.n = static_cast<size_t>(p_ - v.s);
    return Eat('"');
  }
  bool Any(Value& v) {
    if (p_ >= e_) return false;
    if (*p_ == '"') return String(v);
    if (*p_ == '-' || (*p_ >= '0' && *p_ <= '9')) {
      bool neg = Eat('-');
      const char* from = p_;
      int64_t x = 0;
      while (p_ < e_ && *p_ >= '0' && *p_ <= '9') {
        x = x * 10 + (*p_++ - '0');
        if (x > INT32_MAX) return false;
      }
      if (p_ == from || (p_ - from > 1 && *from == '0')) return false;
      v.t = Value::Num;
      v.num = static_cast<int32_t>(neg ? -x : x);
      return true;
    }
    for (const char* w : {"true", "false", "null"}) {
      size_t n = strlen(w);
      if (static_cast<size_t>(e_ - p_) >= n && !memcmp(p_, w, n)) {
        v.t = Value::Lit; v.s = w; v.n = n;
        p_ += n;
        return true;
      }
    }
    return false;
  }
  const char *p_, *e_;
  bool first_ = true, done_ = false;
};
using Value = Reader::Value;

bool Is(const Value& v, const char* s) { return v.t == Value::Str && v.n == strlen(s) && !memcmp(v.s, s, v.n); }

bool Copy(const Value& v, char* to, size_t cap) {  // cap counts the ending 0
  if (v.t != Value::Str || !v.n || v.n >= cap) return false;
  memcpy(to, v.s, v.n);
  to[v.n] = 0;
  return true;
}

bool GoodId(const char* s) {
  if (!*s) return false;
  for (; *s; s++) if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9'))) return false;
  return true;
}

int Hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

int32_t ReadColor(const Value& v) {  // "#rrggbb" in lower case, or -2
  if (v.t != Value::Str || v.n != 7 || v.s[0] != '#') return -2;
  int32_t c = 0;
  for (int i = 1; i < 7; i++) {
    int h = Hex(v.s[i]);
    if (h < 0) return -2;
    c = c << 4 | h;
  }
  return c;
}

struct OpName { const char* name; Op op; };
constexpr OpName kOps[] = {{"on", Op::On}, {"off", Op::Off}, {"toggle", Op::Toggle}, {"bri", Op::Bri}, {"color", Op::Color},
                           {"fx", Op::Fx}, {"pal", Op::Pal}, {"preset", Op::Preset}, {"flash", Op::Flash}};

constexpr int32_t kSetMost[kSets] = {255, 255, 255, 255, 31, 1, 1, 1};

bool In(int32_t v, int32_t lo, int32_t hi) { return v >= lo && v <= hi; }
bool OptIn(int32_t v, int32_t lo, int32_t hi) { return v == -1 || In(v, lo, hi); }

bool OptColors(const Command& c) { return c.color[0] >= -1 && c.color[1] >= -1 && c.color[2] >= -1; }

Refusal Check(const Command& c) {
  if (!In(c.ttl, 1, kMaxTtlMs)) return Refusal::BadValue;
  bool ok = true;
  switch (c.op) {
    case Op::None: return Refusal::Unsupported;
    case Op::On: case Op::Off: ok = OptIn(c.fade, 0, kMaxFadeMs); break;
    case Op::Toggle: break;
    case Op::Bri: ok = In(c.bri, 1, 100) && OptIn(c.fade, 0, kMaxFadeMs); break;
    case Op::Color: ok = OptColors(c) && (c.color[0] >= 0 || c.color[1] >= 0 || c.color[2] >= 0) && OptIn(c.fade, 0, kMaxFadeMs); break;
    case Op::Fx:
      ok = In(c.fx, 0, 255) && OptIn(c.pal, 0, 255) && OptColors(c) && OptIn(c.fade, 0, kMaxFadeMs);
      for (int i = 0; i < kSets; i++) ok = ok && OptIn(c.set[i], 0, kSetMost[i]);
      break;
    case Op::Pal: ok = In(c.pal, 0, 255) && OptIn(c.fade, 0, kMaxFadeMs); break;
    case Op::Preset: ok = In(c.preset, 1, 250) && OptIn(c.fade, 0, kMaxFadeMs); break;
    case Op::Flash: ok = c.color[0] >= 0 && In(c.ms, kMinFlashMs, kMaxFlashMs); break;
  }
  if (c.op == Op::Color || c.op == Op::Fx || c.op == Op::Pal || c.op == Op::Preset) ok = ok && OptIn(c.on, 1, 1);
  return ok ? Refusal::None : Refusal::BadValue;
}

// A field present with a wrong type or a negative number becomes -2, which no
// range holds, so it is never taken for one that was left out.
int32_t Number(const Value& v) { return v.t == Value::Num && v.num >= 0 ? v.num : -2; }

}  // namespace

const char* const kSetKeys[kSets] = {"sx", "ix", "c1", "c2", "c3", "o1", "o2", "o3"};

const char* OpKey(Op op) {
  for (const OpName& o : kOps)
    if (o.op == op) return o.name;
  return "";
}

const char* RefusalCode(Refusal r) {
  switch (r) {
    case Refusal::None: return "";
    case Refusal::NotAllowed: return "not_allowed";
    case Refusal::NotFound: return "not_found";
    case Refusal::Unsupported: return "unsupported";
    case Refusal::BadValue: return "bad_value";
    case Refusal::Busy: return "busy";
    case Refusal::Expired: return "expired";
    case Refusal::Failed: return "failed";
  }
  return "failed";
}

Kind Parse(const char* b, size_t n, HubMessage& out) {
  out = HubMessage{};
  Command& c = out.cmd;
  c.ttl = c.bri = c.fx = c.pal = c.preset = c.fade = c.ms = c.on = -1;
  for (auto& v : c.set) v = -1;
  for (auto& v : c.color) v = -1;
  if (n > kMaxToLight) return Kind::Bad;
  Reader r(b, n);
  if (!r.Open()) return Kind::Bad;
  struct { const char* key; int32_t* to; } nums[] = {
      {"ttl", &c.ttl}, {"bri", &c.bri}, {"fx", &c.fx}, {"pal", &c.pal}, {"preset", &c.preset}, {"fade", &c.fade}, {"ms", &c.ms}, {"on", &c.on}};
  bool typed = false, ping = false, command = false, id = false;
  Value k, v;
  while (r.Next(k, v)) {
    if (Is(k, "type")) {
      if (typed || v.t != Value::Str) return Kind::Bad;
      typed = true;
      ping = Is(v, "ping");
      command = Is(v, "command");
    } else if (Is(k, "id")) {
      id = Copy(v, c.id, sizeof c.id) && GoodId(c.id);
    } else if (Is(k, "op")) {
      c.op = Op::None;
      for (auto& o : kOps) if (Is(v, o.name)) c.op = o.op;
    } else if (Is(k, "color")) {
      c.color[0] = ReadColor(v);
    } else if (Is(k, "color2")) {
      c.color[1] = ReadColor(v);
    } else if (Is(k, "color3")) {
      c.color[2] = ReadColor(v);
    } else {
      for (auto& x : nums) if (Is(k, x.key)) *x.to = Number(v);
      for (int i = 0; i < kSets; i++) if (Is(k, kSetKeys[i])) c.set[i] = Number(v);
    }
  }
  if (!r.Done() || !typed) return Kind::Bad;
  if (ping) return out.kind = Kind::Ping;
  if (!command) return out.kind = Kind::Unknown;
  if (!id) return Kind::Bad;  // it cannot be answered
  out.refusal = Check(c);
  return out.kind = Kind::Command;
}

bool ParseLinkStart(const char* b, size_t n, LinkStart& out) {
  out = LinkStart{};
  if (n > kMaxLinkBody) return false;
  Reader r(b, n);
  if (!r.Open()) return false;
  Value k, v;
  while (r.Next(k, v)) {
    if (Is(k, "code") && !Copy(v, out.code, sizeof out.code)) return false;
    if (Is(k, "device") && !Copy(v, out.device, sizeof out.device)) return false;
    if (Is(k, "url") && !Copy(v, out.url, sizeof out.url)) return false;
    if (Is(k, "interval")) out.interval = Number(v);
  }
  return r.Done() && out.code[0] && out.device[0] && In(out.interval, 1, 60) &&
         (!strncmp(out.url, "https://", 8) || !strncmp(out.url, "http://", 7));
}

bool ParseLinkDone(const char* b, size_t n, LinkDone& out) {
  out = LinkDone{};
  if (n > kMaxLinkBody) return false;
  Reader r(b, n);
  if (!r.Open()) return false;
  Value k, v;
  while (r.Next(k, v)) {
    if (Is(k, "channel") && !Copy(v, out.channel, sizeof out.channel)) return false;
    if (Is(k, "channel_id") && !Copy(v, out.channelId, sizeof out.channelId)) return false;
    if (Is(k, "light") && !Copy(v, out.light, sizeof out.light)) return false;
    if (Is(k, "token") && !Copy(v, out.token, sizeof out.token)) return false;
  }
  return r.Done() && out.channel[0] && out.channelId[0] && out.light[0] && !strncmp(out.token, "cwled_", 6);
}

void Writer::Put(const char* s, size_t n) {
  if (!ok_ || n_ + n + 1 > cap_) { ok_ = false; return; }
  memcpy(b_ + n_, s, n);
  n_ += n;
  b_[n_] = 0;
}

Writer& Writer::Raw(const char* s) { Put(s, strlen(s)); return *this; }

Writer& Writer::Num(int64_t v) {
  char t[21];
  char* p = t + sizeof t;
  bool neg = v < 0;
  uint64_t u = neg ? 0 - static_cast<uint64_t>(v) : static_cast<uint64_t>(v);
  do *--p = static_cast<char>('0' + u % 10); while (u /= 10);
  if (neg) *--p = '-';
  Put(p, static_cast<size_t>(t + sizeof t - p));
  return *this;
}

Writer& Writer::Str(const char* s, size_t maxChars) {
  Put("\"", 1);
  auto u = reinterpret_cast<const unsigned char*>(s);
  for (size_t chars = 0; *u && chars < maxChars;) {
    if (*u < 0x20 || *u == 0x7f) { u++; continue; }
    size_t n = 1;
    bool good = *u < 0x80;
    if (!good) {
      n = *u >= 0xc2 && *u <= 0xdf ? 2 : (*u & 0xf0) == 0xe0 ? 3 : *u >= 0xf0 && *u <= 0xf4 ? 4 : 1;
      good = n > 1;
      for (size_t i = 1; good && i < n; i++) good = (u[i] & 0xc0) == 0x80;  // stops at the ending 0
      // Overlong forms, surrogates, and code points past U+10FFFF.
      if (good && ((*u == 0xe0 && u[1] < 0xa0) || (*u == 0xed && u[1] > 0x9f) || (*u == 0xf0 && u[1] < 0x90) ||
                   (*u == 0xf4 && u[1] > 0x8f))) good = false;
    }
    if (!good) { Put("\xef\xbf\xbd", 3); u++; }
    else {
      if (*u == '"' || *u == '\\') Put("\\", 1);
      Put(reinterpret_cast<const char*>(u), n);
      u += n;
    }
    chars++;
  }
  Put("\"", 1);
  return *this;
}

size_t WriteHello(char* b, size_t cap, const HelloInfo& h) {
  Writer w(b, cap);
  w.Raw("{\"type\":\"hello\",\"v\":1,\"usermod\":").Str(h.usermod, 32).Raw(",\"wled\":").Str(h.wled, 32);
  w.Raw(",\"chip\":").Str(h.chip, 32).Raw(",\"boot\":").Str(h.boot, 32).Raw(",\"can\":[");
  for (const OpName& o : kOps) w.Raw(o.op == Op::On ? "" : ",").Str(o.name, 16);
  w.Raw(",\"with_on\",\"turned_on\",\"turned_off\",\"bri_changed\",\"color_changed\",\"fx_changed\",\"preset_applied\",\"button\"]}");
  return w.Ok() ? w.Len() : 0;
}

size_t WritePong(char* b, size_t cap) {
  Writer w(b, cap);
  w.Raw("{\"type\":\"pong\"}");
  return w.Ok() ? w.Len() : 0;
}

size_t WriteResult(char* b, size_t cap, const char* id, Refusal r) {
  Writer w(b, cap);
  w.Raw("{\"type\":\"result\",\"id\":").Str(id, kMaxId);
  if (r == Refusal::None) w.Raw(",\"ok\":true}");
  else w.Raw(",\"ok\":false,\"code\":").Str(RefusalCode(r), 32).Raw("}");
  return w.Ok() ? w.Len() : 0;
}

}  // namespace charmy
