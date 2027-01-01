// The light's side of wire v1. CharmCrafterLite's wledbridge/wire.go is the
// authority, and testdata/ holds its fixtures. No heap, no Arduino, no WLED.
#pragma once
#include <cstddef>
#include <cstdint>

namespace charmy {

constexpr size_t kMaxToLight = 2048;     // one frame from the hub
constexpr size_t kMaxLinkBody = 1024;    // one answer of the link API
constexpr size_t kMaxId = 16;            // a command's ID
constexpr size_t kMaxToken = 80;
constexpr size_t kMaxUrl = 200;
constexpr int kMaxTtlMs = 3000;
constexpr int kMaxFadeMs = 30000;
constexpr int kMinFlashMs = 500, kMaxFlashMs = 30000;

enum class Op : uint8_t { None, On, Off, Toggle, Bri, Color, Fx, Pal, Preset, Flash };

// What an effect can take, in the order WLED lists it. The numbers are the ones
// that WLED's own sliders show.
enum Set : uint8_t { Speed, Intensity, Custom1, Custom2, Custom3, Check1, Check2, Check3, kSets };
extern const char* const kSetKeys[kSets];  // "sx" and so on, as WLED's JSON has them

// Why a command is refused. None means it may be tried.
enum class Refusal : uint8_t { None, NotAllowed, NotFound, Unsupported, BadValue, Busy, Expired, Failed };
const char* RefusalCode(Refusal r);

// A number that a command left out is -1.
struct Command {
  char id[kMaxId + 1];
  Op op;
  int32_t ttl, bri, fx, pal, preset, fade, ms;
  int32_t set[kSets];  // an effect's sliders and switches, by Set
  int32_t color[3];    // 0xRRGGBB
  int32_t on;          // 1: with the change, turn on a light that is off
};

enum class Kind : uint8_t {
  Bad,      // not a message: close the connection
  Unknown,  // a type this build does not know: skip it
  Ping,
  Command,  // cmd.id is good; refusal says whether the rest is
};
struct HubMessage {
  Kind kind;
  Refusal refusal;
  Command cmd;
};
Kind Parse(const char* b, size_t n, HubMessage& out);

// The link API's answers.
struct LinkStart {
  char code[17];
  char device[65];
  char url[kMaxUrl + 1];
  int32_t interval;  // seconds, 1 to 60
};
struct LinkDone {
  char channel[33];
  char channelId[25];
  char light[17];
  char token[kMaxToken + 1];
};
bool ParseLinkStart(const char* b, size_t n, LinkStart& out);
bool ParseLinkDone(const char* b, size_t n, LinkDone& out);

// Writer builds JSON in a buffer it never overruns. Once something did not
// fit, Ok is false and nothing more is added.
class Writer {
 public:
  Writer(char* b, size_t cap) : b_(b), cap_(cap) { if (cap) b[0] = 0; }
  // Goes on after the n bytes already in b.
  Writer(char* b, size_t cap, size_t n) : b_(b), cap_(cap), n_(n) {}
  Writer& Raw(const char* s);
  Writer& Num(int64_t v);
  // A quoted string: escaped, control characters dropped, broken UTF-8
  // replaced by U+FFFD, and cut at maxChars code points.
  Writer& Str(const char* s, size_t maxChars);
  bool Ok() const { return ok_; }
  size_t Len() const { return n_; }
  void Rewind(size_t n) { n_ = n; b_[n] = 0; ok_ = true; }

 private:
  void Put(const char* s, size_t n);
  char* b_;
  size_t cap_, n_ = 0;
  bool ok_ = true;
};

// A hello also lists every operation above as one this build can carry out.
struct HelloInfo { const char *usermod, *wled, *chip, *boot; };
const char* OpKey(Op op);
// Each returns the length written, or 0 when it does not fit.
size_t WriteHello(char* b, size_t cap, const HelloInfo& h);
size_t WritePong(char* b, size_t cap);
size_t WriteResult(char* b, size_t cap, const char* id, Refusal r);

}  // namespace charmy
