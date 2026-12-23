#pragma once
// One Task the user asked for by name (tcg quest accept, deliver, do): what comes next, or how it
// ended. Pure over what memory says; QuestEngine carries the step out.
#include "features/quest/active_tasks.h"
#include "features/quest/config.h"

#include <cstdint>
#include <string>
#include <vector>

namespace tcg::features {

struct Errand {
  // Do: accept when needed, the objectives, the hand-in.
  enum class Kind { Accept, Deliver, Do };
  Kind kind = Kind::Do;
  std::uint32_t task = 0;  // the root
  bool seenActive = false;
};

struct ErrandStep {
  // Work: the workable step of the Task. Wait: the server or time ends the current one.
  enum class What { Accept, Work, Wait, Done, Fail };
  What what = What::Fail;
  std::string reason;  // Fail
};

// Why the server would not give `t` now ("" = it would): the Client's own checks, none of Auto
// Quest's preferences. `v` needs character, active and finished.
std::string acceptBlock(const game::TaskInfo& t, const QuestView& v);

// `works`: the last look at the active Tasks; `info`: the root in the catalog, null when unknown.
ErrandStep errandStep(const Errand& e, const game::TaskInfo* info, const QuestView& v, const std::vector<ActiveWork>& works);

}  // namespace tcg::features
