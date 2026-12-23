// tcg skill: what may be learned, what it lacks, the order of --all; the data files behind it.
#include "features/lessons.h"
#include "features/quest/errand.h"
#include "features/quest/explain.h"
#include "features/quest/rules.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <filesystem>

using namespace tcg;
using features::Student;

namespace {

std::filesystem::path root() { return TCG_SOURCE_DIR; }

const game::SkillLessons& real() {
  static const auto kAll = game::loadSkillLessons(root() / "re" / "data" / "skill-learning.jsonl");
  return kAll;
}

// Account 4 as read on 2026-12-22.
Student priest() {
  Student s{18, 29772, 37766, 7, 1, {{113, 1}, {125, 3}, {127, 2}, {167, 1}, {190, 1}, {1015, 1}}, {}};
  return s;
}

const features::Lesson* of(const std::vector<features::Lesson>& all, int id) {
  auto it = std::find_if(all.begin(), all.end(), [&](const auto& l) { return l.skill->id == id; });
  return it == all.end() ? nullptr : &*it;
}

}  // namespace

TEST_CASE("lessons: the next level of each skill, its cost and what is missing") {
  auto s = priest();
  auto all = features::lessons(real(), s);
  const auto* arrow = of(all, 125);
  REQUIRE(arrow);
  CHECK(arrow->toLevel == 4);
  CHECK(arrow->cost.level == 15);
  CHECK(arrow->cost.spirit == 2800);
  CHECK(arrow->cost.gold == 280);
  CHECK(arrow->missing.empty());
  CHECK(of(all, 128)->missing.empty());  // cultivation 1, needs 127
  CHECK(of(all, 126)->missing == std::vector<std::string>{"level", "cultivation", "skill"});
  CHECK_FALSE(of(all, 1));  // another class
  s.spirit = 100, s.gold = 100;
  CHECK(of(features::lessons(real(), s), 125)->missing == std::vector<std::string>{"spirit", "gold"});
  s = priest();
  s.known.erase(127);
  CHECK(of(features::lessons(real(), s), 128)->missing == std::vector<std::string>{"skill"});
  s.known[125] = 10;
  CHECK_FALSE(of(features::lessons(real(), s), 125));
}

TEST_CASE("lessons: --all pays each one before the next, attacks first") {
  auto table = game::loadSkillTable(root() / "re" / "data" / "skills.jsonl");
  auto s = priest();
  auto plan = features::lessonPlan(real(), table, s);
  REQUIRE(plan.size() > 3);
  int spirit = 0, gold = 0;
  std::map<int, int> known = s.known;
  for (const auto& l : plan) {
    spirit += l.cost.spirit, gold += l.cost.gold;
    CHECK(l.toLevel == known[l.skill->id] + 1);
    known[l.skill->id] = l.toLevel;
  }
  CHECK(spirit <= s.spirit);
  CHECK(gold <= s.gold);
  CHECK(plan.front().skill->id == 127);  // Tornado 3, character level 13
  CHECK(known[125] == 4);
  CHECK(known[128] == 1);
  s.spirit = 0;
  for (const auto& l : features::lessonPlan(real(), table, s)) CHECK(l.cost.spirit == 0);
}

TEST_CASE("lessons: cultivation paths and books") {
  game::SkillLessons all{{1, {1, "a", 7, 20, {}, {{1, 0, 0, 0}}}},
                         {2, {2, "b", 7, 30, {}, {{1, 0, 0, 55}}}},
                         {3, {3, "c", 7, 5, {}, {{1, 0, 0, 0}}}}};
  Student s{90, 0, 0, 7, 30, {}, {}};
  auto l = features::lessons(all, s);
  CHECK(of(l, 1)->missing == std::vector<std::string>{"cultivation"});
  CHECK(of(l, 2)->missing == std::vector<std::string>{"book"});
  CHECK(of(l, 3)->missing.empty());
  s.owns = [](std::uint32_t item) { return item == 55; };
  CHECK(of(features::lessons(all, s), 2)->missing.empty());
}

TEST_CASE("real data: trainers and the classes of Tasks") {
  auto install = root() / "The Classic PW 1.4.4";
  CHECK(real().size() == 949);
  if (!std::filesystem::exists(install / "data" / "elements.data")) SKIP("Client install not present");
  auto trainers = game::loadTrainers(install);
  for (std::uint32_t npc : {2182, 2676, 4477, 4478, 4479, 6566, 7391, 7438, 7484}) CHECK(trainers.at(npc).contains(125));
  CHECK_FALSE(trainers.at(2166).contains(125));  // blademasters
  std::map<std::uint32_t, game::TaskInfo> tasks;
  for (auto& t : game::loadTaskFile(install / "data" / "tasks.data")) tasks[t.id] = std::move(t);
  CHECK(tasks.at(736).classes == std::vector<std::uint32_t>{3, 4});  // refused to a priest, live
  CHECK(tasks.at(407).classes == std::vector<std::uint32_t>{6, 7});
  CHECK(tasks.at(8815).classes.empty());
  CHECK(features::classAllowed(tasks.at(407), 7));
  CHECK_FALSE(features::classAllowed(tasks.at(736), 7));
  CHECK(features::classAllowed(tasks.at(736), -1));

  features::QuestView v;
  v.host = game::HostState{1, 2, {0, 0, 0}};
  v.character = game::Character{};
  v.character->level = 30;
  v.character->classId = 7;
  v.active = std::vector<game::ActiveQuest>{};
  v.finished = std::set<std::uint32_t>{};
  auto t = tasks.at(736);
  t.levelMin = 1, t.levelMax = 0, t.premises = {};
  CHECK(features::acceptBlock(t, v) == "class");
  auto why = features::whyNot({}, t, v, false);
  CHECK(std::any_of(why.begin(), why.end(), [](const auto& r) { return r.what == "class" && r.blocksAccept; }));
  features::QuestConfig c;
  c.npcSpawns[t.giverNpc] = {{0, 0, 0}};
  CHECK(features::eligibility(c, t, v, false, false, false).rejected == "class");
  v.character->classId = 3;
  CHECK(features::acceptBlock(t, v).empty());
}
