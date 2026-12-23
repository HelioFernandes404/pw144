// Learning skills from the class trainers (tcg skill learn), a part of JobDesk.
#include "apps/daemon/job_desk.h"
#include "features/quest/active_tasks.h"

#include <algorithm>
#include <cmath>

namespace tcg::daemon {

using features::Lesson;
using nlohmann::json;

namespace {

constexpr std::int64_t kNextMs = 1500;  // between two lessons: gold and spirit follow the skill

// Nullopt: not readable now.
std::optional<features::Student> student(const features::QuestView& v) {
  if (!v.host || !v.character || !v.money || !v.skills || !v.items) return std::nullopt;
  return features::studentOf(*v.character, *v.money, *v.skills, *v.items);
}

int levelIn(const features::QuestView& v, int skill) {
  if (v.skills)
    for (const auto& s : *v.skills)
      if (s.id == skill) return s.level;
  return 0;
}

}  // namespace

std::optional<JobDesk::Trainer> JobDesk::trainerFor(int skill, const View& v) const {
  return nearestOf(facts_.trainersOf(skill), v);
}

std::optional<JobDesk::Trainer> JobDesk::nearestOf(const std::vector<std::uint32_t>& npcs, const View& v) const {
  const auto& c = near_;
  std::optional<Trainer> best;
  for (auto npc : npcs) {
    if (!v.host || !c.npcSpawns.contains(npc)) continue;
    auto way = features::wayTo(c, c.npcSpawns, npc, v);
    double d = features::distanceTo(v.host->position, way.at);
    if (way.reason.empty() && (!best || d < best->distanceM)) best = Trainer{npc, way.at, d};
  }
  return best;
}

std::vector<Lesson> JobDesk::lessonsNow(const View& v, const std::set<int>& without) const {
  auto who = student(v);
  if (!who) return {};
  std::map<int, bool> taught;
  game::SkillLessons open;
  for (const auto& [id, skill] : facts_.lessons())
    if (skill.cls == who->classId && !without.contains(id)) open.emplace(id, skill);
  auto plan = features::lessonPlan(open, kit_.farm().skillTable(), *who);
  std::erase_if(plan, [&](Lesson& l) {
    l.skill = &facts_.lessons().at(l.skill->id);  // `open` ends here
    auto [it, fresh] = taught.try_emplace(l.skill->id, false);
    if (fresh) it->second = trainerFor(l.skill->id, v).has_value();
    return !it->second;
  });
  return plan;
}

std::optional<Lesson> JobDesk::lessonOf(const json& skill, const View& v, json& err) const {
  auto wanted = skill.is_string() ? plainText(skill.get<std::string>()) : "";
  std::vector<Lesson> found;
  auto who = student(v);
  if (!who) return std::nullopt;
  for (auto& l : features::lessons(facts_.lessons(), *who)) {
    auto name = plainText(l.skill->name);
    if ((skill.is_number() && l.skill->id == skill.get<int>()) || (!wanted.empty() && name == wanted)) return l;
    if (!wanted.empty() && name.find(wanted) != std::string::npos) found.push_back(std::move(l));
  }
  if (found.size() == 1) return found.front();
  err = socketError(found.empty() ? "no such skill to learn for this class: tcg skill list" : "more than one skill matches");
  for (const auto& l : found) err["candidates"].push_back({{"skill", l.skill->id}, {"name", l.skill->name}});
  return std::nullopt;
}

json JobDesk::startLearn(const json& req, const View& v) {
  auto who = student(v);
  if (!who) return socketError("skills, gold and bag are not readable now");
  bool all = req.value("all", false);
  std::vector<Lesson> plan;
  if (all) {
    plan = lessonsNow(v, {});
    if (plan.empty()) return socketError("nothing to learn now: tcg skill list");
  } else {
    json err;
    auto one = req.contains("skill") ? lessonOf(req["skill"], v, err) : std::nullopt;
    if (!one) return err.is_null() ? socketError("which skill?") : err;
    if (!one->missing.empty()) {
      auto e = socketError("it cannot be learned now");
      e["lesson"] = facts_.lessonJson(*one);
      return e;
    }
    plan = {*one};
  }
  auto trainer = trainerFor(plan.front().skill->id, v);
  if (!trainer) return socketError("no trainer of it in reach");
  json what{{"lessons", json::array()}, {"spirit", 0}, {"gold", 0}};
  long long spirit = 0, gold = 0;
  for (const auto& l : plan) {
    what["lessons"].push_back(facts_.lessonJson(l));
    spirit += l.cost.spirit;
    gold += l.cost.gold;
  }
  what.update({{"spirit", spirit}, {"gold", gold}, {"have", {{"spirit", who->spirit}, {"gold", who->gold}}}});
  what["trainer"] = {{"npc", trainer->npc},
                     {"name", facts_.npcName(trainer->npc)},
                     {"map", mapPoint(trainer->at.x, trainer->at.z)},
                     {"distance_m", std::round(trainer->distanceM)}};
  if (req.value("dry_run", false)) return {{"type", "dry_run"}, {"what", what}};
  open("learn", std::move(what), v);
  kit_.nav().allowTeleports(false);
  learn_ = Learn{};
  learn_->all = all;
  visitTrainer(plan.front(), *trainer, v);
  return opened();
}

void JobDesk::visitTrainer(const Lesson& l, const Trainer& t, const View& v) {
  if (!learn_) return;
  learn_->skill = l.skill->id;
  learn_->toLevel = l.toLevel;
  learn_->nextMs = -1;
  features::NpcRequest ask{features::NpcRequest::Kind::Learn, static_cast<std::uint32_t>(l.skill->id), 0, 1, 0};
  visit_.start({t.npc, {t.at.x, t.at.y, t.at.z}, ask}, levelIn(v, l.skill->id), v.canFly);
}

void JobDesk::tickLearn(const View& v) {
  using State = features::NpcVisit::State;
  if (!learn_ || !v.host || !student(v)) return;
  if (learn_->nextMs >= 0) {
    if (s_.clock.monoMs() >= learn_->nextMs) lessonOver(v);
    return;
  }
  auto st = visit_.tick({v.host->position, v.motion}, v.move, v.npcs, levelIn(v, learn_->skill));
  if (st == State::Done) {
    learn_->learned.push_back(
        {{"skill", learn_->skill}, {"name", facts_.lessons().at(learn_->skill).name}, {"level", levelIn(v, learn_->skill)}});
  } else if (st == State::Failed) {
    // One lesson refused does not end the others; a trainer out of reach does.
    learn_->refused.insert(learn_->skill);
    if (!learn_->all || visit_.reason() != "refused") {
      job_.result["learned"] = learn_->learned;
      return close("failed", std::string(visit_.reason()));
    }
  } else {
    return setPaused(st == State::Paused, visit_.reason());
  }
  learn_->nextMs = s_.clock.monoMs() + kNextMs;
}

// The next lesson, or the end of the job.
void JobDesk::lessonOver(const View& v) {
  auto who = student(v);
  if (!learn_ || !who) return;
  job_.result = {{"learned", learn_->learned}, {"spirit", who->spirit}, {"gold", who->gold}};
  if (money_) job_.result["gold_spent"] = *money_ - who->gold;
  if (!learn_->refused.empty()) job_.result["refused"] = learn_->refused;
  if (learn_->all)
    if (auto plan = lessonsNow(v, learn_->refused); !plan.empty())
      if (auto t = trainerFor(plan.front().skill->id, v)) return visitTrainer(plan.front(), *t, v);
  if (learn_->learned.empty()) return close("failed", "refused");
  close("done", "");
}

}  // namespace tcg::daemon
