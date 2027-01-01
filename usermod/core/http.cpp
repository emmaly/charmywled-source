#include "http.h"

#include <cstring>
#include <strings.h>

namespace charmy {
namespace {
int Num(const char* s, int most) {  // -1 when it is not all digits
  int v = 0;
  if (!*s) return -1;
  for (; *s; s++) {
    if (*s < '0' || *s > '9') return -1;
    if (v <= most) v = v * 10 + *s - '0';
  }
  return v > most ? most : v;
}
}  // namespace

HttpHead::Is HttpHead::Take(char c) {
  if (++total_ > 4096) return Is::Bad;
  if (c != '\n') {
    if (n_ + 1 < sizeof line_) line_[n_++] = c;
    return Is::More;
  }
  while (n_ && (line_[n_ - 1] == '\r' || line_[n_ - 1] == ' ')) n_--;
  line_[n_] = 0;
  Is is = Line();
  n_ = 0;
  return is;
}

HttpHead::Is HttpHead::Line() {
  if (!status) {
    if (n_ < 12 || strncmp(line_, "HTTP/1.", 7) || line_[8] != ' ') return Is::Bad;
    line_[12] = 0;
    status = Num(line_ + 9, 999);
    return status >= 100 ? Is::More : Is::Bad;
  }
  if (!n_) return Is::Done;
  char* v = strchr(line_, ':');
  if (!v) return Is::Bad;
  *v++ = 0;
  while (*v == ' ' || *v == '\t') v++;
  if (!strcasecmp(line_, "content-length")) {
    if ((length = Num(v, 1 << 20)) < 0) return Is::Bad;
  } else if (!strcasecmp(line_, "retry-after")) {
    int s = Num(v, 3600);
    retryAfter = s < 0 ? 0 : s;
  } else if (!strcasecmp(line_, "transfer-encoding")) {
    chunked = true;
  } else if (!strcasecmp(line_, "sec-websocket-accept")) {
    strncpy(accept, v, sizeof accept - 1);
  }
  return Is::More;
}

}  // namespace charmy
