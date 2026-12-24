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
// Self-buff -> the effect it leaves on the character (configs/buff_str.txt; re/notes/skills.md).
// Inspirar, Força Divina, Presas Venenosas. 0: not known.
constexpr int effectOf(int skill) { return skill == 82 ? 28 : skill == 83 ? 66 : skill == 155 ? 40 : 0; }
constexpr bool tigerOnly(int skill) { return skill == 155; }
constexpr int kTigerEffect = 47;  // shown while a tiger
constexpr int kTigerForm = 112;   // Rugido do Tigre: into the form and out of it
constexpr std::int64_t kBuffRetryMs = 8'000, kBuffGiveUpMs = 60'000;
constexpr double kBuffHpPct = 35;  // too hurt to stop hitting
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

// The buff is missing, castable, and not just tried in vain.
bool Rotation::buffDue(int skill, const FarmView& v, std::int64_t now) const {
  const auto* s = v.skills ? learned(*v.skills, skill) : nullptr;
  if (!s || s->level <= 0 || s->cooldownMs > 0 || !affordable(skill, v)) return false;
  auto last = lastBuffMs_.find(skill);
  int effect = effectOf(skill);
  if (!effect || !v.effects) return last == lastBuffMs_.end() || now - last->second >= c_.buffEveryMs;
  if (contains(*v.effects, effect)) return false;
  auto tries = buffTries_.find(skill);
  return last == lastBuffMs_.end() ||
         now - last->second >= (tries != buffTries_.end() && tries->second >= 3 ? kBuffGiveUpMs : kBuffRetryMs);
}

void Rotation::castBuff(int skill, std::int64_t now) {
  const auto* i = info(skill);
  // The form shows a moment after its cast: asked again too soon it would turn back.
  buffUntilMs_ = nextCastMs_ = now + (i ? i->executeMs : 0) + (skill == kTigerForm ? 1500 : 300);
}

bool Rotation::buff(const FarmView& v) {
  if (c_.buffs.empty() || !v.skills || !v.vitals) return false;
  auto now = clock_.monoMs();
  if (now < buffUntilMs_) return true;  // a move or a hit now would cancel the cast
  if (now < nextCastMs_ || (v.motion && v.motion->env != 0)) return false;
  bool tiger = v.effects && contains(*v.effects, kTigerEffect);
  if (!tiger && v.vitals->hp * 100.0 < kBuffHpPct * v.vitals->maxHp) return false;
  if (v.effects)
    for (auto& [id, tries] : buffTries_)
      if (contains(*v.effects, effectOf(id))) tries = 0;
  bool changes = std::any_of(c_.buffs.begin(), c_.buffs.end(), tigerOnly);
  for (int id : c_.buffs) {
    bool inTiger = tigerOnly(id);
    if ((tiger && !inTiger) || !buffDue(id, v, now)) continue;
    int skill = inTiger && !tiger ? kTigerForm : id;
    if (skill == kTigerForm) {
      const auto* s = learned(*v.skills, skill);
      if (!v.effects || !s || s->cooldownMs > 0 || !affordable(skill, v)) continue;
    }
    if (!exec_.castSkill(skill)) continue;
    if (skill == id) {
      lastBuffMs_[id] = now;
      if (effectOf(id)) ++buffTries_[id];
    }
    castBuff(skill, now);
    return true;
  }
  if (!tiger || !changes) return false;
  // Done as a tiger: the combo is of the human form.
  if (const auto* s = learned(*v.skills, kTigerForm); s && s->cooldownMs <= 0 && exec_.castSkill(kTigerForm))
    castBuff(kTigerForm, now);
  return true;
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
