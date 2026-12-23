#include "features/quest/explain.h"

#include <algorithm>

namespace tcg::features {

std::vector<WhyReason> whyNot(const QuestConfig& c, const game::TaskInfo& t, const QuestView& v, bool factsLoaded) {
  std::vector<WhyReason> out;
  if (!v.character || !v.finished || !v.host) return {{"unreadable"}};
  int level = v.character->level;
  if (!t.giverNpc) out.push_back({"no_giver"});
  if (v.finished->contains(t.id)) out.push_back({"finished"});
  if (v.failed && v.failed->contains(t.id) && !t.retakeFailed) out.push_back({"failed"});
  if (level < t.levelMin) out.push_back({"level", true, t.levelMin, level});
  if (t.levelMax > 0 && level > t.levelMax) out.push_back({"level_above", true, t.levelMax, level});
  if (!classAllowed(t, v.character->classId)) out.push_back({"class", true, 0, 0, t.classes});
  if (!premisesMet(t, *v.finished)) {
    WhyReason r{"prerequisite"};
    for (auto p : t.premises) v.finished->contains(p) ? static_cast<void>(++r.has) : r.ids.push_back(p);
    r.needed = t.premisesNeeded > 0 ? t.premisesNeeded : static_cast<int>(t.premises.size());
    out.push_back(std::move(r));
  }
  const auto* items = v.items ? &*v.items : nullptr;
  for (const auto& n : t.needed) {
    int has = items ? itemCount(n.tid, *items) : 0;
    if (has < std::max(n.count, 1)) out.push_back({"missing_item", true, std::max(n.count, 1), has, {n.tid}});
  }
  if (t.giverNpc) {
    if (!c.npcSpawns.contains(t.giverNpc))
      out.push_back({"giver_unknown"});
    else if (!nearestSpawn(c, c.npcSpawns, t.giverNpc, v.host->position, true, {}, v.canFly))
      out.push_back({"giver_other_island", false});
  }
  if (c.excludedRoots.contains(t.id)) out.push_back({"tk", false});
  if (auto k = kindFilter(c, t, level, factsLoaded); !k.empty())
    out.push_back({k == "method" ? "method:" + std::to_string(t.method) : k, false});
  return out;
}

}  // namespace tcg::features
