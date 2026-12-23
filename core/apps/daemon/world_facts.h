#pragma once
// Names and numbers shipped with the Client, in the form the socket answers use: NPC, monster and item
// names, exp per level, map coordinates, teleport routes.
#include "config/config.h"
#include "features/lessons.h"
#include "features/quest/types.h"
#include "game/items.h"
#include "game/shops.h"
#include "game/teleports.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace tcg::daemon {

// What the Client's map shows for a world point.
nlohmann::json mapPoint(double x, double z);
// Lower case without accents, to match names as people type them.
std::string plainText(const std::string& utf8);
nlohmann::json socketError(const std::string& why);

class WorldFacts {
 public:
  explicit WorldFacts(const config::AccountConfig& acc);

  const std::unordered_map<std::uint32_t, std::string>& npcNames() const { return npcNames_; }
  std::string npcName(std::uint32_t tid) const;
  std::string itemName(std::uint32_t tid) const;
  const game::ItemInfo* item(std::uint32_t tid) const;  // null: not in a known list
  // {item, name?, count}
  nlohmann::json itemJson(std::uint32_t tid, int count) const;
  nlohmann::json routeJson(const game::TeleportRoute& r) const;
  // What an NPC sells; empty: no shop.
  const std::vector<game::ShopGood>& shop(std::uint32_t npc) const;
  // The good meant by an item id or name; null with `error`.
  const game::ShopGood* good(std::uint32_t npc, const nlohmann::json& item, nlohmann::json& error) const;
  // The tid of a name among those with a spawn. The whole name wins over a part of one, then the
  // nearest; 0 with `error` (and `candidates`) when it is not clear.
  std::uint32_t byName(const std::unordered_map<std::uint32_t, std::string>& names,
                       const std::unordered_map<std::uint32_t, std::vector<features::QuestPoint>>& spawns,
                       const std::string& name, const platform::Vec3& here, nlohmann::json& error) const;
  const game::SkillLessons& lessons() const { return lessons_; }
  // The NPCs that teach a skill.
  std::vector<std::uint32_t> trainersOf(int skill) const;
  const std::vector<std::uint32_t>& hatchers() const { return hatchers_; }  // NPCs that hatch pet eggs
  // {skill, name, to_level, spirit, gold, character_level, cultivation?, needs?, book?, missing?}
  nlohmann::json lessonJson(const features::Lesson& l) const;
  int expToLeave(int level) const;  // 0: unknown

 private:
  std::unordered_map<std::uint32_t, std::string> npcNames_;
  game::ItemTable items_;
  game::ShopTable shops_;
  std::vector<std::uint32_t> hatchers_;
  game::SkillLessons lessons_;
  game::Trainers trainers_;
  std::vector<int> levelExp_;
};

}  // namespace tcg::daemon
