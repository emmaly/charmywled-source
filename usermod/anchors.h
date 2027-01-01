// The public roots the light trusts. cmd/anchors writes anchors.cpp.
#pragma once
#include <bearssl.h>

namespace charmy {
extern const br_x509_trust_anchor kAnchors[];
extern const size_t kAnchorCount;
}  // namespace charmy
