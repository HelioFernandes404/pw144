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
#include "features/executor.h"
#include "features/navigator.h"
#include "game/mobs.h"
#include "game/reader.h"
#include "game/skills.h"
#include "game/weapons.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace tcg::features {

struct FarmConfig {
  double x = 0, z = 0;  // Hunting Ground center
  double radiusM = 40;  // fight only mobs inside; walk back when farther
  // Rotation. autoRotation: every learned attack/curse skill of the class (skill table), curses
  // first, then the longest cooldown first, when off cooldown and MP allows. `skills` are always
  // in it; `excludeSkills` never (167 Portal da Cidade). `buffs`: self-buffs cast between fights
  // whenever off cooldown and at least buffEveryMs after the last cast (buff state is not read).
  std::vector<int> skills{1111};
  bool autoRotation = true;
  // combo: when set, the Rotation is exactly these skills, in this order; each cast takes the first
  // one off cooldown (MP allowing), and normal attacks fill the gaps. Overrides skills/autoRotation.
  std::vector<int> combo;
  std::vector<int> excludeSkills{167};
  std::vector<int> buffs;
  std::int64_t buffEveryMs = 0;
  int classId = 5;              // Mercenary; the Daemon sets it from the learned skills
  game::SkillTable skillTable;  // loaded by the Daemon (re/data/skills.jsonl)
  // MP potions (Espírito, then Recuperação) below mpPotionPct in a fight; 0 = off.
  std::vector<std::uint32_t> mpPotions{1804, 8647, 1805, 8648, 1806, 8649, 1807, 8650,
                                       1808, 1809, 8651, 8612, 8613, 8614, 8615, 8616};
  double mpPotionPct = 20;
  // Preference order: cheapest first (Cura, then Recuperação), every size.
  std::vector<std::uint32_t> hpPotions{1796, 8617, 1797, 8618, 1798, 8619, 1799, 8620,
                                       1800, 1801, 8621, 8612, 8613, 8614, 8615, 8616};
  double potionHpPct = 50;
  // Potions first (potionHpPct). At or below restHpPct, once no mob attacks us, meditate until
  // restUntilPct. Running out of potions never stops Auto Farm: meditation covers it.
  double restHpPct = 30, restMpPct = 0, restUntilPct = 90;
  // HP at or below fleeHpPct, mobs on us and no HP potion: run fleeDistM away from them, then
  // meditate (non-aggressive mobs give up the chase).
  double fleeHpPct = 20, fleeDistM = 60;
  std::int64_t fleeMaxMs = 30'000;
  int maxLevelAbove = 3;
  // HP, MP (Espírito) and hybrid (Recuperação) potions of every size (elements.data types
  // 1794/1795, 1802/1803, 1794/6514).
  std::vector<std::uint32_t> lootTids{1796, 1797, 1798, 1799, 1800, 1801, 8617, 8618, 8619, 8620, 8621, 1804, 1805, 1806,
                                      1807, 1808, 1809, 8647, 8648, 8649, 8650, 8651, 8612, 8613, 8614, 8615, 8616};
  double lootRadiusM = 15;             // around the spot where our mob died
  std::int64_t lootWindowMs = 90'000;  // after the kill
  std::int64_t lootTimeoutMs = 20'000;
  std::int64_t pickupReissueMs = 3000;
  double playerAvoidM = 25;             // never pick a mob this close to another player
  std::int64_t crowdedMs = 2 * 60'000;  // a player inside the ground this long: ground_crowded
  std::int64_t stuckMs = 15'000;        // no damage and not 1 m closer this long: unreachable
  std::int64_t unreachableSkipMs = 5 * 60'000;
  int unreachableToEscape = 3;  // this many unreachable targets in a row: the character itself is stuck
  float escapeStepM = 15;       // then walk this far, a different compass direction each time
  std::int64_t escapeMs = 6000;
  std::int64_t recallHoldMs = 15'000;  // stand still while Portal da Cidade casts (~10 s)
  std::int64_t returnStuckMs = 45'000;
  // Walkable route (x, z waypoints) from a to b, e.g. game::MoveMap::route; empty when unknown.
  std::function<std::vector<std::pair<float, float>>(float, float, float, float)> route;
  double waypointM =
      5;  // a route waypoint counts as reached this close  // no 3 m closer to the ground in this long: stuck on the way back
  int recallSkill = 167;   // Portal da Cidade: when stepping out fails twice, go back to town
  float trapClearM = 45;   // and keep the hunting ground's centre this far from it
  float trapRadiusM = 30;  // and ignore mobs this close to the spot that trapped the character
  // Death: HostMonitor revives in town; then meditate, walk back with the level band lowered by 1
  // for deathPenaltyMs. maxDeathsInRow deaths with fewer than killsToClearDeaths kills between: stop.
  int maxDeathsInRow = 3;
  // Automatic Hunting Ground: when the ground's mobs are groundTooLowBy levels or more below the
  // character, move to the nearest candidate (within groundMaxDistM) whose mobs are 0..+2 levels
  // above it (+1 preferred). Candidates come from the shipped spawn data (Daemon).
  struct GroundCandidate {
    double x = 0, z = 0, radius = 0;
    int level = 0, points = 0;
    std::string name;
  };
  bool autoGround = true;
  std::vector<GroundCandidate> grounds;
  int groundTooLowBy = 2;
  double groundMaxDistM = 800, groundMinRadiusM = 40;
  // The way back to the ground goes through the Navigator (legs, hazards, recall, advisor) when
  // set; it replaces the route / escape / ground-near ladder below.
  std::int64_t landRetryMs = 5000;  // landing toggle retry while still in the air before a fight
  Navigator* nav = nullptr;
  std::int64_t navRetryMs = 2 * 60'000;  // after a failed trip: stand, then try again
  // Whether the character can walk from (ax, az) to (bx, bz): same island. Unset: always.
  std::function<bool(float ax, float az, float bx, float bz)> reachable;
  double groundNearM = 300;  // the way back is blocked: switch to a ground this close to the character
  int groundMinPoints = 3;
  // Attribute points at every level, by class (classId): Mercenary (5) Full DEX, STR up to the
  // dagger requirement, rest DEX; Feiticeira (3) STR up to the arcane armor requirement, capped at
  // mageStrCap, rest INT. Any other or unknown class: points are left alone.
  bool autoPoints = true;
  std::vector<game::WeaponRequirement> arcaneArmor;  // loaded from elements.data by the Daemon
  int mageStrCap = 54;
  std::uint32_t classMask = game::weapon_essence::mercenary_mask;
  std::vector<game::WeaponRequirement> weapons;  // loaded from elements.data by the Daemon
  std::int64_t pointsRetryMs = 5000;
  int pointsAttempts = 3;
  int killsToClearDeaths = 5;
  std::int64_t deathPenaltyMs = 30 * 60'000;
  std::int64_t potionGapMs = 10'000;  // potions heal over time
  std::int64_t selectTimeoutMs = 1500;
  int selectAttempts = 3;
  std::int64_t fightTimeoutMs = 60'000;
  std::int64_t attackReissueMs = 2500;  // re-issue the attack when idle this long
  std::int64_t skillGapMs = 1500;
  std::int64_t skipMs = 60'000;
  std::int64_t sitRetryMs = 2000;
  std::int64_t moveReissueMs = 3000;
};

struct FarmView {
  std::optional<game::HostState> host;
  std::optional<game::ActionState> action;
  std::optional<game::Character> character;
  std::optional<game::Vitals> vitals;
  std::optional<std::vector<game::Monster>> monsters;
  std::optional<std::vector<game::Skill>> skills;
  std::optional<std::vector<game::InventoryItem>> items;
  std::optional<std::vector<game::GroundItem>> groundItems;
  std::optional<std::vector<game::OtherPlayer>> players;
  std::optional<game::Motion> motion;
};

class FarmEngine {
 public:
  enum class Phase { Stopped, Paused, Seeking, Fighting, Resting, Returning, Looting, Fleeing, Dead };

  FarmEngine(FarmConfig config, std::unordered_map<std::uint32_t, game::MonsterTemplate> templates, ActionExecutor& executor,
             observability::EventBus& bus, const platform::Clock& clock);

  void start(int level = 0);
  void stop(const std::string& reason = "stopped");
  // Spots that walled the character in (kept by the daemon across restarts).
  const std::vector<platform::Vec3>& traps() const { return traps_; }
  void addTrap(const platform::Vec3& p) {
    traps_.push_back(p);
    avoidTraps();
  }
  // While paused (Challenge open, not in world, dead) no command is sent.
  void setPaused(bool paused);
  void setClassId(int cls) { c_.classId = cls; }
  // Moves the Hunting Ground (e.g. to where the character stands); only while stopped.
  void setGround(double x, double z);
  // Auto Quest: fight only these mob tids (empty = any); no automatic ground change while set.
  // Only while stopped.
  void setTargets(std::set<std::uint32_t> tids);
  void tick(const FarmView& view);

  Phase phase() const { return phase_; }
  static const char* phaseName(Phase p);
  nlohmann::json status() const;
  int kills() const { return kills_; }
  const FarmConfig& config() const { return c_; }

 private:
  struct Candidate {
    const game::Monster* mob = nullptr;
    double score = 0, distance = 0;
  };
  void engage(const game::Monster& m, const game::Character& me, const game::HostState& host, bool defending);
  void fight(const FarmView& v, const game::Character& me);
  void skip(std::uint32_t id, std::uint32_t tid, const std::string& reason, std::int64_t forMs = 0);
  void watchCrowd(const FarmView& v);
  bool hasHpPotion(const FarmView& v) const;
  std::vector<int> rotation(const FarmView& v) const;
  bool castBuff(const FarmView& v);
  void useMpPotion(const FarmView& v);
  void spendPoints(const game::Character& me);
  bool changeGround(const FarmView& v, const game::Character& me);
  void startFlee(const FarmView& v, int attackers, const platform::Vec3& from);
  void startRest(const game::Vitals& vit);
  bool skipped(std::uint32_t id) const;
  bool usePotion(const FarmView& v);
  std::optional<Candidate> best(const FarmView& v, const game::Character& me) const;
  std::string nameOf(std::uint32_t tid) const;
  const game::GroundItem* lootCandidate(const FarmView& v) const;
  void loot(const FarmView& v);

  FarmConfig c_;
  std::set<std::uint32_t> onlyTids_;
  std::unordered_map<std::uint32_t, game::MonsterTemplate> templates_;
  std::int64_t lastLandMs_ = -1'000'000;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  Phase phase_ = Phase::Stopped;
  bool paused_ = false;
  std::int64_t startedMs_ = 0;
  int kills_ = 0;
  int expTotal_ = 0;
  int lastLevel_ = 0;

  std::uint32_t target_ = 0, targetTid_ = 0;
  int targetLevel_ = 0;
  std::int64_t engagedMs_ = 0, lastSelectMs_ = 0, lastAttackMs_ = 0, lastCastMs_ = 0;
  int selects_ = 0;
  bool selectedOnce_ = false;
  int expAtEngage_ = 0;
  std::int64_t lastPotionMs_ = -1'000'000;
  std::int64_t restStartMs_ = 0, lastSitMs_ = 0, lastMoveMs_ = 0;
  std::map<std::uint32_t, std::int64_t> skipUntil_;
  platform::Vec3 targetPos_{};
  struct KillSpot {
    platform::Vec3 pos;
    std::int64_t ms;
  };
  std::vector<KillSpot> killSpots_;
  int unreachableRow_ = 0, escapes_ = 0;
  std::int64_t escapeUntilMs_ = 0;
  int escapeFailures_ = 0;
  std::int64_t returnProgressMs_ = 0;
  double returnBest_ = 0;
  int returnStalls_ = 0;
  bool returnEscape_ = false;
  std::vector<std::pair<float, float>> route_;
  std::size_t routeIdx_ = 0;
  std::int64_t recallHoldUntilMs_ = 0;
  platform::Vec3 escapeFrom_{};
  std::vector<platform::Vec3> traps_;
  bool groundNear(const FarmView& v, const game::Character& me);
  bool reachable(const FarmView& v, const FarmConfig::GroundCandidate& g) const;
  void navigateBack(const FarmView& v, const game::Character& me, std::int64_t now);
  bool navUsed_ = false, navSwitched_ = false;
  double navX_ = 0, navZ_ = 0;
  std::int64_t navRetryAtMs_ = 0;
  void startEscape(const platform::Vec3& p, std::int64_t now);
  void avoidTraps();
  std::map<std::uint32_t, std::int64_t> lootIgnored_;
  std::uint32_t lootId_ = 0, lootTid_ = 0;
  std::int64_t lootStartMs_ = 0, lastPickupMs_ = 0;
  int looted_ = 0;
  int lastTargetHp_ = 0;
  double bestDist_ = 1e9;
  std::int64_t lastProgressMs_ = 0;
  std::map<std::uint32_t, std::int64_t> crowdSince_;
  std::map<std::uint32_t, bool> crowdReported_;
  int playersNear_ = 0;
  bool outOfPotions_ = false;
  std::int64_t nextCastMs_ = 0, lastMpPotionMs_ = 0;
  std::unordered_map<int, std::int64_t> lastBuffMs_;
  int groundCheckedLevel_ = -1;
  std::int64_t lastPointsMs_ = 0;
  int pointsTries_ = 0, pointsFor_ = -1;  // sends for this unspent count
  std::int64_t fleeStartMs_ = 0;
  int deathsInRow_ = 0, killsSinceDeath_ = 0;
  std::int64_t penaltyUntilMs_ = 0;
  platform::Vec3 fleeDest_{};
};

}  // namespace tcg::features
