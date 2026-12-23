#pragma once
// Which Tasks to do next for the most exp in a given time (tcg quest suggest). A pure search over
// what the data files say; the times are estimates (PlanSpeeds).
#include "features/quest/rules.h"

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace tcg::features {

// Defaults measured on account 4, level 13-16 (runs of scripts/quest-run, 2026-12-22): seven kills of
// the character's level took 209 s, flights of 102 to 754 m took 44 to 150 s.
struct PlanSpeeds {
  double walkMps = 4.5, detour = 1.25;
  double flyMps = 6.5, flyOverheadS = 35, flyMinM = 60;
  double killS = 30, talkS = 10;
  bool wings = false;
};

struct PlanStop {
  enum class Kind { Accept, Talk, Hunt, Wait };
  Kind kind = Kind::Talk;
  std::uint32_t tid = 0;  // the NPC or monster
  QuestPoint at;
  int count = 0;  // Hunt: expected kills
  int level = 0;  // Hunt: the monster's
  int exp = 0;    // Hunt: from the kills
  double seconds = 0;
};

struct PlanTask {
  std::uint32_t id = 0;
  std::string name;
  int levelMin = 0, levelMax = 0, exp = 0;  // exp: of the reward
  int monsterLevel = 0;                     // the highest one wanted
  bool active = false;                      // accepted already
  std::vector<std::uint32_t> premises;
  int premisesNeeded = 0;
  std::vector<PlanStop> stops;  // in order; the last one is the hand-in
};

struct PlanStart {
  QuestPoint here;
  int level = 1, exp = 0;
  std::set<std::uint32_t> finished;
  std::function<int(int level)> expToLeave;  // 0: unknown
};

struct PlannedTask {
  std::size_t task = 0;  // index in the tasks given
  double startS = 0, endS = 0;
  int levelAfter = 0, expAfter = 0;
};
struct QuestPlan {
  std::vector<PlannedTask> order;
  double seconds = 0;
  long long exp = 0;  // rewards and kills
  int level = 0, expAt = 0;
};

struct PlanLimits {
  double seconds = 3600;
  int monsterMaxAbove = 5;
  std::size_t perMinute = 10;  // states kept per minute of the plan
  std::size_t maxStates = 20'000;
};

double travelSeconds(const PlanSpeeds& s, const QuestPoint& a, const QuestPoint& b);
// The best order found; one Task at a time, levels gained on the way open others.
QuestPlan planQuests(const std::vector<PlanTask>& tasks, const PlanStart& start, const PlanSpeeds& speeds,
                     const PlanLimits& limits);

// What the planner may choose from: the active Tasks we can finish, and those the character could take
// now or after some levels (levelsAhead) or other Tasks of the list. `monsterExp`: exp of one kill.
struct PlanSource {
  const QuestConfig& config;
  const QuestView& view;
  bool factsLoaded = false;
  int levelsAhead = 3;
  double rangeM = 1500;  // first giver, or next step, this close to the character
  std::function<int(std::uint32_t tid)> monsterExp;
  std::function<bool(std::uint32_t task)> skipped;
};
std::vector<PlanTask> planTasks(const PlanSource& s, const PlanSpeeds& speeds);

}  // namespace tcg::features
