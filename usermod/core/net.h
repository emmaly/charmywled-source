// The parts of the connection that need no network: websocket frames, how long
// to wait before a retry, and which requests to the light's page to take.
#pragma once
#include "wire.h"

namespace charmy {

constexpr size_t kFrameHead = 8;  // the most a client's frame adds, up to 64 KiB

// Turns the n bytes at b + kFrameHead into a masked frame and returns where it
// starts; *len is its length. opcode 1 is text, 8 close, 10 pong.
unsigned char* MaskFrame(unsigned char* b, size_t n, uint8_t opcode, const uint8_t mask[4], size_t* len);

// The head of a frame from the hub.
struct FrameHead {
  uint8_t opcode;
  uint16_t length;
};
enum class HeadIs : uint8_t { Good, NeedMore, Bad };
// Reads 2 or 4 bytes. Bad: masked, reserved bits, a fragment, a binary frame,
// an unknown opcode, or a length over the limit.
HeadIs ReadFrameHead(const unsigned char* b, size_t n, FrameHead& out);

// What to do after a connection that failed or ended.
enum class Ended : uint8_t { Other, Refused401, AlreadyConnected };
class Retry {
 public:
  // The wait in ms, or 0 to stop for good. random is any 32 random bits.
  uint32_t Wait(Ended why, uint32_t random);
  void Connected() { step_ = 0; }  // after the hub's first ping

 private:
  uint8_t step_ = 0;
};

// Whether a POST to the page's API came from the page itself. WLED lets every
// website send requests to it and read the answers, so this is the only guard:
// Origin must be http:// and the Host, which must be an IPv4 address or a
// .local name, since any other name could be a website's that points here.
bool SameOrigin(const char* host, const char* origin);

}  // namespace charmy
