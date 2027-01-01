#include "net.h"

#include <cstring>
#include <strings.h>

namespace charmy {

unsigned char* MaskFrame(unsigned char* b, size_t n, uint8_t opcode, const uint8_t mask[4], size_t* len) {
  unsigned char* body = b + kFrameHead;
  for (size_t i = 0; i < n; i++) body[i] ^= mask[i % 4];
  memcpy(body - 4, mask, 4);
  unsigned char* at = body - 4;
  if (n < 126) {
    at -= 2;
    at[1] = static_cast<unsigned char>(0x80 | n);
  } else {
    at -= 4;
    at[1] = 0x80 | 126;
    at[2] = static_cast<unsigned char>(n >> 8);
    at[3] = static_cast<unsigned char>(n);
  }
  at[0] = static_cast<unsigned char>(0x80 | opcode);
  *len = static_cast<size_t>(body + n - at);
  return at;
}

HeadIs ReadFrameHead(const unsigned char* b, size_t n, FrameHead& out) {
  if (n < 2) return HeadIs::NeedMore;
  uint8_t op = b[0] & 0x0f;
  bool control = op >= 8;
  if ((b[0] & 0xf0) != 0x80 || (b[1] & 0x80)) return HeadIs::Bad;
  if (op != 1 && op != 8 && op != 9 && op != 10) return HeadIs::Bad;
  uint16_t len = b[1];
  if (len == 127 || (control && len > 125)) return HeadIs::Bad;
  if (len == 126) {
    if (n < 4) return HeadIs::NeedMore;
    len = static_cast<uint16_t>(b[2] << 8 | b[3]);
  }
  if (len > kMaxToLight) return HeadIs::Bad;
  out = {op, len};
  return HeadIs::Good;
}

uint32_t Retry::Wait(Ended why, uint32_t random) {
  if (why == Ended::Refused401) return 0;
  constexpr uint32_t kMost = 300000;
  if (why == Ended::AlreadyConnected) return kMost + random % 30000;
  uint32_t ms = 2000u << step_;
  if (ms >= kMost) ms = kMost;
  else step_++;
  return ms - ms / 4 + random % (ms / 2);  // 25% either way
}

bool SameOrigin(const char* host, const char* origin) {
  if (!host || !origin || strncmp(origin, "http://", 7) || strcmp(origin + 7, host)) return false;
  size_t n = strcspn(host, ":");
  const char* port = host + n;
  if (*port) {
    size_t d = strspn(port + 1, "0123456789");
    if (d < 1 || d > 5 || port[1 + d]) return false;
  }
  int dots = 0, digits = 0;
  bool ip = n > 0;
  for (size_t i = 0; i < n && ip; i++) {
    if (host[i] == '.') { ip = digits > 0; digits = 0; dots++; }
    else ip = host[i] >= '0' && host[i] <= '9' && ++digits <= 3;
  }
  if (ip && dots == 3 && digits) return true;
  if (n <= 6 || strncasecmp(host + n - 6, ".local", 6)) return false;
  for (size_t i = 0; i < n - 6; i++) {
    char c = host[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  return true;
}

}  // namespace charmy
