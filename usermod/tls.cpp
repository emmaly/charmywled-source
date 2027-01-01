#include "tls.h"

#include <Arduino.h>
#include <esp_random.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>

#include "anchors.h"

namespace charmy {
namespace {
constexpr uint32_t kDialMs = 15000, kSendMs = 15000;
}

Io Tls::WaitSocket(bool write, uint32_t start, uint32_t ms) {
  for (;;) {
    if (heed_ && stop_) return Io::Failed;
    uint32_t spent = millis() - start;
    if (spent >= ms) return Io::Timeout;
    uint32_t left = ms - spent < 200 ? ms - spent : 200;
    fd_set s;
    FD_ZERO(&s);
    FD_SET(fd_, &s);
    timeval tv = {0, static_cast<suseconds_t>(left * 1000)};
    int r = select(fd_ + 1, write ? nullptr : &s, write ? &s : nullptr, nullptr, &tv);
    if (r > 0) return Io::Ok;
    if (r < 0) return Io::Failed;
  }
}

// Runs the engine until it can do one of want, or until all that is written
// has been sent when want is 0.
Io Tls::Pump(unsigned want, uint32_t ms) {
  uint32_t start = millis();
  auto* e = &sc_.eng;
  for (;;) {
    unsigned st = br_ssl_engine_current_state(e);
    if (st & BR_SSL_CLOSED) return br_ssl_engine_last_error(e) == BR_ERR_OK ? Io::Closed : Io::Failed;
    size_t n;
    if (st & BR_SSL_SENDREC) {
      unsigned char* b = br_ssl_engine_sendrec_buf(e, &n);
      int r = send(fd_, b, n, 0);
      if (r > 0) { br_ssl_engine_sendrec_ack(e, r); continue; }
      if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) return Io::Failed;
      // Half a record may be out, so a send that takes too long ends it all.
      if (WaitSocket(true, start, ms > kSendMs ? ms : kSendMs) != Io::Ok) return Io::Failed;
      continue;
    }
    if (!want || (st & want)) return Io::Ok;
    if (!(st & BR_SSL_RECVREC)) return Io::Failed;
    unsigned char* b = br_ssl_engine_recvrec_buf(e, &n);
    int r = recv(fd_, b, n, 0);
    if (r > 0) { br_ssl_engine_recvrec_ack(e, r); continue; }
    if (r == 0) return Io::Closed;
    if (errno != EAGAIN && errno != EWOULDBLOCK) return Io::Failed;
    Io io = WaitSocket(false, start, ms);
    if (io != Io::Ok) return io;
  }
}

Tls::Dial Tls::Open(const char* server) {
  Close();
  char host[64], port[6] = "443";
  size_t h = strcspn(server, ":");
  if (h >= sizeof host) return Dial::NoServer;
  memcpy(host, server, h);
  host[h] = 0;
  if (server[h]) strlcpy(port, server + h + 1, sizeof port);

  addrinfo hints = {}, *ai = nullptr;
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host, port, &hints, &ai) || !ai) return Dial::NoServer;
  fd_ = socket(AF_INET, SOCK_STREAM, 0);
  int r = -1;
  if (fd_ >= 0) {
    fcntl(fd_, F_SETFL, fcntl(fd_, F_GETFL, 0) | O_NONBLOCK);
    r = connect(fd_, ai->ai_addr, ai->ai_addrlen);
    if (r && errno == EINPROGRESS && WaitSocket(true, millis(), kDialMs) == Io::Ok) {
      socklen_t len = sizeof r;
      if (getsockopt(fd_, SOL_SOCKET, SO_ERROR, &r, &len)) r = -1;
    }
  }
  freeaddrinfo(ai);
  if (r) { Close(); return Dial::NoServer; }

  static const uint16_t suites[] = {
      BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
      BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256, BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256};
  static const br_hash_class* const hashes[] = {&br_sha256_vtable, &br_sha384_vtable, &br_sha512_vtable};
  static const int ids[] = {br_sha256_ID, br_sha384_ID, br_sha512_ID};
  br_ssl_client_zero(&sc_);
  auto* e = &sc_.eng;
  br_ssl_engine_set_versions(e, BR_TLS12, BR_TLS12);
  br_ssl_engine_set_suites(e, suites, sizeof suites / sizeof suites[0]);
  br_ssl_engine_add_flags(e, BR_OPT_NO_RENEGOTIATION);
  br_ssl_engine_set_default_rsavrfy(e);
  br_ssl_engine_set_default_ecdsa(e);
  br_x509_minimal_init(&xc_, &br_sha256_vtable, kAnchors, kAnchorCount);
  br_x509_minimal_set_minrsa(&xc_, 256);  // 2048 bits; it would take 1024
  br_x509_minimal_set_rsa(&xc_, br_ssl_engine_get_rsavrfy(e));
  br_x509_minimal_set_ecdsa(&xc_, br_ssl_engine_get_ec(e), br_ssl_engine_get_ecdsa(e));
  for (int i = 0; i < 3; i++) {
    br_ssl_engine_set_hash(e, ids[i], hashes[i]);
    br_x509_minimal_set_hash(&xc_, ids[i], hashes[i]);
  }
  br_ssl_engine_set_x509(e, &xc_.vtable);
  br_ssl_engine_set_prf_sha256(e, &br_tls12_sha256_prf);
  br_ssl_engine_set_default_aes_gcm(e);
  br_ssl_engine_set_default_chapol(e);
  int64_t now = time(nullptr);
  br_x509_minimal_set_time(&xc_, now / 86400 + 719528, now % 86400);
  br_ssl_engine_set_buffers_bidi(e, in_, sizeof in_, out_, sizeof out_);
  unsigned char seed[32];  // the radio is on, so this is real entropy
  esp_fill_random(seed, sizeof seed);
  br_ssl_engine_inject_entropy(e, seed, sizeof seed);
  if (!br_ssl_client_reset(&sc_, host, 0)) { Close(); return Dial::Failed; }
  if (Pump(BR_SSL_SENDAPP, kDialMs) != Io::Ok) {
    int err = Error();
    close(fd_);
    fd_ = -1;
    return err >= BR_ERR_X509_OK && err <= BR_ERR_X509_NOT_TRUSTED ? Dial::BadCertificate : Dial::Failed;
  }
  return Dial::Ok;
}

Io Tls::Write(const void* data, size_t n) {
  auto* p = static_cast<const unsigned char*>(data);
  while (n) {
    Io io = Pump(BR_SSL_SENDAPP, kSendMs);
    if (io != Io::Ok) return io == Io::Timeout ? Io::Failed : io;
    size_t room;
    unsigned char* b = br_ssl_engine_sendapp_buf(&sc_.eng, &room);
    if (room > n) room = n;
    memcpy(b, p, room);
    br_ssl_engine_sendapp_ack(&sc_.eng, room);
    p += room;
    n -= room;
  }
  br_ssl_engine_flush(&sc_.eng, 0);
  return Pump(0, kSendMs);
}

Io Tls::Read(void* b, size_t n, size_t* got, uint32_t ms) {
  Io io = Pump(BR_SSL_RECVAPP, ms);
  if (io != Io::Ok) return io;
  size_t have;
  unsigned char* from = br_ssl_engine_recvapp_buf(&sc_.eng, &have);
  if (have > n) have = n;
  memcpy(b, from, have);
  br_ssl_engine_recvapp_ack(&sc_.eng, have);
  *got = have;
  return Io::Ok;
}

Io Tls::ReadAll(void* b, size_t n, uint32_t ms) {
  auto* p = static_cast<unsigned char*>(b);
  uint32_t start = millis();
  while (n) {
    uint32_t spent = millis() - start;
    size_t got;
    Io io = Read(p, n, &got, spent < ms ? ms - spent : 0);
    if (io != Io::Ok) return io;
    p += got;
    n -= got;
  }
  return Io::Ok;
}

void Tls::Close() {
  heed_ = true;
  if (fd_ < 0) return;
  close(fd_);
  fd_ = -1;
}

}  // namespace charmy
