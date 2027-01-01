// Runs usermod/core for the Go tests in this folder. The first argument is the
// call; a message is read from stdin, and the answer goes to stdout as JSON.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "../../usermod/core/control.h"
#include "../../usermod/core/events.h"
#include "../../usermod/core/http.h"
#include "../../usermod/core/net.h"
#include "../../usermod/core/presets.h"
#include "../../usermod/core/report.h"
#include "../../usermod/core/wire.h"
using namespace charmy;

// Fake yields every ID below its list's count, with a long, awkward name.
struct Fake : Source {
  int counts[4] = {};
  int chars;
  int at[4] = {1, 0, 0, 0};
  bool Next(List l, Entry& e) override {
    int i = static_cast<int>(l), from = at[i];
    if (from >= counts[i] + (i == 0)) return false;
    at[i]++;
    e.id = from;
    int n = snprintf(e.name, sizeof e.name, "%d\"", from);
    for (int i = 0; i < chars - n && n + i * 4 + 5 <= static_cast<int>(sizeof e.name); i++) memcpy(e.name + n + i * 4, "\xf0\x9f\x92\xa1", 5);
    return true;
  }
};

int main(int argc, char** argv) {
  std::string call = argc > 1 ? argv[1] : "", in;
  for (int c; (c = getchar()) != EOF;) in.push_back(static_cast<char>(c));
  // An exact-size heap copy, so the sanitizer sees a read past the end.
  char* p = static_cast<char*>(malloc(in.size() ? in.size() : 1));
  memcpy(p, in.data(), in.size());
  char out[2048];
  if (call == "parse") {
    HubMessage m;
    const char* kinds[] = {"bad", "unknown", "ping", "command"};
    Kind k = Parse(p, in.size(), m);
    const Command& c = m.cmd;
    printf("{\"kind\":\"%s\",\"code\":\"%s\",\"id\":\"%s\",\"op\":%d,\"ttl\":%d,\"bri\":%d,\"fx\":%d,"
           "\"pal\":%d,\"preset\":%d,\"fade\":%d,\"ms\":%d,\"on\":%d,\"color\":%d,\"color2\":%d,\"color3\":%d",
           kinds[static_cast<int>(k)], RefusalCode(m.refusal), k == Kind::Command ? c.id : "", static_cast<int>(c.op), c.ttl, c.bri,
           c.fx, c.pal, c.preset, c.fade, c.ms, c.on, c.color[0], c.color[1], c.color[2]);
    for (int i = 0; i < kSets; i++) printf(",\"%s\":%d", kSetKeys[i], c.set[i]);
    putchar('}');
  } else if (call == "linkstart") {
    LinkStart s;
    if (!ParseLinkStart(p, in.size(), s)) printf("null");
    else printf("{\"code\":\"%s\",\"device\":\"%s\",\"url\":\"%s\",\"interval\":%d}", s.code, s.device, s.url, s.interval);
  } else if (call == "linkdone") {
    LinkDone d;
    if (!ParseLinkDone(p, in.size(), d)) printf("null");
    else printf("{\"channel\":\"%s\",\"channel_id\":\"%s\",\"light\":\"%s\",\"token\":\"%s\"}", d.channel, d.channelId, d.light, d.token);
  } else if (call == "hello") {
    WriteHello(out, sizeof out, {"0.1.0", "16.0.1", "esp32c3", "9f2c61d07ab34e58"});
    fputs(out, stdout);
  } else if (call == "allowed") {  // argv: rows; stdin: a command
    HubMessage m;
    if (Parse(p, in.size(), m) == Kind::Command && m.refusal == Refusal::None) printf("%s:%s", OpKey(m.cmd.op), RefusalCode(Allowed(m.cmd, static_cast<uint8_t>(atoi(argv[2])))));
  } else if (call == "strobes") {
    for (int i = 0; i < 256; i++) if (Strobes(i)) printf("%d ", i);
  } else if (call == "bright") {  // argv: percent, brightness
    printf("%d %d", ToByte(atoi(argv[2])), Capped(static_cast<uint8_t>(atoi(argv[3])), atoi(argv[2])));
  } else if (call == "bucket") {  // argv: rate, burst, then a time for each take
    Bucket k(atoi(argv[2]), atoi(argv[3]));
    for (int i = 4; i < argc; i++) putchar(k.Take(static_cast<uint32_t>(strtoul(argv[i], nullptr, 10))) ? 'y' : 'n');
  } else if (call == "ring") {  // argv: a number to push, or - to pop
    Ring<int, 3> r;
    for (int i = 2; i < argc; i++) {
      int v = -1;
      if (argv[i][0] != '-') printf("%s", r.Push(atoi(argv[i])) ? "" : "full ");
      else if (r.Pop(v)) printf("%d ", v);
      else printf("empty ");
    }
    for (int i = 0; i < r.Len(); i++) printf("[%d]", r[i]);
  } else if (call == "flash") {  // argv: time:ms starts one, time asks if it is over
    FlashTime f;
    for (int i = 2; i < argc; i++) {
      char* e;
      uint32_t at = static_cast<uint32_t>(strtoul(argv[i], &e, 10));
      if (*e) f.Start(at, static_cast<uint32_t>(strtoul(e + 1, nullptr, 10)));
      else putchar(f.Over(at) ? 'y' : 'n');
    }
  } else if (call == "watch") {  // argv: time,brightness,color,effect,segment,preset,quiet,origin,command; looked at every 10 ms
    Watch w;
    uint32_t at = 0, seq = 0;
    int v[8] = {};
    char cmd[32] = "";
    Look look{};
    Hush quiet = Hush::None;
    for (int i = 2; i <= argc; i++) {
      if (i < argc) { cmd[0] = 0; sscanf(argv[i], "%d,%d,%d,%d,%d,%d,%d,%d,%31s", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, cmd); }
      uint32_t until = i < argc ? static_cast<uint32_t>(v[0]) : at + 1500;
      for (; at < until; at += 10) {
        Event e[Watch::kMost];
        for (int k = 0, n = w.Tick(at, look, quiet, e); k < n; k++) {
          WriteEvent(out, sizeof out, e[k], ++seq);
          printf("%u %s\n", at, out);
        }
      }
      if (i == argc) break;
      look = Look{static_cast<uint8_t>(v[1]), v[2], v[3], v[4], v[5]};
      quiet = static_cast<Hush>(v[6]);
      if (v[7] >= 0) w.Note(at, static_cast<Origin>(v[7]), cmd);
    }
  } else if (call == "presses") {  // argv: times at which the button goes down, up, down...
    Presses p1;
    bool down = false;
    uint32_t at = 0;
    for (int i = 2; i <= argc; i++) {
      uint32_t until = i < argc ? static_cast<uint32_t>(atoi(argv[i])) : at + 1000;
      for (; at < until; at += 10) {
        Press r = p1.Tick(at, down);
        if (r != Press::None) printf("%u:%d ", at, static_cast<int>(r));
      }
      down = !down;
    }
  } else if (call == "button") {
    WriteEvent(out, sizeof out, {Told::Button, Origin::Local, "", 0, static_cast<int32_t>(Press::Double)}, 7);
    fputs(out, stdout);
  } else if (call == "pong") {
    WritePong(out, sizeof out);
    fputs(out, stdout);
  } else if (call == "ok" || call == "refused") {
    WriteResult(out, sizeof out, "k3v9x2", call == "ok" ? Refusal::None : Refusal::NotAllowed);
    fputs(out, stdout);
  } else if (call == "string") {
    in.push_back(0);
    Writer w(out, sizeof out);
    w.Str(in.c_str(), 64);
    fputs(out, stdout);
  } else if (call == "report") {  // argv: presets, effects, palettes, name length, rows, report number, effects with values
    Fake f{};
    for (int i = 0; i < 3; i++) f.counts[i] = atoi(argv[2 + i]);
    f.chars = atoi(argv[5]);
    if (argc > 8) f.counts[3] = atoi(argv[8]);
    ReportWriter r;
    r.Start(argc > 7 ? atoi(argv[7]) : 7, {"Desk", 102, static_cast<uint8_t>(atoi(argv[6])), 80}, f);
    char* b = static_cast<char*>(malloc(kPart + 1));
    while (r.Next(b)) puts(b);
    if (r.Next(b)) return 1;
    free(b);
  } else if (call == "presets") {
    PresetScanner s;
    Entry e;
    putchar('[');
    int n = 0;
    for (size_t i = 0; i < in.size(); i++) {
      if (!s.Take(p[i], e)) continue;
      Writer w(out, sizeof out);
      w.Raw(n++ ? ",[" : "[").Num(e.id).Raw(",").Str(e.name, 64).Raw("]");
      fputs(out, stdout);
    }
    putchar(']');
  } else if (call == "http") {
    HttpHead h;
    HttpHead::Is is = HttpHead::Is::More;
    for (size_t i = 0; i < in.size() && is == HttpHead::Is::More; i++) is = h.Take(p[i]);
    printf("%d %d %d %d %d %s", static_cast<int>(is), h.status, h.length, h.retryAfter, h.chunked, h.accept);
  } else if (call == "mask") {
    unsigned char* b = static_cast<unsigned char*>(malloc(kFrameHead + in.size()));
    memcpy(b + kFrameHead, in.data(), in.size());
    size_t n;
    const uint8_t mask[4] = {1, 2, 3, 250};
    unsigned char* at = MaskFrame(b, in.size(), 1, mask, &n);
    fwrite(at, 1, n, stdout);
    free(b);
  } else if (call == "head") {
    FrameHead h{};
    HeadIs is = ReadFrameHead(reinterpret_cast<unsigned char*>(p), in.size(), h);
    printf("%d %d %d", static_cast<int>(is), h.opcode, h.length);
  } else if (call == "retry") {
    Retry r;
    uint32_t rnd = static_cast<uint32_t>(strtoul(argv[2], nullptr, 10));
    for (int i = 0; i < 10; i++) printf("%u ", r.Wait(Ended::Other, rnd));
    r.Connected();
    printf("%u %u %u", r.Wait(Ended::Other, rnd), r.Wait(Ended::Refused401, rnd), r.Wait(Ended::AlreadyConnected, rnd));
  } else if (call == "origin") {
    printf("%d", SameOrigin(argv[2], argv[3]));
  } else if (call == "tight") {  // every size too small must fail, not overrun
    for (size_t cap = 0; cap < 40; cap++) {
      char* t = static_cast<char*>(malloc(cap ? cap : 1));
      size_t n = WriteResult(t, cap, "k3v9x2", Refusal::None);
      if (n && n + 1 > cap) return 1;
      free(t);
    }
    fputs("\"ok\"", stdout);
  } else {
    return 2;
  }
  free(p);
  return 0;
}
