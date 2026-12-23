#pragma once
// Skill table derived from the Client's elementskill.dll (re/tools/skilldump.cpp, re/notes/skills.md):
// re/data/skills.jsonl, one JSON object per line.
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace tcg::game {

struct SkillInfo {
  int id = 0;
  std::string name;  // native (Chinese) name from the DLL
  int type = 0;      // see skill_type
  int cls = -1;      // class id (5 = Mercenary), -1/255 = any
  int requiredLevel = 0, mp = 0, cooldownMs = 0, executeMs = 0;
};

namespace skill_type {
inline constexpr int attack = 1, bless = 2, curse = 3, passive = 5;
}

using SkillTable = std::unordered_map<int, SkillInfo>;
SkillTable parseSkillTable(std::string_view jsonl);
SkillTable loadSkillTable(const std::filesystem::path& file);
// Class ids (the Client's profession enum; PT-BR names on The Classic); "unknown" outside them.
const char* className(int cls);
// The character's class: the class most of its learned skills belong to (-1: none known).
int classOf(const std::vector<int>& learnedSkillIds, const SkillTable& table);

}  // namespace tcg::game
