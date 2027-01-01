// Writes a report in parts, so the light never holds all of it.
#pragma once
#include "wire.h"

namespace charmy {

constexpr size_t kPart = 1024;  // the most bytes of one part
constexpr int kMaxParts = 64;   // the hub drops a report with more
constexpr size_t kMaxNameChars = 64;

enum Row : uint8_t { Power, Color, Strobe, Presets, TellState, TellButtons, kRows };
extern const char* const kRowKeys[kRows];

// Has is what each effect can take: the first three parts of WLED's own text
// about it, such as "!,% of fill,,,,One color;!,!;!".
enum class List : uint8_t { Presets, Effects, Palettes, Has, kCount };
constexpr size_t kMaxHasChars = 128;

struct Entry {
  int id;
  char name[kMaxNameChars * 4 + 1];
};

// Source yields each list's entries, in any order: all of one list, then all of the
// next. Next gives one entry, and false once at the end of the list.
class Source {
 public:
  virtual bool Next(List l, Entry& e) = 0;

 protected:
  ~Source() = default;
};

struct ReportHead {
  const char* name;
  int leds;
  uint8_t rows;  // a bit for each Row
  int maxBri;  // percent
};

class ReportWriter {
 public:
  void Start(uint32_t rep, const ReportHead& h, Source& s);
  // Writes the next part to b, which holds kPart + 1 bytes, and returns its
  // length: 0 once the last part was given. h.name must live until then. What
  // does not fit in kMaxParts is left out, the last lists first.
  size_t Next(char* b);

 private:
  ReportHead head_{};
  Source* src_ = nullptr;
  uint32_t rep_ = 0;
  int part_ = 0, list_ = 0;
  Entry held_{};       // the one that did not fit in the last part
  bool holds_ = false;
  bool done_ = true;
};

}  // namespace charmy
