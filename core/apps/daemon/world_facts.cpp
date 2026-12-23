#include "apps/daemon/world_facts.h"

#include "game/levels.h"
#include "game/mobs.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace tcg::daemon {

using nlohmann::json;

json mapPoint(double x, double z) { return {std::round((x / 10 + 400) * 10) / 10, std::round((z / 10 + 550) * 10) / 10}; }

std::string plainText(const std::string& s) {
  static const char* kBase = "aaaaaaaceeeeiiiidnooooo ouuuuypsaaaaaaaceeeeiiiidnooooo ouuuuypy";  // U+00C0..U+00FF
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    auto c = static_cast<unsigned char>(s[i]);
    if (c == 0xC3 && i + 1 < s.size())
      out += kBase[(static_cast<unsigned char>(s[++i]) - 0x80) & 0x3F];
    else
      out += static_cast<char>(std::tolower(c));
  }
  return out;
}

json socketError(const std::string& why) { return {{"type", "error"}, {"error", why}}; }

WorldFacts::WorldFacts(const config::AccountConfig& acc)
    : npcNames_(game::loadNpcNames(acc.original)),
      items_(game::loadItems(acc.original)),
      shops_(game::loadShops(acc.original)),
      hatchers_(game::loadHatchers(acc.original)),
      lessons_(game::loadSkillLessons(acc.skillTable.parent_path() / "skill-learning.jsonl")),
      trainers_(game::loadTrainers(acc.original)),
      levelExp_(game::loadLevelExp(acc.original)) {}

std::string WorldFacts::npcName(std::uint32_t tid) const {
  auto it = npcNames_.find(tid);
  return it == npcNames_.end() ? "" : it->second;
}

const game::ItemInfo* WorldFacts::item(std::uint32_t tid) const {
  auto it = items_.find(tid);
  return it == items_.end() ? nullptr : &it->second;
}

std::string WorldFacts::itemName(std::uint32_t tid) const {
  const auto* i = item(tid);
  return i ? i->name : "";
}

json WorldFacts::itemJson(std::uint32_t tid, int count) const {
  json e{{"item", tid}, {"count", count}};
  if (const auto* i = item(tid)) e["name"] = i->name;
  return e;
}

json WorldFacts::routeJson(const game::TeleportRoute& r) const {
  json hops = json::array();
  for (const auto& h : r.hops)
    hops.push_back({{"npc", h.tid},
                    {"name", npcName(h.tid)},
                    {"map", mapPoint(h.x, h.z)},
                    {"to", mapPoint(h.landX, h.landZ)},
                    {"fee", h.fee}});
  return {{"hops", hops}, {"fee", r.fee}, {"walk_m", std::round(r.walkM)}};
}

const std::vector<game::ShopGood>& WorldFacts::shop(std::uint32_t npc) const {
  static const std::vector<game::ShopGood> kNone;
  auto it = shops_.find(npc);
  return it == shops_.end() ? kNone : it->second;
}

const game::ShopGood* WorldFacts::good(std::uint32_t npc, const json& item, json& err) const {
  std::vector<const game::ShopGood*> found;
  auto wanted = item.is_string() ? plainText(item.get<std::string>()) : "";
  for (const auto& g : shop(npc)) {
    if (item.is_number_unsigned() && g.tid == item.get<std::uint32_t>()) return &g;
    if (wanted.empty()) continue;
    auto name = plainText(itemName(g.tid));
    if (name == wanted) return &g;
    if (name.find(wanted) != std::string::npos) found.push_back(&g);
  }
  if (found.size() == 1) return found.front();
  err = socketError(found.empty() ? "that NPC does not sell it: tcg npc shop" : "more than one item matches");
  for (const auto* g : found) err["candidates"].push_back(itemJson(g->tid, 1));
  return nullptr;
}

std::uint32_t WorldFacts::byName(const std::unordered_map<std::uint32_t, std::string>& names,
                                 const std::unordered_map<std::uint32_t, std::vector<features::QuestPoint>>& spawns,
                                 const std::string& name, const platform::Vec3& here, json& err) const {
  constexpr std::size_t kCandidates = 10;
  struct Match {
    double d;
    std::uint32_t tid;
  };
  std::vector<Match> whole, part;
  auto wanted = plainText(name);
  for (const auto& [tid, n] : names) {
    auto p = plainText(n);
    if (wanted.empty() || p.find(wanted) == std::string::npos) continue;
    auto at = spawns.find(tid);
    if (at == spawns.end() || at->second.empty()) continue;
    double d = 1e18;
    for (const auto& s : at->second) d = std::min(d, features::distanceTo(here, s));
    (p == wanted ? whole : part).push_back({d, tid});
  }
  auto& found = whole.empty() ? part : whole;
  std::sort(found.begin(), found.end(), [](const Match& a, const Match& b) { return a.d < b.d; });
  if (found.empty()) return err = socketError("nothing of that name in the world"), 0U;
  if (!whole.empty() || found.size() == 1) return found.front().tid;
  err = socketError("more than one name matches");
  for (std::size_t i = 0; i < found.size() && i < kCandidates; ++i)
    err["candidates"].push_back(
        {{"tid", found[i].tid}, {"name", names.at(found[i].tid)}, {"distance_m", std::round(found[i].d)}});
  return 0;
}

std::vector<std::uint32_t> WorldFacts::trainersOf(int skill) const {
  std::vector<std::uint32_t> out;
  for (const auto& [npc, taught] : trainers_)
    if (taught.contains(skill)) out.push_back(npc);
  return out;
}

json WorldFacts::lessonJson(const features::Lesson& l) const {
  const auto& s = *l.skill;
  json e{{"skill", s.id}, {"name", s.name}, {"to_level", l.toLevel}, {"spirit", l.cost.spirit}, {"gold", l.cost.gold}};
  e["character_level"] = l.cost.level;
  if (s.cultivation > 0) e["cultivation"] = s.cultivation;
  for (const auto& [id, level] : s.needs) {
    auto it = lessons_.find(id);
    e["needs"].push_back({{"skill", id}, {"name", it == lessons_.end() ? "" : it->second.name}, {"level", level}});
  }
  if (l.toLevel == 1 && l.cost.book) e["book"] = itemJson(l.cost.book, 1);
  if (!l.missing.empty()) e["missing"] = l.missing;
  return e;
}

int WorldFacts::expToLeave(int level) const { return game::expToLeave(levelExp_, level); }

}  // namespace tcg::daemon
