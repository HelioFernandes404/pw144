#include "features/quest/public_quest.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {

using What = PublicStep::What;

const char* publicStepName(What w) {
  switch (w) {
    case What::Accept: return "accept";
    case What::Hunt: return "hunt";
    case What::Stay: return "stay";
    case What::Return: return "return";
    case What::Unknown: return "unknown";
  }
  return "?";
}

namespace {
void counts(PublicStep& out, const std::vector<game::Contributor>& from) {
  out.tids.clear();
  out.points.clear();
  for (const auto& c : from) out.tids.insert(c.tid), out.points[c.tid] = c.points;
}
}  // namespace

PublicStep publicStep(std::uint32_t root, const game::TaskInfo* info, const std::vector<game::ActiveQuest>& active,
                      const std::optional<game::PublicQuestState>& server) {
  PublicStep out;
  auto top = std::find_if(active.begin(), active.end(), [&](const auto& q) { return q.id == root && q.parent < 0; });
  if (top == active.end()) {
    out.what = What::Accept;
    return out;
  }
  auto index = static_cast<int>(top - active.begin());
  auto stage = std::find_if(active.begin(), active.end(), [&](const auto& q) { return q.parent == index; });
  if (stage == active.end()) return out;  // between two stages
  out.stage = stage->id;
  out.name = stage->name;
  counts(out, stage->contributors);
  if (info && server && server->root == root) {
    auto real = std::find_if(info->steps.begin(), info->steps.end(), [&](const auto& s) { return s.id == server->stage; });
    if (real != info->steps.end()) {
      out.stage = real->id;
      if (real->id != stage->id) out.name.clear();
      counts(out, real->contributors);
    }
  }
  if (!out.tids.empty()) {
    out.what = What::Hunt;
    return out;
  }
  out.what = What::Stay;
  if (!info) return out;
  auto at = std::find_if(info->steps.begin(), info->steps.end(), [&](const auto& s) { return s.id == out.stage; });
  if (at != info->steps.end() && std::none_of(at, info->steps.end(), [](const auto& s) { return !s.contributors.empty(); }))
    out.what = What::Return;
  return out;
}

std::vector<QuestPoint> crowdedSpawns(const std::vector<QuestPoint>& spawns, double mergeM, double nearM) {
  auto gap = [](const QuestPoint& a, const QuestPoint& b) { return std::hypot(a.x - b.x, a.z - b.z); };
  auto crowd = [&](const QuestPoint& p) {
    return std::count_if(spawns.begin(), spawns.end(), [&](const auto& s) { return gap(p, s) <= nearM; });
  };
  auto order = spawns;
  std::stable_sort(order.begin(), order.end(), [&](const auto& a, const auto& b) { return crowd(a) > crowd(b); });
  std::vector<QuestPoint> out;
  for (const auto& p : order)
    if (std::none_of(out.begin(), out.end(), [&](const auto& o) { return gap(o, p) <= mergeM; })) out.push_back(p);
  return out;
}

}  // namespace tcg::features
