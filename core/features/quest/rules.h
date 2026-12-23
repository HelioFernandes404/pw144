#pragma once
// The rules of Tasks, pure functions over what memory and the catalog say: is it done, what does
// it still need, may the character take it, where is the nearest spawn.
#include "features/quest/config.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tcg::features {

using Items = std::vector<game::InventoryItem>;
using SpawnMap = std::unordered_map<std::uint32_t, std::vector<QuestPoint>>;

const game::ActiveQuest* findActive(const std::vector<game::ActiveQuest>& list, std::uint32_t id);

bool objectiveDone(const game::QuestMonster& m, const Items* items);
// Every objective met. `nowUnix` is wall-clock unix seconds for method 5.
bool questComplete(const game::ActiveQuest& q, const Items* items, std::int64_t nowUnix = 0);
// Kills and drops so far, summed over the monsters of the task.
int huntProgress(const game::ActiveQuest& q, const Items* items);
// First item required to accept `t` that is missing (into `tid`), and how many units are missing.
int missingNeeded(const game::TaskInfo& t, const Items* items, std::uint32_t& tid);

// Tasks worked on: without the excluded roots (TK) and every step under them.
std::vector<game::ActiveQuest> withoutRoots(const std::vector<game::ActiveQuest>& all, const std::set<std::uint32_t>& roots);

// Why a wanted monster is too much for the character ("" = it is not).
std::string monsterFilter(const QuestConfig& c, std::uint32_t tid, int level);
// Why a catalog task is not eligible by kind ("" = eligible).
std::string kindFilter(const QuestConfig& c, const game::TaskInfo& t, int level, bool factsLoaded);

// Nearest walkable spawn of `tid` (any, with wings), none near a `tried` one. `cross`: when there is none, one on
// another island that a planned trip reaches.
std::optional<QuestPoint> nearestSpawn(const QuestConfig& c, const SpawnMap& spawns, std::uint32_t tid,
                                       const platform::Vec3& from, bool cross, const std::vector<QuestPoint>& tried = {},
                                       bool wings = false);

// Walkable spawns of `tids` within rangeM of `centre`: the stops of a hunt.
std::vector<QuestPoint> spawnsAround(const QuestConfig& c, const std::set<std::uint32_t>& tids, const QuestPoint& centre,
                                     double rangeM);

// The Task is for the class (an unknown class passes).
bool classAllowed(const game::TaskInfo& t, int classId);
// Enough of the Tasks that must come first are finished.
bool premisesMet(const game::TaskInfo& t, const std::set<std::uint32_t>& finished);

// Whether a task may be accepted now.
struct Eligibility {
  // Not of interest: no giver, placeholder data, another activity's, outside the level band.
  bool relevant = false;
  std::string rejected;  // why not; "" = a candidate
  double giverM = 0;     // candidate: distance to its giver
  bool candidate() const { return relevant && rejected.empty(); }
};
// `v` needs host, character, active and finished. skipped: refused a while ago.
Eligibility eligibility(const QuestConfig& c, const game::TaskInfo& t, const QuestView& v, bool skipped, bool factsLoaded,
                        bool cross);

}  // namespace tcg::features
