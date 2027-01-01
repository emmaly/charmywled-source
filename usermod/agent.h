// The light's connection to Charmy. All of it runs in one FreeRTOS task, which
// exists only while there is something to do. The rest of the firmware calls
// the methods here, which only take a lock and return at once.
#pragma once
#include <Arduino.h>
#include <atomic>

#include "core/control.h"
#include "core/events.h"
#include "core/net.h"
#include "core/report.h"
#include "store.h"

namespace charmy {

class Tls;
struct Work;

enum class Phase : uint8_t {
  Off,         // linked, and switched off here
  Unlinked,
  Starting,    // asking for a code
  Linking,     // code and url are good
  Confirm,     // a channel took the code; the owner must say yes here
  Connecting,
  Connected,
  Refused,     // the link was ended at the other end
};

// Why the last try failed, for the page to explain.
enum class Trouble : uint8_t {
  None, NoWifi, NoTime, NoServer, BadCertificate, BadAnswer, Busy, TwoBoards, TooManyLights, Expired, NoMemory, NotSaved,
};

// What usermod's loop sees of the light, copied for the task to report.
struct Seen {
  char name[33 * 4];
  int leds;
  uint32_t lists;  // changes whenever presets, effects, or palettes do
};

struct Status {
  Phase phase;
  Trouble trouble;
  Settings settings;  // token is always empty here
  char code[17];
  char url[kMaxUrl + 1];
  char newChannel[33];  // in Confirm
};

// One command and how it went, for the page.
struct Done {
  Op op;
  Refusal refusal;
  int32_t value;  // percent, color, or ID; -1 when it has none
  uint32_t at;    // millis
};
constexpr int kLog = 20;

class Agent {
 public:
  void Begin();  // reads the settings, and connects if they say so
  void Look(const Seen& s);
  void Hold(bool hold);  // while firmware is being updated
  void Get(Status& out);
  int Log(Done out[kLog]);  // the newest first; returns how many

  // For the loop: the next command that is still allowed and in time, with the
  // permissions and the highest brightness it may set. Answer says how it went.
  bool Take(Command& c, uint8_t& rows, int& maxPercent);
  void Answer(const Command& c, Refusal r);
  void Tell(const Event& e);  // sent if its row is on and the light is connected

  // Each is false when it makes no sense now.
  bool StartLink();
  bool CancelLink();  // also says no in Confirm
  bool KeepLink();
  bool Disconnect();  // forgets the link, and ends it on the server
  bool Ending();  // whether a link is still to be ended on its server
  bool SetServer(const char* server);  // forgets the link too
  bool Switch(bool on);
  bool Allow(uint8_t rows, uint8_t maxBri, const char* name);

 private:
  enum class Step : uint8_t { None, Clock, EndLink, Start, Poll, Await, Session };
  class Lock;
  static void Task(void* self);
  void Run(Work& w);
  Step NextLocked();
  void WakeLocked();
  bool CancelLocked();
  void KeepLocked(const LinkDone& d);
  void DropLocked();
  void EndLocked(const char* token, const char* server);
  void EndedLocked();
  void Pause(uint32_t ms);
  void Fail(Trouble t);
  void Clock();
  void EndLink(Work& w);
  void Start(Work& w);
  void Poll(Work& w);
  void Await();
  uint32_t Session(Work& w);  // the wait in ms before the next one
  Ended Talk(Work& w, const char* token, bool& up);
  int Ask(Work& w, const char* server, const char* method, const char* path, const char* token, const char* body, int* retryAfter, bool finish = false);
  bool SendFrame(Work& w, size_t n, uint8_t opcode);
  bool SendReport(Work& w, uint32_t rep);
  Refusal Admit(Work& w, const Command& c, uint32_t heard);
  void NoteLocked(const Command& c, Refusal r);

  SemaphoreHandle_t mu_ = nullptr;
  Settings set_;
  Seen seen_{};
  bool running_ = false, linking_ = false, refused_ = false, hold_ = false, clock_ = false;
  bool connected_ = false, starting_ = false;
  struct Old {
    char token[kMaxToken + 1];
    char server[sizeof Settings::server];
  };
  Old old_[3] = {};  // links to end, each on the server it came from
  uint32_t endSince_ = 0, endWait_ = 0;
  LinkStart link_{};
  LinkDone fresh_{};  // a token not kept yet
  uint32_t linkStart_ = 0, asked_ = 0, tookAt_ = 0;
  uint32_t attempt_ = 0;  // goes up when a link is started or cancelled
  Trouble trouble_ = Trouble::None;
  TaskHandle_t task_ = nullptr;
  std::atomic<bool> stop_{false};      // ends the current step
  std::atomic<uint32_t> changed_{1};   // the report is out of date
  Retry retry_;

  struct Waiting { Command cmd; uint32_t at; };
  struct Reply { char id[kMaxId + 1]; Refusal refusal; };
  Ring<Waiting, 10> queue_;   // the hub leaves at most 10 unanswered
  Ring<Reply, 10> replies_;
  Ring<Done, kLog> log_;
  struct Telling { Event e; uint32_t seq; };
  Ring<Telling, 10> events_;
  Bucket eventRate_{5, 10};
  uint32_t eventSeq_ = 0;
  std::atomic<int> open_{0};  // commands taken from the hub and not answered
  uint32_t talk_ = 0, takenIn_ = 0;  // which connection a command came by
  char boot_[17] = "";
};

}  // namespace charmy
