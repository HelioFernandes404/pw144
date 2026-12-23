#pragma once
// Which skills the character may learn now, what the others lack, and in which order to learn all
// that it can pay (tcg skill). Pure functions over what memory and the data files say.
#include "game/reader.h"
#include "game/skill_learning.h"
#include "game/skills.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace tcg::features {

struct Student {
  int level = 0, spirit = 0, gold = 0, classId = -1, cultivation = 0;
  std::map<int, int> known;                      // skill id -> level
  std::function<bool(std::uint32_t item)> owns;  // a book
};
Student studentOf(const game::Character& c, int gold, const std::vector<game::Skill>& skills,
                  const std::vector<game::InventoryItem>& bag);

struct Lesson {
  const game::SkillLesson* skill = nullptr;
  int toLevel = 1;
  game::SkillStep cost;
  std::vector<std::string> missing;  // level, spirit, gold, cultivation, skill, book; empty: may learn now
};
// The next level of every skill of the class, those at their top level left out.
std::vector<Lesson> lessons(const game::SkillLessons& all, const Student& s);

// Everything it can learn and pay now, in order, each one paid before the next: attacks and curses first
// (what fights), then by character level and spirit.
std::vector<Lesson> lessonPlan(const game::SkillLessons& all, const game::SkillTable& table, Student s);

}  // namespace tcg::features
