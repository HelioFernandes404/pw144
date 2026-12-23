#pragma once
// Closes the Client the way a person does: the exit window's OK saves the settings on the server, logs out
// and ends the process (re/notes/client-exit.md). A killed Client loses what was changed since the last save.
#include "features/executor.h"
#include "platform/clock.h"

#include <cstdint>
#include <functional>

namespace tcg::features {

inline constexpr const char* kExitDialog = "Win_Message2";
inline constexpr const char* kExitConfirm = "confirm";
inline constexpr std::int64_t kExitWaitMs = 12'000;  // the game itself waits up to 5 s for the save

struct ExitWait {
  std::function<bool()> running;  // the Client's process is still there
  std::function<void()> pause;    // a short sleep between looks
};

// True when the Client ended by itself. False at once when the executor does not answer (hung, disconnected)
// or the Client has no exit window; after `maxMs` when the server does not let the character go.
bool exitByWindow(ActionExecutor& exec, const platform::Clock& clock, const ExitWait& wait, std::int64_t maxMs = kExitWaitMs);

}  // namespace tcg::features
