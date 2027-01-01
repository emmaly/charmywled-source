#include "presets.h"

#include <cstring>

namespace charmy {

void PresetScanner::Put(char c) { if (n_ + 1 < sizeof text_) text_[n_++] = c; }

void PresetScanner::PutCode(uint32_t cp) {
  if (cp < 0x80) Put(static_cast<char>(cp));
  else {
    if (cp < 0x800) Put(static_cast<char>(0xc0 | cp >> 6));
    else {
      if (cp < 0x10000) Put(static_cast<char>(0xe0 | cp >> 12));
      else {
        Put(static_cast<char>(0xf0 | cp >> 18));
        Put(static_cast<char>(0x80 | (cp >> 12 & 63)));
      }
      Put(static_cast<char>(0x80 | (cp >> 6 & 63)));
    }
    Put(static_cast<char>(0x80 | (cp & 63)));
  }
}

bool PresetScanner::Take(char c, Entry& e) {
  if (in_) {
    if (hex_) {
      int h = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 0;
      code_ = static_cast<uint16_t>(code_ << 4 | h);
      if (--hex_) return false;
      if (code_ >= 0xd800 && code_ < 0xdc00) { high_ = code_; return false; }
      if (code_ >= 0xdc00 && code_ < 0xe000) {
        PutCode(high_ ? 0x10000u + ((high_ - 0xd800u) << 10) + (code_ - 0xdc00u) : 0xfffd);
      } else PutCode(code_);
      high_ = 0;
    } else if (esc_) {
      esc_ = false;
      if (c == 'u') { hex_ = 4; code_ = 0; }
      else if (c == '"' || c == '\\' || c == '/') Put(c);
      else Put(' ');  // a line break, a tab, and the like
    } else if (c == '\\') {
      esc_ = true;
    } else if (c == '"') {
      in_ = false;
      text_[n_] = 0;
      if (depth_ == 2 && !key_ && isName_) memcpy(name_, text_, n_ + 1);
    } else Put(c);
    return false;
  }
  switch (c) {
    case '"': in_ = true; n_ = 0; high_ = 0; break;
    case ':':
      if (key_ && depth_ == 1) {
        id_ = 0;
        for (size_t i = 0; i < n_; i++) id_ = text_[i] >= '0' && text_[i] <= '9' && id_ < 1000 ? id_ * 10 + text_[i] - '0' : 1000;
      }
      if (key_ && depth_ == 2) isName_ = n_ == 1 && text_[0] == 'n';
      key_ = false;
      break;
    case ',': key_ = depth_ <= 2; isName_ = false; break;
    case '{': case '[':
      depth_++;
      key_ = c == '{';
      isName_ = false;
      if (depth_ == 2) name_[0] = 0;
      break;
    case '}': case ']':
      if (depth_ > 0) depth_--;
      if (depth_ == 1 && c == '}' && name_[0] && id_ >= 1 && id_ <= 250) {
        e.id = id_;
        memcpy(e.name, name_, sizeof name_);
        name_[0] = 0;
        return true;
      }
      break;
    default: break;
  }
  return false;
}

}  // namespace charmy
