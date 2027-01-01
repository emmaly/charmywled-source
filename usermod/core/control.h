// What the light decides about a command before WLED sees it.
#pragma once
#include "report.h"

namespace charmy {

// None when rows (a bit for each Row) allow it.
Refusal Allowed(const Command& c, uint8_t rows);

// Whether a stock WLED 16.0.1 effect strobes, or cuts most of the light between
// brightnesses or colors more than about three times a second at some setting.
// A pattern that only moves along the light does not count.
// Reviewed by reading FX.cpp; do that again with each WLED update.
bool Strobes(int fx);

uint8_t ToByte(int percent);  // 1 to 100 becomes 1 to 255, and 0 is 0
// The WLED brightness for a wanted one, at most maxPercent.
uint8_t Capped(uint8_t bri, int maxPercent);

// Lets through `rate` a second after a burst. Times are in ms and may wrap.
class Bucket {
 public:
  Bucket(int rate, int burst) : rate_(rate), most_(burst * 1000), have_(most_) {}
  bool Take(uint32_t now);

 private:
  int rate_, most_, have_;  // thousandths
  uint32_t last_ = 0;
  bool began_ = false;
};

// Ring holds up to N items, the oldest first.
template <typename T, int N>
class Ring {
 public:
  bool Push(const T& v) {
    if (n_ == N) return false;
    at_[(first_ + n_++) % N] = v;
    return true;
  }
  bool Pop(T& v) {
    if (!n_) return false;
    v = at_[first_];
    Drop();
    return true;
  }
  void Drop() { if (n_) { first_ = (first_ + 1) % N; n_--; } }
  void Clear() { first_ = n_ = 0; }
  int Len() const { return n_; }
  const T& operator[](int i) const { return at_[(first_ + i) % N]; }

 private:
  T at_[N];
  int first_ = 0, n_ = 0;
};

// When a flash ends. Another flash makes it longer, never shorter.
class FlashTime {
 public:
  void Start(uint32_t now, uint32_t ms) {
    if (!on_ || static_cast<int32_t>(now + ms - end_) > 0) end_ = now + ms;
    on_ = true;
  }
  void Stop() { on_ = false; }
  bool On() const { return on_; }
  bool Over(uint32_t now) const { return on_ && static_cast<int32_t>(now - end_) >= 0; }

 private:
  uint32_t end_ = 0;
  bool on_ = false;
};

}  // namespace charmy
