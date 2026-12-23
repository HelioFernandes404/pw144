#pragma once
// What Auto Farm/Auto Quest and TK share: the world data (movemap, terrain, teleports, spawns,
// monsters), the Navigator (with its advisor and learned hazards) and the Auto Farm engine.
#include "apps/daemon/activity.h"
#include "apps/daemon/hazard_store.h"
#include "apps/daemon/trip_planner.h"
#include "features/farm.h"
#include "features/navigator.h"
#include "features/questing.h"
#include "game/mobs.h"
#include "game/movemap.h"
#include "game/teleports.h"
#include "game/terrain.h"

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

namespace tcg::daemon {

class LevelKit {
 public:
  struct Flight {
    double minM = 0;  // 0: the Navigator's default (walk first, fly long trips)
    double altitudeM = 0;
  };
  LevelKit(const Services& s, Flight flight);

  features::Navigator& nav() { return *nav_; }
  const features::Navigator& nav() const { return *nav_; }
  features::FarmEngine& farm() { return *farm_; }
  const features::FarmEngine& farm() const { return *farm_; }
  // Quest data from the world (spawns, reachability, monster ranks); no catalog, no Navigator.
  const features::QuestConfig& questData() const { return questData_; }
  const std::unordered_map<std::uint32_t, game::MonsterTemplate>& monsters() const { return monsterInfo_; }
  int classId() const { return classId_; }
  const game::TeleportNetwork& teleports() const { return teleports_; }

  // Money, level and waypoints now; nullopt: unreadable.
  std::optional<game::TeleportLimits> teleportLimits(const World& w) const;
  // The teleports the Navigator would take from a to b; nullopt: it walks.
  std::optional<game::TeleportRoute> teleportRoute(const features::QuestPoint& a, const features::QuestPoint& b,
                                                   const game::TeleportLimits& limits) const;
  // Before the activity's engines: teleport facts and the mount for the Navigator, the class once.
  void prepare(const World& w);
  // Auto Farm hunts what `wanted` names (Auto Quest's or TK's kills): retarget when it changes.
  void follow(std::optional<features::HuntRequest>& current, const std::optional<features::HuntRequest>& wanted,
              const std::string& who);
  void dropHunt(std::optional<features::HuntRequest>& current, const std::string& reason);
  // Auto Farm itself: started when `wanted`, paused when the character is not free.
  void runFarm(const World& w, const TickState& t, bool wanted);
  // After the engines: the Navigator advisor (when allowed) and the learned hazards.
  void serveNav(const World& w, bool advisorAllowed);
  // After the engines: off the mount for a fight, water when it is hungry.
  void serveMount(const TickState& t);
  // nav.advice from the navigator-advisor.
  void applyAdvice(const nlohmann::json& req, const World& w);
  void describe(nlohmann::json& status) const;
  void shutdown() { farm_->stop(); }

 private:
  void loadQuestData(const game::MobData& mobData);
  void seeMount(const World& w);

  Services s_;
  features::TeleportTripConfig trip_;
  game::TeleportNetwork teleports_;  // far trips go through teleporters (re/notes/quests.md)
  std::shared_ptr<game::MoveMap> moves_;
  std::shared_ptr<TripPlanner> planner_;
  std::shared_ptr<game::Terrain> terrain_;
  features::QuestConfig questData_;
  std::unordered_map<std::uint32_t, game::MonsterTemplate> monsterInfo_;
  features::Rider rider_;
  std::unique_ptr<features::Navigator> nav_;
  std::unique_ptr<features::FarmEngine> farm_;
  bool hpAmulet_ = false;  // worn; read again every amuletTicks_
  // Living monsters that attack the character, for `status`: a runner finishes them before it mounts or teleports.
  void seeAttackers(const World& w);
  nlohmann::json attackers_ = nlohmann::json::array();
  int attackersIn_ = 0;               // ticks until the next look
  std::vector<std::uint32_t> mates_;  // the others of the party, read at the same time
  int amuletTicks_ = 0;
  int classId_ = -1;  // from the learned skills, once
  WalkStore walks_;
  std::filesystem::path trapsPath_;
  std::size_t trapCount_ = 0;
  int adviceId_ = 0;
};

}  // namespace tcg::daemon
