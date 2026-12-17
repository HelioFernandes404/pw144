#pragma once
// Lua Bridge executor (interim, ADR 0001). Protocol: docs/protocol/bridge.md.
//   <logs>/bridge.cmd    written by the Daemon: "v1" then "<seq>\t<epoch>\t<verb>\t<args...>" lines
//   <logs>/bridge.state  written by Lua (~2 Hz): "v1\t<epoch>\t<challenge 0|1>\t<last seq>\t<error>"
#include "features/executor.h"
#include "platform/clock.h"

#include <deque>
#include <filesystem>

namespace tcg::features {

class BridgeExecutor final : public ActionExecutor {
 public:
  BridgeExecutor(std::filesystem::path logsDir, const platform::Clock& clock, int staleAfterS = 5);
  std::optional<ExecutorState> poll() override;
  void moveTo(const platform::Vec3& destination) override;
  void gather(std::uint32_t mineId) override;
  void stop() override;
  void setItemText(const std::string& dialog, const std::string& item, const std::string& text) override;
  void dialogCommand(const std::string& dialog, const std::string& command) override;

  // Age of bridge.state in seconds (nullopt when missing); used to detect a dead Bridge.
  std::optional<double> stateAge() const;
  static std::optional<ExecutorState> parseState(const std::string& text);

 private:
  void push(const std::string& verbAndArgs);
  void flush();

  std::filesystem::path logs_;
  const platform::Clock& clock_;
  int staleAfterS_;
  std::uint64_t seq_;
  std::deque<std::pair<std::uint64_t, std::string>> pending_;
  std::uint64_t acked_ = 0;
  std::optional<ExecutorState> lastGood_;  // Lua writes non-atomically: bridge partial reads
};

}  // namespace tcg::features
