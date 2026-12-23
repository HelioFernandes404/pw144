#pragma once
// Why a Task is not offered, or cannot be done by the bot (tcg quest why).
#include "features/quest/rules.h"

#include <cstdint>
#include <string>
#include <vector>

namespace tcg::features {

struct WhyReason {
  std::string what;          // level, level_above, class (ids: those that may), prerequisite, missing_item, failed, no_giver,
                             // giver_unknown, giver_other_island, no_exp, and what kindFilter says of the kind of Task
  bool blocksAccept = true;  // false: it can be accepted, the bot cannot do it (or it is not worth it)
  int needed = 0, has = 0;   // level: levels; prerequisite: Tasks; missing_item: units
  std::vector<std::uint32_t> ids{};  // the Tasks, classes or item meant
};

// Every reason, not only the first. Empty: it can be accepted and done. Not for active Tasks.
std::vector<WhyReason> whyNot(const QuestConfig& c, const game::TaskInfo& t, const QuestView& v, bool factsLoaded);

}  // namespace tcg::features
