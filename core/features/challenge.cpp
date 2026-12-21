#include "features/challenge.h"

#include <regex>

namespace tcg::features {

namespace ev = tcg::events;

ChallengeCoordinator::ChallengeCoordinator(ChallengeConfig config, ActionExecutor& executor, SolverLink& solver,
                                           observability::EventBus& bus, const platform::Clock& clock, bool answer)
    : c_(config), exec_(executor), solver_(solver), bus_(bus), clock_(clock), answer_(answer) {}

std::optional<ChallengeCoordinator::Opened> ChallengeCoordinator::parseOpened(const std::string& line) {
  static const std::regex re(R"(TC144 captchamina: challenge (\d+).*control ok (\d+)x(\d+) at \((-?\d+),(-?\d+)\))");
  std::smatch m;
  if (!std::regex_search(line, m, re)) return std::nullopt;
  Opened o;
  o.number = std::stoi(m[1]);
  o.imageRect = {std::stoi(m[4]), std::stoi(m[5]), std::stoi(m[2]), std::stoi(m[3])};
  return o;
}

void ChallengeCoordinator::onLogLines(const std::vector<std::string>& lines) {
  for (auto& l : lines) {
    if (auto o = parseOpened(l)) {
      number_ = o->number;
      imageRect_ = o->imageRect;
      if (imageRect_[0] == kChallengeImageOffsetX && imageRect_[1] == kChallengeImageOffsetY) {
        imageRect_[0] = c_.imageAt[0];  // logged before the dialog was placed
        imageRect_[1] = c_.imageAt[1];
      } else {
        c_.imageAt = {imageRect_[0], imageRect_[1]};
      }
      haveRect_ = true;
    } else if (l.find("TC144 captchamina: punished") != std::string::npos) {
      bus_.emit(ev::ChallengePunished{l.substr(0, 200)});
    }
  }
}

void ChallengeCoordinator::tick(bool visible) {
  auto now = clock_.monoMs();
  if (!visible) {
    if (active_) close(answered_ ? "solved" : "closed");
    return;
  }
  if (!active_) {
    active_ = true;
    id_ = "C" + platform::stampUtc(clock_.epochMs());
    openedMs_ = now;
    attempt_ = 0;
    waitingSolver_ = confirmed_ = gaveUp_ = answered_ = false;
    code_.clear();
    typedMs_ = 0;
    bus_.emit(ev::ChallengeOpened{id_, number_, "captchamina"});
    return;
  }
  if (gaveUp_ || !answer_) return;
  if (!code_.empty() && !confirmed_) {
    if (now - typedMs_ >= c_.confirmDelayMs && now - openedMs_ >= c_.minOpenMs) {
      exec_.dialogCommand(kChallengeDialog, kChallengeConfirm);
      confirmed_ = true;
      confirmedMs_ = now;
      answered_ = true;
      bus_.emit(ev::ChallengeAnswered{id_, attempt_, code_});
    }
    return;
  }
  if (confirmed_) {
    if (now - confirmedMs_ < c_.verifyMs) return;
    confirmed_ = false;  // still open: wrong code or new image; read again
    code_.clear();
  }
  if (waitingSolver_) {
    if (now - requestedMs_ > c_.solveTimeoutMs) {
      waitingSolver_ = false;
      bus_.emit(ev::ChallengeReadFailed{id_, attempt_, "", "solver timeout"});
    }
    return;
  }
  if (now - openedMs_ < c_.firstRequestMs) return;
  if (attempt_ >= c_.maxAttempts) {
    gaveUp_ = true;
    ++failed_;
    return;
  }
  if (!solver_.available()) return;
  request();
}

void ChallengeCoordinator::request() {
  ++attempt_;
  waitingSolver_ = true;
  requestedMs_ = clock_.monoMs();
  nlohmann::json req = {{"type", "challenge.solve"}, {"challenge_id", id_}, {"attempt", attempt_}, {"number", number_}};
  if (clientPid_) req["pid"] = *clientPid_;
  if (haveRect_) {
    auto& r = imageRect_;
    req["image_rect"] = {r[0], r[1], r[2], r[3]};
    req["dialog_rect"] = {r[0] - 32, r[1] - 58, 320, 340};  // image control sits at (32,58)
  }
  bus_.emit(ev::ChallengeSolveRequested{id_, attempt_});
  solver_.requestSolve(req);
}

void ChallengeCoordinator::onAnswer(const std::string& id, int attempt, const std::string& code, const std::string& model,
                                    std::int64_t latencyMs) {
  if (!active_ || id != id_ || attempt != attempt_ || !waitingSolver_) return;
  waitingSolver_ = false;
  bus_.emit(ev::ChallengeAnswerRead{id_, attempt_, code, model, latencyMs});
  std::string clean;
  for (char ch : code)
    if (std::isalnum(static_cast<unsigned char>(ch))) clean += static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  if (clean.size() < 3 || clean.size() > 10) {
    bus_.emit(ev::ChallengeReadFailed{id_, attempt_, model, "invalid code: " + code});
    return;
  }
  code_ = clean;
  exec_.setItemText(kChallengeDialog, kChallengeEdit, code_);
  typedMs_ = clock_.monoMs();
}

void ChallengeCoordinator::onError(const std::string& id, int attempt, const std::string& model, const std::string& error) {
  if (!active_ || id != id_ || attempt != attempt_) return;
  waitingSolver_ = false;
  bus_.emit(ev::ChallengeReadFailed{id_, attempt_, model, error});
}

void ChallengeCoordinator::close(const std::string& outcome) {
  if (outcome == "solved") ++solved_;
  bus_.emit(ev::ChallengeClosed{id_, outcome, attempt_, clock_.monoMs() - openedMs_});
  active_ = false;
  haveRect_ = false;
}

nlohmann::json ChallengeCoordinator::status() const {
  nlohmann::json j = {{"active", active_}, {"solved", solved_}, {"gave_up", failed_}};
  if (active_) j.update({{"challenge_id", id_}, {"attempt", attempt_}, {"waiting_solver", waitingSolver_}});
  return j;
}

}  // namespace tcg::features
