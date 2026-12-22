#pragma once
// Challenge coordinator (CaptchaMina, the only Challenge kind). Detects the dialog, asks the
// solver (TypeScript, Agent SDK) to read the code, types it with SetItemText and confirms
// with OnCommand("confirmar") — Client functions only, never synthetic input
// (re/notes/challenge-captchamina.md).
#include "features/executor.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace tcg::features {

class SolverLink {
 public:
  virtual ~SolverLink() = default;
  virtual bool available() const = 0;
  // Fire-and-forget; the answer arrives later through ChallengeCoordinator::onAnswer/onError.
  virtual void requestSolve(const nlohmann::json& request) = 0;
};

struct ChallengeConfig {
  std::int64_t minOpenMs = 1500;      // confirm handler refuses earlier
  std::int64_t firstRequestMs = 700;  // let the image render
  std::int64_t confirmDelayMs = 400;  // SetItemText, next tick OnCommand
  std::int64_t verifyMs = 3000;       // dialog should close after confirm
  std::int64_t solveTimeoutMs = 60000;
  std::int64_t imageTimeoutMs = 2000;  // Payload PPM dump; falls back to screenshot after this
  std::filesystem::path imageDir;      // where the Payload writes the Challenge PPM
  int maxAttempts = 4;
  // Where the image sits once the dialog is placed (Client pixels). The Client sometimes logs
  // the image position before placing the dialog, i.e. at its layout offset (32,58); then the
  // last placed position seen is used, or this one until a placed position is logged.
  std::array<int, 2> imageAt{331, 399};
};

inline constexpr int kChallengeImageOffsetX = 32, kChallengeImageOffsetY = 58;

class ChallengeCoordinator {
 public:
  ChallengeCoordinator(const ChallengeConfig& config, ActionExecutor& executor, SolverLink& solver, observability::EventBus& bus,
                       const platform::Clock& clock, bool answer = true);

  void onLogLines(const std::vector<std::string>& ecLines);
  void tick(bool dialogVisible);
  void onAnswer(const std::string& challengeId, int attempt, const std::string& code, const std::string& model,
                std::int64_t latencyMs);
  void onError(const std::string& challengeId, int attempt, const std::string& model, const std::string& error);

  bool active() const { return active_; }
  // The Account's Client process: the solver captures only that window (several Clients run).
  void setClientPid(std::optional<int> pid) { clientPid_ = pid; }
  nlohmann::json status() const;

  // Parses "TC144 captchamina: challenge N, ... control ok WxH at (X,Y)".
  struct Opened {
    int number = 0;
    std::array<int, 2> imageSize{};  // packet image w, h (texture pixels)
    std::array<int, 4> imageRect{};  // x, y, w, h in Client pixels
  };
  static std::optional<Opened> parseOpened(const std::string& line);
  const std::array<int, 4>& imageRect() const { return imageRect_; }

 private:
  void request();
  void sendSolve();
  bool imageReady() const;
  void close(const std::string& outcome);

  ChallengeConfig c_;
  ActionExecutor& exec_;
  SolverLink& solver_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  bool answer_;

  bool active_ = false;
  std::string id_;
  int number_ = 0;
  std::array<int, 2> imageSize_{};
  std::array<int, 4> imageRect_{};
  bool haveRect_ = false;
  std::optional<int> clientPid_;
  std::int64_t openedMs_ = 0;
  int attempt_ = 0;
  bool waitingSolver_ = false;
  bool waitingImage_ = false;
  std::int64_t requestedMs_ = 0;
  std::int64_t imageRequestedMs_ = 0;
  std::string imagePath_;
  std::string code_;
  std::int64_t typedMs_ = 0;
  bool confirmed_ = false;
  std::int64_t confirmedMs_ = 0;
  bool gaveUp_ = false;
  bool answered_ = false;
  int solved_ = 0, failed_ = 0;
};

}  // namespace tcg::features
