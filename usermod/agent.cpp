#include "agent.h"

#include <base64.h>
#include <esp_sntp.h>

#include <new>

#include "core/http.h"
#include "tls.h"
#include "wledlists.h"

namespace charmy {
namespace {
constexpr uint32_t kLinkMs = 15 * 60 * 1000;  // the server ends a code sooner
constexpr uint32_t kIdleMs = 90000, kAnswerMs = 15000, kReportMs = 2000, kPaceMs = 170;
constexpr time_t kSane = 1790000000;  // before this the clock was never set

bool Tells(uint8_t rows, const Event& e) { return rows >> (e.kind == Told::Button ? TellButtons : TellState) & 1; }
}  // namespace

const char kVersion[] = "0.4.0";

// What the task needs, held only while it runs.
struct Work {
  explicit Work(const std::atomic<bool>& stop) : tls(stop) {}
  Tls tls;
  char in[kMaxToLight + 1];
  unsigned char out[kFrameHead + kPart + 1];
  Lists lists;
  ReportWriter report;
};

class Agent::Lock {
 public:
  explicit Lock(Agent& a) : mu_(a.mu_) { xSemaphoreTake(mu_, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(mu_); }
  Lock(const Lock&) = delete;

 private:
  SemaphoreHandle_t mu_;
};

// ---- called from the rest of the firmware

void Agent::Begin() {
  mu_ = xSemaphoreCreateMutex();
  snprintf(boot_, sizeof boot_, "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
  Lock l(*this);
  Load(set_);
  WakeLocked();
}

void Agent::Look(const Seen& s) {
  Lock l(*this);
  // The task may have found too little memory to start, so ask again now and then.
  if (!running_ && millis() - asked_ > 60000) {
    asked_ = millis();
    WakeLocked();
  }
  if (!memcmp(&s, &seen_, sizeof s)) return;
  seen_ = s;
  changed_++;
}

void Agent::Hold(bool hold) {
  Lock l(*this);
  hold_ = hold;
  WakeLocked();
}

void Agent::Get(Status& out) {
  Lock l(*this);
  out = {};
  out.settings = set_;
  memset(out.settings.token, 0, sizeof out.settings.token);
  out.trouble = trouble_;
  if (fresh_.token[0]) {
    out.phase = Phase::Confirm;
    strlcpy(out.newChannel, fresh_.channel, sizeof out.newChannel);
  } else if (linking_ && link_.code[0]) {
    out.phase = Phase::Linking;
    strlcpy(out.code, link_.code, sizeof out.code);
    strlcpy(out.url, link_.url, sizeof out.url);
  } else if (linking_) out.phase = Phase::Starting;
  else if (!set_.token[0]) out.phase = Phase::Unlinked;
  else if (refused_) out.phase = Phase::Refused;
  else if (!set_.on) out.phase = Phase::Off;
  else out.phase = connected_ ? Phase::Connected : Phase::Connecting;
}

bool Agent::StartLink() {
  Lock l(*this);
  if (linking_ || fresh_.token[0]) return false;
  attempt_++;
  linking_ = true;
  link_ = {};
  linkStart_ = millis();
  trouble_ = Trouble::None;
  WakeLocked();
  return true;
}

bool Agent::CancelLink() {
  Lock l(*this);
  return CancelLocked();
}

bool Agent::CancelLocked() {
  if (!linking_ && !fresh_.token[0]) return false;
  if (fresh_.token[0]) EndLocked(fresh_.token, set_.server);
  attempt_++;
  linking_ = false;
  link_ = {};
  fresh_ = {};
  trouble_ = Trouble::None;
  WakeLocked();
  return true;
}

bool Agent::KeepLink() {
  Lock l(*this);
  if (!fresh_.token[0]) return false;
  KeepLocked(fresh_);
  fresh_ = {};
  WakeLocked();
  return true;
}

void Agent::KeepLocked(const LinkDone& d) {
  Settings was = set_;
  bool moved = strcmp(set_.channel, d.channel);
  if (moved) {  // to another channel, which starts with nothing allowed
    set_.rows = 0;
    set_.maxBri = 100;
  }
  strlcpy(set_.token, d.token, sizeof set_.token);
  strlcpy(set_.channel, d.channel, sizeof set_.channel);
  strlcpy(set_.light, d.light, sizeof set_.light);
  set_.on = true;
  bool saved = Save(set_);
  // When it was not saved, the old link is what a restart comes back to.
  if (saved && moved && was.token[0] && !refused_) EndLocked(was.token, was.server);
  refused_ = false;
  retry_.Connected();
  trouble_ = saved ? Trouble::None : Trouble::NotSaved;
  changed_++;
}

// Kept in memory only. When there is no room, the oldest is left for the streamer
// to remove on the server.
void Agent::EndLocked(const char* token, const char* server) {
  constexpr int kMost = sizeof old_ / sizeof old_[0];
  int i = 0;
  while (i < kMost && old_[i].token[0]) i++;
  if (i == kMost) { EndedLocked(); i--; }
  strlcpy(old_[i].token, token, sizeof old_[i].token);
  strlcpy(old_[i].server, server, sizeof old_[i].server);
  endSince_ = millis();
  endWait_ = 0;
}

void Agent::EndedLocked() {
  memmove(old_, old_ + 1, sizeof old_ - sizeof old_[0]);
  memset(&old_[sizeof old_ / sizeof old_[0] - 1], 0, sizeof old_[0]);
  endWait_ = 0;
  // These are what a request for the old link can have set.
  if (trouble_ == Trouble::NoServer || trouble_ == Trouble::BadCertificate || trouble_ == Trouble::BadAnswer) trouble_ = Trouble::None;
}

void Agent::DropLocked() {
  if (set_.token[0] && !refused_) EndLocked(set_.token, set_.server);
  set_.token[0] = set_.channel[0] = set_.light[0] = 0;
  set_.rows = 0;
  set_.maxBri = 100;
  set_.on = false;
  refused_ = false;
  trouble_ = Trouble::None;
}

bool Agent::Disconnect() {
  Lock l(*this);
  if (!set_.token[0]) return false;
  DropLocked();
  if (!Save(set_)) trouble_ = Trouble::NotSaved;
  WakeLocked();
  return true;
}

bool Agent::Ending() {
  Lock l(*this);
  return old_[0].token[0] != 0;
}

bool Agent::SetServer(const char* server) {
  Lock l(*this);
  if (!GoodServer(server) || strlen(server) >= sizeof set_.server || linking_ || fresh_.token[0]) return false;
  if (!strcmp(server, set_.server)) return true;
  DropLocked();
  strlcpy(set_.server, server, sizeof set_.server);
  if (!Save(set_)) trouble_ = Trouble::NotSaved;
  WakeLocked();
  return true;
}

bool Agent::Switch(bool on) {
  Lock l(*this);
  if (!set_.token[0]) return false;
  set_.on = on;
  trouble_ = Save(set_) ? Trouble::None : Trouble::NotSaved;
  WakeLocked();
  return true;
}

bool Agent::Allow(uint8_t rows, uint8_t maxBri, const char* name) {
  Lock l(*this);
  if (rows >> kRows || maxBri < 1 || maxBri > 100 || strlen(name) >= sizeof set_.name) return false;
  set_.rows = rows;
  set_.maxBri = maxBri;
  strlcpy(set_.name, name, sizeof set_.name);
  if (!Save(set_)) trouble_ = Trouble::NotSaved;
  changed_++;
  return true;
}

int Agent::Log(Done out[kLog]) {
  Lock l(*this);
  int n = log_.Len();
  for (int i = 0; i < n; i++) out[i] = log_[n - 1 - i];
  return n;
}

void Agent::NoteLocked(const Command& c, Refusal r) {
  int32_t v = -1;
  switch (c.op) {
    case Op::Bri: v = c.bri; break;
    case Op::Color: case Op::Flash:
      for (int i = 2; i >= 0; i--) if (c.color[i] >= 0) v = c.color[i];
      break;
    case Op::Fx: v = c.fx; break;
    case Op::Pal: v = c.pal; break;
    case Op::Preset: v = c.preset; break;
    default: break;
  }
  if (log_.Len() == kLog) log_.Drop();
  log_.Push({c.op, r, v, millis()});
}

bool Agent::Take(Command& c, uint8_t& rows, int& maxPercent) {
  if (!open_) return false;
  Lock l(*this);
  // A run of commands could make any light strobe. Two changes are one flash, so
  // this keeps it under three a second, which is the usual limit for safety.
  if (!(set_.rows >> Strobe & 1) && millis() - tookAt_ < kPaceMs) return false;
  Waiting w;
  while (queue_.Pop(w)) {
    // Its owner may have changed the rows while it waited.
    Refusal r = Allowed(w.cmd, set_.rows);
    if (millis() - w.at > static_cast<uint32_t>(w.cmd.ttl)) r = Refusal::Expired;
    if (r == Refusal::None) {
      c = w.cmd;
      rows = set_.rows;
      maxPercent = set_.maxBri;
      takenIn_ = talk_;
      tookAt_ = millis();
      return true;
    }
    Reply a{{}, r};
    memcpy(a.id, w.cmd.id, sizeof a.id);
    replies_.Push(a);
    NoteLocked(w.cmd, r);
  }
  return false;
}

void Agent::Answer(const Command& c, Refusal r) {
  Lock l(*this);
  NoteLocked(c, r);
  if (takenIn_ != talk_) return;  // it came by a connection that has ended
  Reply a{{}, r};
  memcpy(a.id, c.id, sizeof a.id);
  replies_.Push(a);
}

// An event that there is no room for is dropped, and its number is used up, so
// the hub can see that one is missing.
void Agent::Tell(const Event& e) {
  Lock l(*this);
  if (!connected_ || !Tells(set_.rows, e)) return;
  eventSeq_++;
  if (eventRate_.Take(millis())) events_.Push({e, eventSeq_});
}

// ---- the task

Agent::Step Agent::NextLocked() {
  bool link = linking_ && !fresh_.token[0];
  if (hold_) return Step::None;
  bool session = set_.on && set_.token[0] && !refused_;
  if (!link && !old_[0].token[0] && !session) return fresh_.token[0] ? Step::Await : Step::None;
  if (!clock_) return Step::Clock;
  if (link) return link_.code[0] ? Step::Poll : Step::Start;
  if (fresh_.token[0]) return Step::Await;
  if (old_[0].token[0]) return Step::EndLink;
  return Step::Session;
}

// Ends what the task is doing, so it looks again at what to do.
void Agent::WakeLocked() {
  if (running_) {
    stop_ = true;
    xTaskNotifyGive(task_);
    return;
  }
  if (NextLocked() == Step::None) return;
  running_ = xTaskCreate(Task, "charmy", 8192, this, 1, &task_) == pdPASS;
  if (!running_) trouble_ = Trouble::NoMemory;
}

void Agent::Task(void* self) {
  auto& a = *static_cast<Agent*>(self);
  for (;;) {
    auto* w = new (std::nothrow) Work(a.stop_);
    if (w) {
      a.Run(*w);
      delete w;
    }
    Lock l(a);
    if (!w) a.trouble_ = Trouble::NoMemory;
    if (!w || a.NextLocked() == Step::None) {
      if (sntp_enabled()) sntp_stop();
      a.clock_ = a.running_ = false;
      break;
    }
  }
  vTaskDelete(nullptr);
}

void Agent::Run(Work& w) {
  for (;;) {
    Step step;
    {
      Lock l(*this);
      stop_ = false;
      step = NextLocked();
      if (step == Step::None) return;
    }
    ulTaskNotifyTake(pdTRUE, 0);
    if (!Online() && step != Step::Await) {
      Fail(Trouble::NoWifi);
      Pause(2000);
      continue;
    }
    uint32_t wait = 0;
    switch (step) {
      case Step::Clock: Clock(); break;
      case Step::EndLink: EndLink(w); break;
      case Step::Start: Start(w); break;
      case Step::Poll: Poll(w); break;
      case Step::Await: Await(); break;
      case Step::Session: wait = Session(w); break;
      default: break;
    }
    w.tls.Close();
    if (wait) Pause(wait);
  }
}

void Agent::Pause(uint32_t ms) {
  if (!stop_) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms));
}

void Agent::Fail(Trouble t) {
  Lock l(*this);
  if (!stop_) trouble_ = t;
}

// Certificates cannot be checked without the time, and WLED's own time sync is
// off by default.
void Agent::Clock() {
  if (!sntp_enabled()) configTime(0, 0, "time.cloudflare.com", "pool.ntp.org");
  for (int i = 0; i < 40 && !stop_; i++) {
    if (time(nullptr) > kSane) {
      Lock l(*this);
      clock_ = true;
      if (trouble_ == Trouble::NoTime || trouble_ == Trouble::NoWifi) trouble_ = Trouble::None;
      return;
    }
    Pause(250);
  }
  Fail(Trouble::NoTime);
}

// Sends one request of the link API. Returns the HTTP status with the body in
// w.in, or 0 with the trouble set.
int Agent::Ask(Work& w, const char* server, const char* method, const char* path, const char* token, const char* body, int* retryAfter, bool finish) {
  Tls::Dial d = w.tls.Open(server);
  if (d != Tls::Dial::Ok) {
    Fail(d == Tls::Dial::BadCertificate ? Trouble::BadCertificate : Trouble::NoServer);
    return 0;
  }
  // HTTP/1.0, so that the answer is never chunked.
  char req[512];
  Writer q(req, sizeof req);
  q.Raw(method).Raw(" ").Raw(path).Raw(" HTTP/1.0\r\nHost: ").Raw(server).Raw("\r\nUser-Agent: charmywled/").Raw(kVersion);
  if (*token) q.Raw("\r\nAuthorization: Bearer ").Raw(token);
  q.Raw("\r\nContent-Type: application/json\r\nContent-Length: ").Num(strlen(body)).Raw("\r\n\r\n").Raw(body);
  if (!q.Ok() || w.tls.Write(req, q.Len()) != Io::Ok) { Fail(Trouble::NoServer); return 0; }
  // The answer to a poll may hold a token, which is given only once. It is read
  // even after a cancel, so that the link it makes can be ended.
  if (finish) w.tls.Finish();
  HttpHead h;
  HttpHead::Is is = HttpHead::Is::More;
  uint32_t start = millis();
  while (is == HttpHead::Is::More) {
    char c;
    if (millis() - start > kAnswerMs || w.tls.ReadAll(&c, 1, kAnswerMs) != Io::Ok) { Fail(Trouble::NoServer); return 0; }
    is = h.Take(c);
  }
  if (retryAfter) *retryAfter = h.retryAfter;
  if (is == HttpHead::Is::Done && (h.status < 200 || h.status > 299)) return h.status;  // its body says nothing we use
  if (is == HttpHead::Is::Bad || h.chunked || h.length > (int)kMaxLinkBody) { Fail(Trouble::BadAnswer); return 0; }
  size_t n = 0, most = h.length < 0 ? kMaxLinkBody : h.length;
  while (n < most) {
    size_t got;
    uint32_t spent = millis() - start;
    Io io = w.tls.Read(w.in + n, most - n, &got, spent < kAnswerMs ? kAnswerMs - spent : 0);
    if (io == Io::Closed && h.length < 0) break;
    if (io != Io::Ok) { Fail(Trouble::NoServer); return 0; }
    n += got;
  }
  w.in[n] = 0;
  return h.status;
}

void Agent::EndLink(Work& w) {
  Old old;
  {
    Lock l(*this);
    old = old_[0];
  }
  int status = Ask(w, old.server, "DELETE", "/api/wled/agent", old.token, "", nullptr);
  uint32_t wait;
  {
    Lock l(*this);
    if (strcmp(old.token, old_[0].token)) return;  // it was dropped for a newer one
    if (status == 204 || status == 401) { EndedLocked(); return; }
    if (stop_) return;
    // They are kept only in memory, and the streamer can remove one on the
    // server, so they do not hold up a link that is wanted for long.
    uint32_t most = set_.on && set_.token[0] ? 60000 : 600000;
    if (millis() - endSince_ > most) {
      while (old_[0].token[0]) EndedLocked();
      return;
    }
    if (endWait_ < 32000) endWait_ = endWait_ ? endWait_ * 2 : 2000;
    wait = endWait_;
  }
  Pause(wait);
}

void Agent::Start(Work& w) {
  char token[kMaxToken + 1], server[sizeof set_.server];
  uint32_t attempt;
  {
    Lock l(*this);
    attempt = attempt_;
    strlcpy(server, set_.server, sizeof server);
    strlcpy(token, set_.token, sizeof token);  // even one refused, to keep the light's ID
  }
  int after = 0;
  int status = Ask(w, server, "POST", "/api/wled/link", token, "", &after);
  if (status == 200) {
    LinkStart s;
    if (ParseLinkStart(w.in, strlen(w.in), s) && !strncmp(s.url, "https://", 8)) {
      Lock l(*this);
      if (attempt != attempt_) return;
      link_ = s;
      trouble_ = Trouble::None;
      return;
    }
    Fail(Trouble::BadAnswer);
  } else if (status == 429 || status >= 500) Fail(Trouble::Busy);
  else if (status) Fail(Trouble::BadAnswer);
  {
    Lock l(*this);
    if (attempt != attempt_) return;
    if (millis() - linkStart_ > kLinkMs) { linking_ = false; return; }
  }
  Pause(after > 5 ? after * 1000 : 5000);
}

void Agent::Poll(Work& w) {
  char body[128], server[sizeof set_.server];
  uint32_t wait, attempt;
  {
    Lock l(*this);
    attempt = attempt_;
    strlcpy(server, set_.server, sizeof server);
    Writer b(body, sizeof body);
    b.Raw("{\"device\":").Str(link_.device, 64).Raw("}");
    wait = link_.interval * 1000;
  }
  Pause(wait);
  if (stop_) return;
  int status = Ask(w, server, "POST", "/api/wled/link/poll", "", body, nullptr, true);
  LinkDone done;
  bool good = status == 200 && ParseLinkDone(w.in, strlen(w.in), done);
  memset(w.in, 0, sizeof w.in);
  Lock l(*this);
  // The server keeps one token a light, so a new one for the light this already
  // is has ended the old one. The owner said yes to this channel before.
  bool same = good && set_.token[0] && !strcmp(done.light, set_.light) && !strcmp(done.channel, set_.channel) &&
              !strcmp(server, set_.server);
  if (attempt != attempt_) {
    // Cancelled while the answer was on its way, and maybe started again: end
    // the link it carried, unless that is the one in use.
    if (same && !refused_) KeepLocked(done);
    else if (good) EndLocked(done.token, server);
    return;
  }
  bool over = millis() - linkStart_ > kLinkMs;
  if (same) {
    KeepLocked(done);
  } else if (good) {
    fresh_ = done;
    trouble_ = Trouble::None;
  } else if (status == 200) trouble_ = Trouble::BadAnswer;
  else if (status == 409) trouble_ = Trouble::TooManyLights;
  else if (status == 410 || over) trouble_ = Trouble::Expired;
  else {
    if (status == 202) trouble_ = Trouble::None;
    return;
  }
  linking_ = false;
  link_ = {};
  linkStart_ = millis();
}

// Waits for the owner to say yes or no to the channel. Silence is a no.
void Agent::Await() {
  Pause(5000);
  Lock l(*this);
  if (!fresh_.token[0] || millis() - linkStart_ <= kLinkMs) return;
  CancelLocked();
  trouble_ = Trouble::Expired;
}

bool Agent::SendFrame(Work& w, size_t n, uint8_t opcode) {
  uint32_t mask = esp_random();
  size_t len;
  unsigned char* at = MaskFrame(w.out, n, opcode, reinterpret_cast<uint8_t*>(&mask), &len);
  return w.tls.Write(at, len) == Io::Ok;
}

bool Agent::SendReport(Work& w, uint32_t rep) {
  Seen seen;
  char name[sizeof set_.name];
  ReportHead h;
  {
    Lock l(*this);
    seen = seen_;
    strlcpy(name, set_.name[0] ? set_.name : seen.name, sizeof name);
    h = {name, seen.leds, set_.rows, set_.maxBri};
  }
  w.lists.Start();
  w.report.Start(rep, h, w.lists);
  bool ok = true;
  char* body = reinterpret_cast<char*>(w.out + kFrameHead);
  while (ok) {
    size_t n = w.report.Next(body);
    if (!n) break;
    ok = !stop_ && SendFrame(w, n, 1);
  }
  w.lists.End();
  return ok;
}

// None when the command now waits for the loop.
Refusal Agent::Admit(Work& w, const Command& c, uint32_t heard) {
  Refusal r;
  {
    Lock l(*this);
    r = Allowed(c, set_.rows);
  }
  if (r != Refusal::None) return r;
  if (c.op == Op::Preset && !HasPreset(w.lists, c.preset)) return Refusal::NotFound;
  Lock l(*this);
  if (stop_) return Refusal::Failed;
  // Each one open needs a place in replies_, wherever it is now.
  if (open_ >= 10 || !queue_.Push({c, heard})) return Refusal::Busy;
  open_++;
  return Refusal::None;
}

uint32_t Agent::Session(Work& w) {
  char token[kMaxToken + 1];
  {
    Lock l(*this);
    strlcpy(token, set_.token, sizeof token);
  }
  bool up = false;
  Ended why = Talk(w, token, up);
  Lock l(*this);
  connected_ = false;
  talk_++;  // nothing is kept for the next connection
  queue_.Clear();
  replies_.Clear();
  events_.Clear();
  open_ = 0;
  if (stop_) return 0;
  if (up) retry_.Connected();
  if (why == Ended::Refused401) { refused_ = true; trouble_ = Trouble::None; }
  if (why == Ended::AlreadyConnected) trouble_ = Trouble::TwoBoards;
  return retry_.Wait(why, esp_random());
}

Ended Agent::Talk(Work& w, const char* token, bool& up) {
  char server[72];
  {
    Lock l(*this);
    strlcpy(server, set_.server, sizeof server);
  }
  Tls::Dial d = w.tls.Open(server);
  if (d != Tls::Dial::Ok) {
    Fail(d == Tls::Dial::BadCertificate ? Trouble::BadCertificate : Trouble::NoServer);
    return Ended::Other;
  }
  uint8_t nonce[16];
  esp_fill_random(nonce, sizeof nonce);
  String key = base64::encode(nonce, sizeof nonce);
  char req[448];
  Writer q(req, sizeof req);
  q.Raw("GET /wled/agent HTTP/1.1\r\nHost: ").Raw(server).Raw("\r\nUser-Agent: charmywled/").Raw(kVersion);
  q.Raw("\r\nAuthorization: Bearer ").Raw(token);
  q.Raw("\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: ").Raw(key.c_str());
  q.Raw("\r\n\r\n");
  if (!q.Ok() || w.tls.Write(req, q.Len()) != Io::Ok) { Fail(Trouble::NoServer); return Ended::Other; }
  HttpHead h;
  HttpHead::Is is = HttpHead::Is::More;
  uint32_t start = millis();
  while (is == HttpHead::Is::More) {
    char c;
    if (millis() - start > kAnswerMs || w.tls.ReadAll(&c, 1, kAnswerMs) != Io::Ok) { Fail(Trouble::NoServer); return Ended::Other; }
    is = h.Take(c);
  }
  if (is == HttpHead::Is::Bad) { Fail(Trouble::BadAnswer); return Ended::Other; }
  if (h.status == 401) return Ended::Refused401;
  if (h.status != 101) { Fail(h.status == 429 || h.status >= 500 ? Trouble::Busy : Trouble::BadAnswer); return Ended::Other; }
  uint8_t sum[20];
  br_sha1_context sha;
  br_sha1_init(&sha);
  br_sha1_update(&sha, key.c_str(), key.length());
  br_sha1_update(&sha, "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", 36);
  br_sha1_out(&sha, sum);
  if (base64::encode(sum, sizeof sum) != h.accept) { Fail(Trouble::BadAnswer); return Ended::Other; }

  char* body = reinterpret_cast<char*>(w.out + kFrameHead);
  if (!SendFrame(w, WriteHello(body, kPart, {kVersion, WledVersion(), ESP.getChipModel(), boot_}), 1)) return Ended::Other;

  uint32_t heard = millis(), reported = 0, rep = 0, sent = 0;
  // The hub sends 5 a second after a burst of 10. A few more may come at once
  // when the network held some up.
  Bucket rate(5, 15);
  for (;;) {
    for (;;) {
      Reply a;
      {
        Lock l(*this);
        if (!replies_.Pop(a)) break;
        open_--;
      }
      if (!SendFrame(w, WriteResult(body, kPart, a.id, a.refusal), 1)) return Ended::Other;
    }
    for (;;) {
      Telling t;
      {
        Lock l(*this);
        if (!events_.Pop(t)) break;
        if (!Tells(set_.rows, t.e)) continue;  // turned off since
      }
      if (!SendFrame(w, WriteEvent(body, kPart, t.e, t.seq), 1)) return Ended::Other;
    }
    uint32_t now = millis();
    if (now - heard > kIdleMs) return Ended::Other;
    uint32_t want = changed_;
    if (up && want != sent && (!rep || now - reported >= kReportMs)) {
      reported = now;
      if (!SendReport(w, ++rep)) return Ended::Other;
      sent = want;
    }
    unsigned char b[4];
    Io io = w.tls.ReadAll(b, 1, open_ ? 10 : 50);
    if (io == Io::Timeout) continue;
    // Once a frame has begun, the rest of it must come soon.
    if (io != Io::Ok || w.tls.ReadAll(b + 1, 1, kAnswerMs) != Io::Ok) return Ended::Other;
    FrameHead f;
    HeadIs head = ReadFrameHead(b, 2, f);
    if (head == HeadIs::NeedMore) {
      if (w.tls.ReadAll(b + 2, 2, kAnswerMs) != Io::Ok) return Ended::Other;
      head = ReadFrameHead(b, 4, f);
    }
    if (head != HeadIs::Good || w.tls.ReadAll(w.in, f.length, kAnswerMs) != Io::Ok) return Ended::Other;
    heard = millis();
    if (f.opcode == 8) {
      unsigned code = f.length >= 2 ? (uint8_t)w.in[0] << 8 | (uint8_t)w.in[1] : 0;
      return code == 4009 ? Ended::AlreadyConnected : Ended::Other;
    }
    if (f.opcode == 9) {
      memcpy(body, w.in, f.length);
      if (!SendFrame(w, f.length, 10)) return Ended::Other;
      continue;
    }
    if (f.opcode != 1) continue;
    HubMessage m;
    switch (Parse(w.in, f.length, m)) {
      case Kind::Bad: Fail(Trouble::BadAnswer); return Ended::Other;
      case Kind::Unknown: break;
      case Kind::Ping:
        if (!SendFrame(w, WritePong(body, kPart), 1)) return Ended::Other;
        if (!up) {
          up = true;
          Lock l(*this);
          if (stop_) return Ended::Other;
          connected_ = true;
          eventSeq_ = 0;
          eventRate_ = Bucket(5, 10);
          trouble_ = Trouble::None;
        }
        break;
      case Kind::Command: {
        Refusal r = m.refusal;
        if (r == Refusal::None) r = rate.Take(heard) ? Admit(w, m.cmd, heard) : Refusal::Busy;
        if (r == Refusal::None) break;  // the loop answers it
        {
          Lock l(*this);
          NoteLocked(m.cmd, r);
        }
        if (!SendFrame(w, WriteResult(body, kPart, m.cmd.id, r), 1)) return Ended::Other;
        break;
      }
    }
  }
}

}  // namespace charmy
