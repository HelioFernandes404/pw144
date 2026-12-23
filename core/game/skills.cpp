#include "game/skills.h"

#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>

namespace tcg::game {

SkillTable parseSkillTable(std::string_view jsonl) {
  SkillTable t;
  std::istringstream in{std::string(jsonl)};
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    auto j = nlohmann::json::parse(line, nullptr, false);
    if (j.is_discarded() || !j.contains("id")) continue;
    SkillInfo s{j.value("id", 0),        j.value("name", ""), j.value("type", 0),        j.value("cls", -1),
                j.value("req_level", 0), j.value("mp", 0),    j.value("cooldown_ms", 0), j.value("execute_ms", 0)};
    t[s.id] = std::move(s);
  }
  return t;
}

SkillTable loadSkillTable(const std::filesystem::path& file) {
  std::ifstream f(file);
  if (!f) throw std::runtime_error("cannot open " + file.string());
  std::stringstream ss;
  ss << f.rdbuf();
  return parseSkillTable(ss.str());
}

int classOf(const std::vector<int>& learnedSkillIds, const SkillTable& table) {
  std::unordered_map<int, int> votes;
  for (int id : learnedSkillIds)
    if (auto it = table.find(id); it != table.end() && it->second.cls >= 0 && it->second.cls < 255) ++votes[it->second.cls];
  int best = -1, n = 0;
  for (auto [c, k] : votes)
    if (k > n || (k == n && c < best)) best = c, n = k;
  return best;
}

const char* className(int cls) {
  static constexpr const char* kNames[] = {"blademaster (Guerreiro)", "wizard (Mago)",       "psychic (Místico)",
                                           "venomancer (Feiticeira)", "barbarian (Bárbaro)", "assassin (Mercenário)",
                                           "archer (Arqueiro)",       "cleric (Sacerdote)"};
  return cls >= 0 && cls < 8 ? kNames[cls] : "unknown";
}

}  // namespace tcg::game
