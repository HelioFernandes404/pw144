#pragma once
// How the Daemon starts, finds and closes its Account's Client (features::ClientControl).
#include "config/config.h"
#include "features/session.h"

#include <functional>
#include <utility>

namespace tcg::daemon {

// The Account's Client copy under Wine, started with the keyring's credentials.
class WineClient final : public features::ClientControl {
 public:
  WineClient(const config::AccountConfig& c, features::ActionExecutor& exec, const platform::Clock& clock)
      : c_(c), exec_(exec), clock_(clock) {}
  int launch() override;
  std::optional<int> clientPid() override;
  void closeClient() override;
  bool exitClient() override;
  // Called while the exit is waited for, so that the Daemon's watch does not take it for a stall.
  void onWait(std::function<void()> f) { onWait_ = std::move(f); }
  // Bridge only: the Lua Bridge is not loaded before login, so the pre-existing synthetic click
  // remains. With the Payload, features::LoginDriver drives the login screens instead.
  void clickChoose() override;

 private:
  const config::AccountConfig& c_;
  features::ActionExecutor& exec_;
  const platform::Clock& clock_;
  std::function<void()> onWait_;
  int launcher_ = 0;
};

// Observe mode: never touches the Client.
class PassiveClient final : public features::ClientControl {
 public:
  explicit PassiveClient(WineClient& finder) : finder_(finder) {}
  int launch() override { return 0; }
  std::optional<int> clientPid() override { return finder_.clientPid(); }
  void closeClient() override {}
  void clickChoose() override {}

 private:
  WineClient& finder_;
};

// Observe mode: reads through the Bridge, never acts.
class NullExecutor final : public features::ActionExecutor {
 public:
  explicit NullExecutor(features::ActionExecutor& reader) : reader_(reader) {}
  std::optional<features::ExecutorState> poll() override { return reader_.poll(); }
  void moveTo(const platform::Vec3&) override {}
  void gather(std::uint32_t) override {}
  void stop() override {}
  void setItemText(const std::string&, const std::string&, const std::string&) override {}
  void dialogCommand(const std::string&, const std::string&) override {}

 private:
  features::ActionExecutor& reader_;
};

}  // namespace tcg::daemon
