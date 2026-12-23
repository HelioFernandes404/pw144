#include "features/farm/rotation.h"

#include <algorithm>
#include <tuple>

namespace tcg::features {

namespace {
const game::Skill* learned(const std::vector<game::Skill>& skills, int id) {
  auto s = std::find_if(skills.begin(), skills.end(), [&](const game::Skill& k) { return k.id == id; });
  return s == skills.end() ? nullptr : &*s;
}
bool contains(const std::vector<int>& list, int id) { return std::find(list.begin(), list.end(), id) != list.end(); }
}  // namespace

const game::SkillInfo* Rotation::info(int skill) const {
  auto it = c_.skillTable.find(skill);
  return it == c_.skillTable.end() ? nullptr : &it->second;
}

bool Rotation::affordable(int skill, const FarmView& v) const {
  const auto* i = info(skill);
  return !i || i->mp <= (v.vitals ? v.vitals->mp : 0);
}

std::vector<int> Rotation::comboReady(const FarmView& v) const {
  std::vector<int> out;
  if (!v.skills) return out;
  for (int id : c_.combo) {
    const auto* s = learned(*v.skills, id);
    if (s && s->level > 0 && s->cooldownMs <= 0 && affordable(id, v)) out.push_back(id);
  }
  return out;
}

std::vector<int> Rotation::ready(const FarmView& v) const {
  if (!v.skills) return {};
  if (!c_.combo.empty()) return comboReady(v);
  std::vector<std::tuple<int, int, int>> cands;  // curses first, then the longest cooldown, then id
  for (const auto& s : *v.skills) {
    if (s.cooldownMs > 0 || s.level <= 0 || contains(c_.excludeSkills, s.id) || !affordable(s.id, v)) continue;
    const auto* i = info(s.id);
    bool curse = i && i->type == game::skill_type::curse;
    bool offensive =
        i && (curse || i->type == game::skill_type::attack) && (i->cls == c_.classId || i->cls == -1 || i->cls == 255);
    if (!contains(c_.skills, s.id) && !(c_.autoRotation && offensive)) continue;
    cands.emplace_back(curse ? 0 : 1, i ? -i->cooldownMs : 0, s.id);
  }
  std::sort(cands.begin(), cands.end());
  std::vector<int> out;
  for (const auto& c : cands) out.push_back(std::get<2>(c));
  return out;
}

bool Rotation::cast(const FarmView& v) {
  auto now = clock_.monoMs();
  if (!v.skills || now - lastCastMs_ < c_.skillGapMs || now < nextCastMs_) return false;
  for (int id : ready(v)) {
    if (!exec_.castSkill(id)) continue;
    lastCastMs_ = now;
    const auto* i = info(id);
    nextCastMs_ = now + (i ? i->executeMs : 0);
    return true;
  }
  return false;
}

bool Rotation::buff(const FarmView& v) {
  if (c_.buffs.empty() || !v.skills || !v.vitals) return false;
  auto now = clock_.monoMs();
  if (now < nextCastMs_) return false;
  for (int id : c_.buffs) {
    const auto* s = learned(*v.skills, id);
    if (!s || s->cooldownMs > 0 || !affordable(id, v)) continue;
    auto last = lastBuffMs_.find(id);
    if (last != lastBuffMs_.end() && now - last->second < c_.buffEveryMs) continue;
    if (!exec_.castSkill(id)) continue;
    lastBuffMs_[id] = now;
    const auto* i = info(id);
    nextCastMs_ = now + (i ? i->executeMs : 0) + 300;
    return true;
  }
  return false;
}

bool Rotation::guard(const FarmView& v, int attackers) {
  if (c_.guards.empty() || !v.skills || !v.vitals || v.vitals->maxHp <= 0) return false;
  bool hurt = v.vitals->hp * 100.0 < c_.guardHpPct * v.vitals->maxHp;
  if (attackers <= 0 || (!hurt && attackers < c_.guardAttackers)) return false;
  auto now = clock_.monoMs();
  if (now - lastCastMs_ < c_.skillGapMs || now < nextCastMs_) return false;
  for (int id : c_.guards) {
    const auto* s = learned(*v.skills, id);
    if (!s || s->level <= 0 || s->cooldownMs > 0 || !affordable(id, v) || !exec_.castSkill(id)) continue;
    lastCastMs_ = now;
    const auto* i = info(id);
    nextCastMs_ = now + (i ? i->executeMs : 0);
    return true;
  }
  return false;
}

}  // namespace tcg::features
