#include "features/client_exit.h"

#include <string>

namespace tcg::features {

bool exitByWindow(ActionExecutor& exec, const platform::Clock& clock, const ExitWait& wait, std::int64_t maxMs) {
  if (!wait.running() || !exec.poll()) return false;
  exec.dialogCommand(kExitDialog, kExitConfirm);
  const std::string refused = std::string("no dialog ") + kExitDialog;
  for (const auto until = clock.monoMs() + maxMs; clock.monoMs() < until;) {
    wait.pause();
    if (!wait.running()) return true;
    auto s = exec.poll();  // none while the game shuts down: keep waiting
    if (s && s->lastError.find(refused) != std::string::npos) return false;
  }
  return false;
}

}  // namespace tcg::features
