#pragma once
// Login screens, driven through the Payload (re/notes/login-dialogs.md): asks the Client which
// screen is up ("loginstate") and answers it with that dialog's own command. The Client's native
// autologin only skips the server list for recorded accounts and only enters the world when
// `role:` names a character, once per start; everything else would wait for a person.
#include "features/executor.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <optional>
#include <string>

namespace tcg::features {

// The Payload's "loginstate" result.
struct LoginView {
  bool loginUi = false;  // false: the in-game UI is up
  bool serverList = false;
  int serverCur = -1, serverCount = 0;  // list box: selected line, lines
  int savedServer = -1;                 // the Client's current server, -1 none
  bool loginPage = false, waiting = false, passwordHint = false;
  bool characterList = false, rolesReady = false;
  int roles = 0, selectedRole = -1;
  bool entering = false;
  int wantedRole = -1;  // index of the configured character, -1 not found or not configured
  int rolePage = 0;     // first role index of the visible page

  static std::optional<LoginView> parse(const std::string& result);
};

// What to do on a screen; empty dialog = wait.
struct LoginStep {
  std::string stage, dialog, command;
};
// role: configured character name; "" = the one the Client selects (last played).
LoginStep decideLogin(const LoginView& v, const std::string& role);

class LoginDriver {
 public:
  LoginDriver(std::string role, ActionExecutor& exec, observability::EventBus& bus, const platform::Clock& clock)
      : role_(std::move(role)), exec_(exec), bus_(bus), clock_(clock) {}
  void tick(bool loggingIn, const std::optional<ExecutorState>& state);
  const std::string& stage() const { return stage_; }

 private:
  static constexpr std::int64_t kPollMs = 500;
  static constexpr std::int64_t kHoldMs = 1000;   // a screen must stay this long before the first action
  static constexpr std::int64_t kRetryMs = 5000;  // same screen still up: repeat its action

  std::string role_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  bool active_ = false;
  std::string stage_;
  std::int64_t startMs_ = 0, nextPollMs_ = 0, nextActionMs_ = 0;
};

}  // namespace tcg::features
