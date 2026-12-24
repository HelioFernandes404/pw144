#pragma once
// Auto Farm, minimal combat (GLOSSARY: Auto Farm, Hunting Ground, Rotation;
// docs/design/phase-0.4.md step 3).
//
// On one Hunting Ground: pick the best selectable mob nobody else is fighting (exp/HP from
// elements.data, closer first), select it, normal attack, cast the Rotation skills when their
// cooldown is 0. Mobs attacking us come first. HP potion below potionHpPct; with no mob on us,
// meditate at or below restHpPct until restUntilPct. Running out of potions never stops it.
// Potions of the loot list dropped near a mob we killed are picked up (other players' drops are
// refused by the server: given up after a timeout). Mobs near other players are left alone.
// Death stops it for now (revive + 3 deaths in a row: step 8).
//
// FarmEngine picks the phase and fights; the parts in features/farm/ own the rest: Rotation
// (skills), Survival (potions, rest, flight), Looter, HuntingArea (ground, traps), StatPoints, Escape.
#include "features/executor.h"
#include "features/farm/escape.h"
#include "features/farm/hunting_area.h"
#include "features/farm/looter.h"
#include "features/farm/patrol.h"
#include "features/farm/rotation.h"
#include "features/farm/stat_points.h"
#include "features/farm/survival.h"
#include "features/farm/types.h"
#include "features/navigator.h"
#include "game/mobs.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace tcg::features {

class FarmEngine {
 public:
  enum class Phase { Stopped, Paused, Seeking, Fighting, Resting, Returning, Looting, Fleeing, Dead };

  // The way back to the ground goes through the Navigator (legs, hazards, recall, advisor).
  FarmEngine(FarmConfig config, std::unordered_map<std::uint32_t, game::MonsterTemplate> templates, Navigator& nav,
             ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock);
  FarmEngine(const FarmEngine&) = delete;  // the parts refer to c_
  FarmEngine& operator=(const FarmEngine&) = delete;

  void start(int level = 0);
  void stop(const std::string& reason = "stopped");
  // Spots that walled the character in (kept by the daemon across restarts).
  const std::vector<platform::Vec3>& traps() const { return area_.traps(); }
  void addTrap(const platform::Vec3& p) { area_.addTrap(p); }
  // While paused (Challenge open, not in world, dead) no command is sent.
  void setPaused(bool paused);
  void setClassId(int cls) { c_.classId = cls; }
  // Moves the Hunting Ground (e.g. to where the character stands); only while stopped.
  void setGround(double x, double z);
  // Auto Quest: fight only these mob tids (empty = any); no automatic ground change while set.
  // Only while stopped.
  void setTargets(std::set<std::uint32_t> tids);
  // Auto Quest, active_only: loop over these spawns and fight every target (setTargets) seen
  // within rangeM of the character on the way. Empty: off. Only while stopped, after
  // setTargets.
  void setPatrol(const std::vector<Patrol::Stop>& stops, double rangeM = 0);
  // Public quest: fight what other players fight as well. Only while stopped.
  // `points`: contribution of a kill, the best per HP and way is taken.
  void setShared(bool shared, std::map<std::uint32_t, int> points = {}) {
    if (phase_ == Phase::Stopped) shared_ = shared, worth_ = std::move(points);
  }
  // A jump of the character may be Auto Farm's doing: a death, the revive, Portal da Cidade.
  // A flight item is worn: a hunt far from here starts with a flight.
  void setWings(bool worn) { wings_ = worn; }
  int killsOf(std::uint32_t tid) const;  // since the Daemon started
  bool jumping() const;
  void tick(const FarmView& view);

  Phase phase() const { return phase_; }
  static const char* phaseName(Phase p);
  nlohmann::json status() const;
  int kills() const { return kills_; }
  const game::SkillTable& skillTable() const { return c_.skillTable; }

 private:
  struct Attackers {
    const game::Monster* nearest = nullptr;  // that we may fight
    int count = 0;
    platform::Vec3 centre{};
  };
  bool ignored(std::uint32_t tid) const {
    return std::find(c_.ignoreTids.begin(), c_.ignoreTids.end(), tid) != c_.ignoreTids.end();
  }
  Attackers attackers(const FarmView& v, const game::Character& me) const;
  bool handleDeath(const game::Vitals& vit, const game::Character& me);  // true: the tick is handled
  bool landing(const FarmView& v);
  bool fleeing(const FarmView& v, const Attackers& on);
  void rest(const FarmView& v, const game::Character& me, const Attackers& on);
  void goBack(const FarmView& v, const game::Character& me);
  void seek(const FarmView& v, const game::Character& me, const Attackers& on);
  void patrol(const FarmView& v, const game::Character& me);
  void approach(const game::Monster& m, const FarmView& v);
  bool detour(const game::Monster& m, const FarmView& v);
  const game::Monster* nearestWanted(const FarmView& v, const game::Character& me) const;
  bool mustRest(const FarmView& v) const;
  void toNextStop(const platform::Vec3& here);
  void endTrip();  // back on the ground, or something to fight on the way
  bool tired(const game::Vitals& vit) const;
  bool farFromPatrol(const platform::Vec3& here) const;
  void navigateBack(const FarmView& v, const game::Character& me);
  void recall();

  const game::Monster* best(const FarmView& v, const game::Character& me) const;
  void engage(const game::Monster& m, const game::Character& me, const game::HostState& host, bool defending);
  void fight(const FarmView& v, const game::Character& me, int attackers);
  bool selected(const game::Monster& m, const game::Character& me);
  bool unreachable(const game::Monster& m, const platform::Vec3& here);
  void killed(const game::Character& me);
  void skip(std::uint32_t id, std::uint32_t tid, const std::string& reason, std::int64_t forMs = 0);
  bool skipped(std::uint32_t id) const;
  bool corpse(std::uint32_t id) const;
  int levelBand() const;  // how far over the character a mob may be, lowered for a while after a death
  void startRest(const game::Vitals& vit);
  std::string nameOf(std::uint32_t tid) const;

  FarmConfig c_;
  std::set<std::uint32_t> onlyTids_;
  std::unordered_map<std::uint32_t, game::MonsterTemplate> templates_;
  Navigator& nav_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  Rotation rotation_;
  Survival survival_;
  Looter looter_;
  HuntingArea area_;
  Patrol patrol_;
  double patrolRangeM_ = 0;
  bool shared_ = false;
  std::map<std::uint32_t, int> worth_;
  double cost(const FarmView& v, const game::Monster& m, double distanceM) const;
  bool wings_ = false;
  bool navFly_ = false;  // the trip under way was asked to fly
  std::int64_t navAskedMs_ = 0;
  bool amulet_ = false;  // an HP amulet is worn
  StatPoints points_;
  Escape escape_;

  Phase phase_ = Phase::Stopped;
  bool paused_ = false;
  std::int64_t startedMs_ = 0;
  std::map<std::uint32_t, int> killsByTid_;
  int kills_ = 0, expTotal_ = 0, lastLevel_ = 0;
  std::int64_t lastLandMs_ = -1'000'000;
  std::int64_t recallHoldUntilMs_ = 0, revivedMs_ = -1'000'000;
  // Target
  std::uint32_t target_ = 0, targetTid_ = 0;
  std::uint32_t detour_ = 0;  // the target the Navigator was sent round an obstacle for
  int targetLevel_ = 0;
  platform::Vec3 targetPos_{};
  std::int64_t engagedMs_ = 0, lastSelectMs_ = 0, lastAttackMs_ = 0, lastProgressMs_ = 0;
  int selects_ = 0;
  bool selectedOnce_ = false;
  int expAtEngage_ = 0, lastTargetHp_ = 0;
  double bestDist_ = 1e9;
  int unreachableRow_ = 0;
  std::map<std::uint32_t, std::int64_t> skipUntil_;
  std::uint32_t corpse_ = 0;  // the last mob killed
  std::int64_t corpseUntilMs_ = 0;
  // The way back to the ground
  bool navUsed_ = false, navSwitched_ = false;
  double navX_ = 0, navZ_ = 0;
  std::int64_t navRetryAtMs_ = 0;
  // Deaths
  int deathsInRow_ = 0, killsSinceDeath_ = 0;
  std::int64_t penaltyUntilMs_ = 0;
};

}  // namespace tcg::features
