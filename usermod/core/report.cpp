#include "report.h"

namespace charmy {

const char* const kRowKeys[kRows] = {"power", "color", "strobe", "presets", "tell_state", "tell_buttons"};
static const char* const kListKeys[] = {"presets", "fx", "pal", "fx_has"};
constexpr int kLists = static_cast<int>(List::kCount);

void ReportWriter::Start(uint32_t rep, const ReportHead& h, Source& s) {
  *this = ReportWriter{};
  rep_ = rep;
  head_ = h;
  src_ = &s;
  done_ = false;
  // Preset names are told only while a row that needs them is on.
  if (!(h.rows & (1 << Presets | 1 << TellState))) list_ = 1;
}

size_t ReportWriter::Next(char* b) {
  if (done_) return 0;
  constexpr size_t kTail = 14;  // room for `],"last":true}`
  Writer w(b, kPart + 1 - kTail);
  w.Raw("{\"type\":\"report\",\"rep\":").Num(rep_).Raw(",\"part\":").Num(++part_);
  if (part_ == 1) {
    w.Raw(",\"name\":").Str(head_.name, kMaxNameChars).Raw(",\"leds\":").Num(head_.leds);
    w.Raw(",\"max_bri\":").Num(head_.maxBri);
    if (head_.rows) {
      w.Raw(",\"allow\":[");
      for (int i = 0, n = 0; i < kRows; i++)
        if (head_.rows & 1 << i) w.Raw(n++ ? ",\"" : "\"").Raw(kRowKeys[i]).Raw("\"");
      w.Raw("]");
    }
  }
  bool full = false;
  while (list_ < kLists && !full) {
    bool open = false;

    while (holds_ || src_->Next(static_cast<List>(list_), held_)) {
      holds_ = true;
      size_t at = w.Len();
      if (open) w.Raw(",[");
      else w.Raw(",\"").Raw(kListKeys[list_]).Raw("\":[[");
      w.Num(held_.id).Raw(",").Str(held_.name, list_ == static_cast<int>(List::Has) ? kMaxHasChars : kMaxNameChars).Raw("]");
      if (!w.Ok()) { w.Rewind(at); full = true; break; }
      open = true;
      holds_ = false;
    }
    if (open) {  // the next list keeps room for its own bracket
      size_t n = w.Len();
      b[n] = ']'; b[n + 1] = 0;
      w = Writer(b, kPart + 1 - kTail, n + 1);
      if (!full && n + 1 >= kPart - kTail) full = true;
    }
    if (!full) { list_++; }
  }
  done_ = !full || part_ == kMaxParts;
  size_t n = w.Len();
  Writer end(b, kPart + 1, n);
  end.Raw(done_ ? ",\"last\":true}" : "}");
  return end.Len();
}

}  // namespace charmy
