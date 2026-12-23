#pragma once
// Session supervisor: keeps the Account in the world 24h. Launches the Client (native
// autologin; the login screens are driven by features/login.h, or by clicking "Escolher" when
// the executor is the Bridge), detects in-world / disconnect markers in
// EC.log (re/notes/session-markers.md) and relogs with backoff forever (60/120/300/600 s).
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <optional>
#include <string>
#include <vector>

namespace tcg::features {

// Side effects on the Client, injected so the state machine is testable.
class ClientControl {
 public:
  virtual ~ClientControl() = default;
  virtual int launch() = 0;  // returns pid of the launcher; the Client pid is found later
  virtual std::optional<int> clientPid() = 0;
  virtual void closeClient() = 0;
  // The game's own exit, which saves the user's settings; true when the Client ended by itself.
  virtual bool exitClient() { return false; }
  virtual void clickChoose() = 0;
};

struct SessionConfig {
  std::vector<int> backoffS{60, 120, 300, 600};
  std::int64_t loginTimeoutMs = 240'000;
  std::int64_t firstChooseClickMs = 40'000;
  std::int64_t chooseClickEveryMs = 30'000;
  std::int64_t bridgeStaleMs = 120'000;
  std::int64_t exitStaleMs = 5'000;  // an executor silent this long: the Client hangs, no exit window
  std::int64_t settleMs = 15'000;    // after in-world, before declaring ready (Bridge loads)
};

class SessionSupervisor {
 public:
  enum class State { Starting, LoggingIn, InWorld, Backoff, Observing };

  SessionSupervisor(SessionConfig config, ClientControl& control, observability::EventBus& bus, const platform::Clock& clock,
                    bool observeOnly);

  // `ecLines`: new EC.log lines since the last tick. `executorAlive`: Bridge/Payload reporting.
  void tick(const std::vector<std::string>& ecLines, bool executorAlive);
  // Ready = in world, settled and not reconnecting: features may run.
  bool ready() const;
  State state() const { return state_; }
  std::optional<int> pid() const { return pid_; }
  static const char* stateName(State s);
  nlohmann::json status() const;
  // External request (CLI) to relog now.
  void requestRelog(const std::string& reason);
  // Leaves the world by the game's own exit; true when the Client ended. False, at once, when it is not in the
  // world or does not answer: only closeClient() is left then.
  bool leave();
  // Which login screen is up (features/login.h), for status and failure reports.
  void setLoginStage(const std::string& stage) { loginStage_ = stage; }

 private:
  void startLogin();
  void loginFailed(const std::string& reason);
  void dropped(const std::string& reason, const std::string& detail);

  SessionConfig c_;
  ClientControl& control_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  bool observe_;
  State state_ = State::Starting;
  std::optional<int> pid_;
  int attempts_ = 0;
  std::int64_t loginStartMs_ = 0, nextClickMs_ = 0, retryAtMs_ = 0, inWorldMs_ = 0, downSinceMs_ = 0;
  std::int64_t lastExecutorMs_ = 0;
  bool sawInWorld_ = false, sawClientStart_ = false;
  std::string loginStage_;
  std::string lastDropReason_;
};

bool isInWorldMarker(const std::string& line);
bool isDisconnectMarker(const std::string& line);
bool isClientStartMarker(const std::string& line);
bool isLoginErrorMarker(const std::string& line);  // the server refused or dropped the login

}  // namespace tcg::features
