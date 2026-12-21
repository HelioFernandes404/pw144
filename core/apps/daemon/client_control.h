#pragma once
// How the Daemon starts, finds and closes its Account's Client (features::ClientControl).
#include "config/config.h"
#include "features/session.h"

namespace tcg::daemon {

// The Account's Client copy under Wine, started with the keyring's credentials.
class WineClient final : public features::ClientControl {
 public:
  explicit WineClient(const config::AccountConfig& c) : c_(c) {}
  int launch() override;
  std::optional<int> clientPid() override;
  void closeClient() override;
  // Payload: the server list's own "confirm" command (works on a hidden workspace). Bridge: the
  // Lua Bridge is not loaded before login, so the pre-existing synthetic click remains.
  void clickChoose() override;
  void useNative(features::ActionExecutor* exec) { native_ = exec; }

 private:
  features::ActionExecutor* native_ = nullptr;
  const config::AccountConfig& c_;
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
