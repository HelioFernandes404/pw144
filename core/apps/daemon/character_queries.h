#pragma once
// Read-only answers about the character and its choices (docs/protocol/socket.md, Jobs): char.state,
// quest.rewards, .why, .suggest, teleport.list, npc.list, npc.shop, mobs.list.
#include "apps/daemon/level_kit.h"
#include "apps/daemon/world_facts.h"
#include "features/quest/planner.h"
#include "features/questing.h"

#include <map>
#include <string>

namespace tcg::daemon {

class CharacterQueries {
 public:
  CharacterQueries(LevelKit& kit, features::QuestEngine& quest, const WorldFacts& facts)
      : kit_(kit), quest_(quest), facts_(facts) {}

  bool owns(const std::string& type) const { return table().contains(type); }
  nlohmann::json answer(const Command& c, const World& w, const features::QuestView& v);

 private:
  using View = features::QuestView;
  using Answer = nlohmann::json (CharacterQueries::*)(const nlohmann::json&, const World&, const View&);
  static const std::map<std::string, Answer>& table();
  nlohmann::json character(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json rewards(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json teleports(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json why(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json suggest(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json npcs(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json shop(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json skills(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json mobs(const nlohmann::json& req, const World& w, const View& v);
  const game::TaskInfo* taskInfo(std::uint32_t id) const;
  nlohmann::json stopJson(const features::PlanStop& s) const;
  features::QuestConfig quickConfig() const;
  std::string mobName(std::uint32_t tid) const;
  nlohmann::json rewardItem(const game::QuestItem& i, const View& v) const;

  LevelKit& kit_;
  features::QuestEngine& quest_;
  const WorldFacts& facts_;
};

}  // namespace tcg::daemon
