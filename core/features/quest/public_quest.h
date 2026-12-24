#pragma once
// Public quest (re/notes/public-quest.md): server-wide stages that close by themselves, and a reward by
// contribution within the class. What the character should do now; pure over what memory says.
#include "features/quest/types.h"
#include "game/quests.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace tcg::features {

struct PublicStep {
  // Accept: not in it. Hunt: kills of `tids` count. Stay: a short pause, more hunting comes.
  // Return: no hunting left in this cycle, back to the NPC. Unknown: the list has no stage now.
  enum class What { Accept, Hunt, Stay, Return, Unknown };
  What what = What::Unknown;
  std::uint32_t stage = 0;
  std::string name;
  std::set<std::uint32_t> tids;
  std::map<std::uint32_t, int> points;  // of a kill
};

const char* publicStepName(PublicStep::What w);

// `info`: the root in the catalog with its steps (fillTaskFacts), null when unknown.
// `server`: the stage the server is in. The list may run ahead of it: the counters of the next stages
// already move in this one, so its steps close by themselves (live 2026-12-23).
PublicStep publicStep(std::uint32_t root, const game::TaskInfo* info, const std::vector<game::ActiveQuest>& active,
                      const std::optional<game::PublicQuestState>& server = std::nullopt);

// Where to hunt them, by air: the places with most of their spawns first, one per `mergeM`.
std::vector<QuestPoint> crowdedSpawns(const std::vector<QuestPoint>& spawns, double mergeM = 25, double nearM = 50);

}  // namespace tcg::features
