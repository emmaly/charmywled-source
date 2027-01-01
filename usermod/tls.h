// One TLS 1.2 connection, over BearSSL. Every wait has a deadline, and Stop
// ends any of them.
#pragma once
#include <atomic>
#include <bearssl.h>

namespace charmy {

enum class Io : uint8_t { Ok, Timeout, Closed, Failed };

class Tls {
 public:
  enum class Dial : uint8_t { Ok, NoServer, BadCertificate, Failed };
  // stop is read during every wait; true ends it with Failed.
  explicit Tls(const std::atomic<bool>& stop) : stop_(stop) {}
  ~Tls() { Close(); }
  Tls(const Tls&) = delete;
  Dial Open(const char* server);  // host or host:port
  Io Write(const void* b, size_t n);  // sends all of it
  // Reads 1 to n bytes. Timeout leaves the connection as it was.
  Io Read(void* b, size_t n, size_t* got, uint32_t ms);
  Io ReadAll(void* b, size_t n, uint32_t ms);
  void Finish() { heed_ = false; }  // from here until Close, stop is not read
  void Close();
  int Error() const { return br_ssl_engine_last_error(&sc_.eng); }

 private:
  Io Pump(unsigned want, uint32_t ms);
  Io WaitSocket(bool write, uint32_t start, uint32_t ms);
  const std::atomic<bool>& stop_;
  bool heed_ = true;
  int fd_ = -1;
  br_ssl_client_context sc_;
  br_x509_minimal_context xc_;
  unsigned char in_[BR_SSL_BUFSIZE_INPUT];  // a record may be 16 KiB
  unsigned char out_[1024 + 85];
};

}  // namespace charmy
