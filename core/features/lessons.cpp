#include "features/lessons.h"

#include <algorithm>
#include <tuple>

namespace tcg::features {

namespace {
// Immortal (20 on) and demonic (30 on) are two paths, each above the common ones.
bool cultivated(int has, int needed) { return has >= needed && (needed < 20 || has / 10 == needed / 10); }
}  // namespace

Student studentOf(const game::Character& c, int gold, const std::vector<game::Skill>& skills,
                  const std::vector<game::InventoryItem>& bag) {
  Student s{c.level, c.spirit, gold, c.classId, c.cultivation, {}, {}};
  for (const auto& k : skills) s.known[k.id] = k.level;
  s.owns = [bag](std::uint32_t item) {
    return std::any_of(bag.begin(), bag.end(), [&](const auto& i) { return i.tid == item; });
  };
  return s;
}

std::vector<Lesson> lessons(const game::SkillLessons& all, const Student& s) {
  std::vector<Lesson> out;
  auto levelOf = [&](int id) {
    auto it = s.known.find(id);
    return it == s.known.end() ? 0 : it->second;
  };
  for (const auto& [id, skill] : all) {
    auto now = static_cast<std::size_t>(std::max(0, levelOf(id)));
    if (skill.cls != s.classId || now >= skill.steps.size()) continue;
    Lesson l{&skill, static_cast<int>(now) + 1, skill.steps[now], {}};
    if (s.level < l.cost.level) l.missing.emplace_back("level");
    if (s.spirit < l.cost.spirit) l.missing.emplace_back("spirit");
    if (s.gold < l.cost.gold) l.missing.emplace_back("gold");
    if (!cultivated(s.cultivation, skill.cultivation)) l.missing.emplace_back("cultivation");
    if (std::any_of(skill.needs.begin(), skill.needs.end(), [&](const auto& n) { return levelOf(n.first) < n.second; }))
      l.missing.emplace_back("skill");
    if (now == 0 && l.cost.book && !(s.owns && s.owns(l.cost.book))) l.missing.emplace_back("book");
    out.push_back(std::move(l));
  }
  return out;
}

std::vector<Lesson> lessonPlan(const game::SkillLessons& all, const game::SkillTable& table, Student s) {
  auto rank = [&](const Lesson& l) {
    auto it = table.find(l.skill->id);
    bool fights =
        it != table.end() && (it->second.type == game::skill_type::attack || it->second.type == game::skill_type::curse);
    return std::tuple(!fights, l.cost.level, l.cost.spirit, l.skill->id);
  };
  std::vector<Lesson> plan;
  for (;;) {
    auto open = lessons(all, s);
    std::erase_if(open, [](const Lesson& l) { return !l.missing.empty(); });
    if (open.empty()) return plan;
    auto next = *std::min_element(open.begin(), open.end(), [&](const Lesson& a, const Lesson& b) { return rank(a) < rank(b); });
    s.spirit -= next.cost.spirit;
    s.gold -= next.cost.gold;
    s.known[next.skill->id] = next.toLevel;
    plan.push_back(std::move(next));
  }
}

}  // namespace tcg::features
