#pragma once
// What learning each skill needs and who teaches it (re/notes/skills.md, "Learning"):
// re/data/skill-learning.jsonl (from elementskill.dll) and the skill services of data/elements.data.
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace tcg::game {

struct SkillStep {  // to reach one level
  int level = 0;    // of the character
  int spirit = 0, gold = 0;
  std::uint32_t book = 0;  // an item in the bag, first level only
};

struct SkillLesson {
  int id = 0;
  std::string name;
  int cls = -1;
  int cultivation = 0;                     // 20-22: immortal, 30-32: demonic
  std::vector<std::pair<int, int>> needs;  // other skills: id, level
  std::vector<SkillStep> steps;            // [0] is level 1
};
using SkillLessons = std::map<int, SkillLesson>;  // by skill id

SkillLessons parseSkillLessons(std::string_view jsonl);
SkillLessons loadSkillLessons(const std::filesystem::path& file);  // empty when missing

// The skills each NPC teaches, by NPC tid. Empty when the file is another Client build.
using Trainers = std::unordered_map<std::uint32_t, std::set<int>>;
Trainers loadTrainers(const std::filesystem::path& install);

}  // namespace tcg::game
