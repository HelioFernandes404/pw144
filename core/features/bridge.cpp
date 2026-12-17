#include "features/bridge.h"

#include "platform/files.h"

#include <cmath>
#include <sstream>
#include <vector>

namespace tcg::features {

BridgeExecutor::BridgeExecutor(std::filesystem::path logsDir, const platform::Clock& clock, int staleAfterS)
    : logs_(std::move(logsDir)), clock_(clock), staleAfterS_(staleAfterS),
      // Sequences grow across Daemon restarts: start from the wall clock in ms.
      seq_(static_cast<std::uint64_t>(clock.epochMs())) {}

std::optional<ExecutorState> BridgeExecutor::parseState(const std::string& text) {
  std::istringstream in(text);
  std::string line;
  if (!std::getline(in, line)) return std::nullopt;
  std::vector<std::string> f;
  std::string cell;
  std::istringstream ls(line);
  while (std::getline(ls, cell, '\t')) f.push_back(cell);
  if (f.size() < 4 || f[0] != "v1") return std::nullopt;
  try {
    ExecutorState s;
    s.epochS = std::stoll(f[1]);
    s.challengeVisible = f[2] == "1";
    s.lastDone = std::stoull(f[3]);
    if (f.size() > 4) s.lastError = f[4];
    return s;
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<double> BridgeExecutor::stateAge() const { return platform::ageSeconds(logs_ / "bridge.state"); }

std::optional<ExecutorState> BridgeExecutor::poll() {
  auto text = platform::readFile(logs_ / "bridge.state");
  if (!text) return std::nullopt;
  auto st = parseState(*text);
  if (!st) return std::nullopt;
  if (clock_.epochMs() / 1000 - st->epochS > staleAfterS_) return std::nullopt;
  if (st->lastDone > acked_) {
    acked_ = st->lastDone;
    bool changed = false;
    while (!pending_.empty() && pending_.front().first <= acked_) {
      pending_.pop_front();
      changed = true;
    }
    if (changed) flush();
  }
  // Commands older than 10 s are useless (the Bridge refuses them anyway): drop.
  return st;
}

void BridgeExecutor::push(const std::string& verbAndArgs) {
  ++seq_;
  pending_.emplace_back(seq_, std::to_string(seq_) + "\t" + std::to_string(clock_.epochMs() / 1000) + "\t" + verbAndArgs);
  while (pending_.size() > 16) pending_.pop_front();
  flush();
}

void BridgeExecutor::flush() {
  std::string out = "v1\n";
  for (auto& [s, line] : pending_) out += line + "\n";
  platform::atomicWrite(logs_ / "bridge.cmd", out);
}

static std::string num(double v) {
  std::ostringstream ss;
  ss.precision(2);
  ss << std::fixed << v;
  return ss.str();
}

void BridgeExecutor::moveTo(const platform::Vec3& d) { push("moveto\t" + num(d.x) + "\t" + num(d.z) + "\t" + num(d.y)); }

void BridgeExecutor::gather(std::uint32_t mineId) {
  // Lua receives the id as the signed 32-bit value PlayerAPI expects.
  push("gather\t" + std::to_string(static_cast<std::int32_t>(mineId)));
}

void BridgeExecutor::stop() { push("stop"); }

static std::string clean(std::string s) {
  for (auto& c : s)
    if (c == '\t' || c == '\n' || c == '\r') c = ' ';
  return s;
}

void BridgeExecutor::setItemText(const std::string& dialog, const std::string& item, const std::string& text) {
  push("settext\t" + clean(dialog) + "\t" + clean(item) + "\t" + clean(text));
}

void BridgeExecutor::dialogCommand(const std::string& dialog, const std::string& command) {
  push("command\t" + clean(dialog) + "\t" + clean(command));
}

}  // namespace tcg::features
