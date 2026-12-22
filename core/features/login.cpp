#include "features/login.h"

#include <sstream>

namespace tcg::features {

namespace ev = tcg::events;

std::optional<LoginView> LoginView::parse(const std::string& result) {
  std::istringstream in(result);
  std::string tag;
  LoginView v;
  if (!(in >> tag >> v.loginUi) || tag != "login") return std::nullopt;
  if (!v.loginUi) return v;
  if (!(in >> v.serverList >> v.serverCur >> v.serverCount >> v.savedServer >> v.loginPage >> v.waiting >> v.passwordHint >>
        v.characterList >> v.rolesReady >> v.roles >> v.selectedRole >> v.entering >> v.wantedRole >> v.rolePage))
    return std::nullopt;
  return v;
}

LoginStep decideLogin(const LoginView& v, const std::string& role) {
  if (!v.loginUi) return {"loading_world", "", ""};
  if (v.passwordHint) return {"password_hint", "Win_PwdHint", "IDCANCEL"};
  if (v.entering) return {"entering", "", ""};
  if (v.characterList) {
    if (!v.rolesReady) return {"character_list", "", ""};
    if (v.roles <= 0) return {"no_characters", "", ""};
    // Never enter with another character than the configured one.
    if (!role.empty() && v.wantedRole < 0) return {"role_not_found", "", ""};
    int want = role.empty() ? (v.selectedRole < 0 ? 0 : v.selectedRole) : v.wantedRole;
    // "char<n>" selects role page + n - 1 (0x771b00).
    if (want != v.selectedRole) return {"select_character", "Win_Manage", "char" + std::to_string(want - v.rolePage + 1)};
    return {"enter_world", "Win_Manage", "confirm"};
  }
  if (v.waiting) return {"connecting", "", ""};
  if (v.serverList) {
    if (v.serverCur >= 0 && v.serverCur < v.serverCount) return {"server_list", "Win_LoginServerList", "confirm"};
    // No line selected: "confirm" does nothing, closing the list logs in on the saved server (0x76e890).
    if (v.savedServer >= 0) return {"server_list_unselected", "Win_LoginServerList", "IDCANCEL"};
    return {"server_list_no_server", "", ""};
  }
  if (v.loginPage) return {"login_page", "Win_Login", "confirm"};
  return {"starting", "", ""};
}

void LoginDriver::tick(bool loggingIn, const std::optional<ExecutorState>& state) {
  auto now = clock_.monoMs();
  if (!loggingIn) {
    active_ = false;
    return;
  }
  if (!active_) {
    active_ = true;
    stage_.clear();
    startMs_ = now;
    nextPollMs_ = 0;
  }
  if (!state) return;
  if (now >= nextPollMs_) {
    exec_.raw("loginstate\t" + role_);
    nextPollMs_ = now + kPollMs;
  }
  auto view = LoginView::parse(state->lastResult);
  if (!view) return;
  auto step = decideLogin(*view, role_);
  if (step.stage != stage_) {
    stage_ = step.stage;
    nextActionMs_ = now + kHoldMs;
    bus_.emit(ev::SessionLoginStage{step.stage, step.dialog.empty() ? "" : step.dialog + " " + step.command, now - startMs_});
  }
  if (step.dialog.empty() || now < nextActionMs_) return;
  exec_.dialogCommand(step.dialog, step.command);
  nextActionMs_ = now + kRetryMs;
}

}  // namespace tcg::features
