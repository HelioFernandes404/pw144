#pragma once
// One service at an NPC (re/notes/quests.md): stand still, hello, wait, send the service, wait for
// the reply, talk again when none comes. Auto Quest and TK use it once the character is next to
// the NPC; they read the outcome from memory and decide what a refusal means.
#include "features/executor.h"
#include "game/reader.h"
#include "platform/clock.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace tcg::features {

inline constexpr const char* kNpcDialog = "Win_NPC";

struct NpcServiceConfig {
  // Stand still this long before the hello: one sent while still walking gets every service of the
  // session ignored (re/notes/quests.md, "Talk returns").
  std::int64_t settleMs = 1000;
  std::int64_t helloGapMs = 1500;  // hello, then the service
  std::int64_t replyTimeoutMs = 6000;
  int tries = 2;  // hello + service again after a silent timeout, then refused
};

struct NpcRequest {
  enum class Kind { Accept, Return, Buy, Learn, Hatch };
  Kind kind = Kind::Accept;
  std::uint32_t id = 0;      // the Task, the item to buy, the skill or the egg
  int shopIndex = 0;         // Buy: 0-based position in the NPC's sell list
  int count = 1;             // Buy
  std::uint32_t choice = 0;  // Return: 0-based reward
  int bagSlot = 0;           // Hatch: where the egg is
};

class NpcService {
 public:
  enum class Greet { Settling, Greeted, Failed };
  enum class Send { Waiting, Sent, Failed };
  enum class Reply { Waiting, Retry, Refused };

  NpcService(NpcServiceConfig config, ActionExecutor& executor, const platform::Clock& clock)
      : c_(config), exec_(executor), clock_(clock) {}

  // A new service: all tries again. Does not touch the dialog.
  void reset();
  // The character is walking: standing still starts over.
  void moving() { standMs_ = -1; }
  // Next to the NPC: hello once the character stood still long enough.
  Greet greet(const platform::Vec3& here, std::uint32_t npcId);
  // After the hello: the service, once the session is open.
  Send send(const NpcRequest& r);
  // After the service, while the outcome does not show: the dialog is closed when time is up, and
  // the caller greets again (Retry) or gives up (Refused).
  Reply overdue();
  // The NPC dialog of our hello, if still open: the character does not move while it is.
  void close();

 private:
  NpcServiceConfig c_;
  ActionExecutor& exec_;
  const platform::Clock& clock_;
  platform::Vec3 standPos_{};
  std::int64_t standMs_ = -1;  // since when the character stands at standPos_ (-1: walking)
  std::int64_t helloMs_ = 0, sentMs_ = 0;
  int tries_ = 0;
  bool open_ = false;
};

// The nearest NPC `tid` within `withinM` of `from`; null when none is loaded there.
const game::ServiceNpc* nearestNpc(const std::optional<std::vector<game::ServiceNpc>>& npcs, std::uint32_t tid,
                                   const platform::Vec3& from, double withinM);

}  // namespace tcg::features
