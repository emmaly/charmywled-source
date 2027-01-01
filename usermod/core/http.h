// Reads the head of an HTTP answer, a byte at a time.
#pragma once
#include <cstddef>
#include <cstdint>

namespace charmy {

class HttpHead {
 public:
  enum class Is : uint8_t { More, Done, Bad };
  Is Take(char c);  // Bad past 4 KiB, or when it is not HTTP/1
  int status = 0;
  int length = -1;       // Content-Length, or -1
  int retryAfter = 0;    // seconds, at most 3600
  bool chunked = false;  // it has a Transfer-Encoding, which nothing here reads
  char accept[29] = "";  // Sec-WebSocket-Accept

 private:
  Is Line();
  char line_[96];  // a longer line is cut; no header read here is longer
  size_t n_ = 0, total_ = 0;
};

}  // namespace charmy
