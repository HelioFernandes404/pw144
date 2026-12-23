#include "game/skill_learning.h"

#include "game/shops.h"

#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>

namespace tcg::game {

namespace {
constexpr std::size_t kServices = 0x16fcdfa, kServiceStride = 0x448, kFirstSkill = 0x44, kSkills = 256;
constexpr std::uint32_t kServiceCount = 62;
constexpr std::size_t kNpcService = 0x304;
}  // namespace

SkillLessons parseSkillLessons(std::string_view jsonl) {
  SkillLessons out;
  std::istringstream in{std::string(jsonl)};
  for (std::string line; std::getline(in, line);) {
    auto j = nlohmann::json::parse(line, nullptr, false);
    if (!j.is_object() || j.value("check", 1) != 0) continue;
    SkillLesson s{j.value("id", 0), j.value("name", ""), j.value("cls", -1), j.value("rank", 0), {}, {}};
    for (const auto& n : j["needs"]) s.needs.emplace_back(n.at(0).get<int>(), n.at(1).get<int>());
    for (const auto& l : j["levels"])
      s.steps.push_back({l.at(0).get<int>(), l.at(1).get<int>(), l.at(2).get<int>(), l.at(3).get<std::uint32_t>()});
    out.emplace(s.id, std::move(s));
  }
  return out;
}

SkillLessons loadSkillLessons(const std::filesystem::path& file) {
  std::ifstream f(file);
  std::stringstream ss;
  ss << f.rdbuf();
  return parseSkillLessons(ss.str());
}

Trainers loadTrainers(const std::filesystem::path& install) {
  std::ifstream f(install / "data" / "elements.data", std::ios::binary);
  auto services = readElementList(f, kServices, kServiceCount, kServiceStride);
  auto npcs = readElementList(f, kNpcList.at, kNpcList.count, kNpcList.stride);
  auto u32 = [](const std::vector<char>& b, std::size_t at) {
    std::uint32_t v = 0;
    std::memcpy(&v, b.data() + at, 4);
    return v;
  };
  std::map<std::uint32_t, std::set<int>> taught;
  for (std::size_t r = 0; r < services.size(); r += kServiceStride)
    for (std::size_t i = 0; i < kSkills; ++i)
      if (auto id = u32(services, r + kFirstSkill + 4 * i)) taught[u32(services, r)].insert(static_cast<int>(id));
  Trainers out;
  for (std::size_t r = 0; r < npcs.size(); r += kNpcList.stride)
    if (auto s = taught.find(u32(npcs, r + kNpcService)); s != taught.end()) out[u32(npcs, r)] = s->second;
  return out;
}

}  // namespace tcg::game
