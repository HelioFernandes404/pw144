#include "features/session.h"

namespace tcg::features {

namespace ev = tcg::events;

bool isInWorldMarker(const std::string& l) {
  return l.find("SetServerTime") != std::string::npos || l.find("iCheckID=1") != std::string::npos;
}

bool isDisconnectMarker(const std::string& l) {
  return l.find("OnLinkBroken") != std::string::npos || l.find("EVENT_DISCONNECT") != std::string::npos;
}

bool isClientStartMarker(const std::string& l) { return l.find("Build version") != std::string::npos; }

bool isLoginErrorMarker(const std::string& l) { return l.find("OutputLinkSevError") != std::string::npos; }

SessionSupervisor::SessionSupervisor(SessionConfig config, ClientControl& control, observability::EventBus& bus,
                                     const platform::Clock& clock, bool observeOnly)
    : c_(std::move(config)), control_(control), bus_(bus), clock_(clock), observe_(observeOnly) {
  if (observe_) state_ = State::Observing;
  lastExecutorMs_ = clock_.monoMs();
}

const char* SessionSupervisor::stateName(State s) {
  switch (s) {
    case State::Starting: return "starting";
    case State::LoggingIn: return "logging_in";
    case State::InWorld: return "in_world";
    case State::Backoff: return "backoff";
    case State::Observing: return "observing";
  }
  return "?";
}

bool SessionSupervisor::ready() const {
  if (state_ == State::Observing) return true;
  return state_ == State::InWorld && clock_.monoMs() - inWorldMs_ >= c_.settleMs;
}

void SessionSupervisor::startLogin() {
  control_.closeClient();
  ++attempts_;
  pid_.reset();
  sawInWorld_ = sawClientStart_ = false;
  loginStage_.clear();
  control_.launch();
  auto now = clock_.monoMs();
  loginStartMs_ = now;
  nextClickMs_ = now + c_.firstChooseClickMs;
  state_ = State::LoggingIn;
  bus_.emit(ev::ClientLaunched{attempts_, ""});
}

void SessionSupervisor::loginFailed(const std::string& reason) {
  control_.closeClient();
  int wait = c_.backoffS[std::min<std::size_t>(static_cast<std::size_t>(std::max(attempts_ - 1, 0)), c_.backoffS.size() - 1)];
  retryAtMs_ = clock_.monoMs() + std::int64_t{wait} * 1000;
  state_ = State::Backoff;
  bus_.emit(ev::SessionReloginFailed{attempts_, wait, loginStage_, reason});
}

bool SessionSupervisor::leave() {
  const auto t0 = clock_.monoMs();
  if (observe_ || state_ != State::InWorld || t0 - lastExecutorMs_ > c_.exitStaleMs) return false;
  const bool clean = control_.exitClient();
  bus_.emit(ev::ClientExit{clean, clock_.monoMs() - t0});
  return clean;
}

void SessionSupervisor::dropped(const std::string& reason, const std::string& detail) {
  if (state_ != State::InWorld) return;
  lastDropReason_ = reason;
  downSinceMs_ = clock_.monoMs();
  attempts_ = 0;
  bus_.emit(ev::SessionDisconnected{reason, detail});
  if (reason == "requested") leave();  // still connected: the settings can be saved
  startLogin();
}

void SessionSupervisor::requestRelog(const std::string& reason) {
  if (observe_) return;
  if (state_ == State::InWorld)
    dropped("requested", reason);
  else if (state_ == State::Backoff)
    retryAtMs_ = 0;
}

void SessionSupervisor::tick(const std::vector<std::string>& ecLines, bool executorAlive) {
  auto now = clock_.monoMs();
  if (executorAlive) lastExecutorMs_ = now;
  bool inWorldLine = false, dropLine = false;
  std::string dropDetail, loginError;
  for (auto& l : ecLines) {
    if (isClientStartMarker(l)) sawClientStart_ = true;
    // Before this Client's own first lines, an error is a leftover of the previous one.
    if (sawClientStart_ && isLoginErrorMarker(l)) loginError = l.substr(0, 200);
    if (isDisconnectMarker(l)) {
      dropLine = true;
      dropDetail = l.substr(0, 200);
    } else if (isInWorldMarker(l)) {
      inWorldLine = true;
    }
  }
  if (state_ == State::Observing) {
    if (auto p = control_.clientPid()) pid_ = p;
    return;
  }
  switch (state_) {
    case State::Starting: {
      if (auto p = control_.clientPid()) {
        // Adopt a Client that is already in the world (Daemon restart).
        pid_ = p;
        state_ = State::InWorld;
        inWorldMs_ = now - c_.settleMs;
        lastExecutorMs_ = now;
      } else {
        downSinceMs_ = now;
        startLogin();
      }
      break;
    }
    case State::LoggingIn: {
      if (!pid_) pid_ = control_.clientPid();
      if (inWorldLine) sawInWorld_ = true;
      if (dropLine) sawInWorld_ = false;
      if (sawInWorld_ && pid_) {
        state_ = State::InWorld;
        inWorldMs_ = now;
        lastExecutorMs_ = now;
        bus_.emit(ev::SessionInWorld{*pid_, attempts_, now - loginStartMs_});
        if (downSinceMs_) bus_.emit(ev::SessionRestored{attempts_, (now - downSinceMs_) / 1000});
        downSinceMs_ = 0;
        attempts_ = 0;
        break;
      }
      if (!loginError.empty()) {  // the Client stays on an error box: retry now, not at the timeout
        loginFailed(loginError);
        break;
      }
      if (now >= nextClickMs_) {
        control_.clickChoose();  // autologin sometimes clicks too early
        nextClickMs_ = now + c_.chooseClickEveryMs;
      }
      if (now - loginStartMs_ > c_.loginTimeoutMs) loginFailed("timeout");
      break;
    }
    case State::InWorld: {
      if (pid_ && !control_.clientPid()) {
        bus_.emit(ev::ClientExited{*pid_});
        dropped("client_exited", "");
      } else if (dropLine) {
        dropped("link_broken", dropDetail);
      } else if (now - inWorldMs_ > c_.settleMs && now - lastExecutorMs_ > c_.bridgeStaleMs) {
        bus_.emit(ev::BridgeStale{(now - lastExecutorMs_) / 1000});
        dropped("executor_stale", "");
      }
      break;
    }
    case State::Backoff:
      if (now >= retryAtMs_) startLogin();
      break;
    case State::Observing: break;
  }
}

nlohmann::json SessionSupervisor::status() const {
  auto now = clock_.monoMs();
  nlohmann::json j = {{"state", stateName(state_)}, {"ready", ready()}, {"attempts", attempts_}};
  if (pid_) j["pid"] = *pid_;
  if (state_ == State::InWorld) j["in_world_s"] = (now - inWorldMs_) / 1000;
  if (state_ == State::LoggingIn && !loginStage_.empty()) j["login_stage"] = loginStage_;
  if (state_ == State::Backoff) j["retry_in_s"] = (retryAtMs_ - now) / 1000;
  if (downSinceMs_) j["down_s"] = (now - downSinceMs_) / 1000;
  if (!lastDropReason_.empty()) j["last_drop"] = lastDropReason_;
  return j;
}

}  // namespace tcg::features
