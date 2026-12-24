#pragma once
// Configuration and per-tick facts shared by the Auto Farm engine and its parts (features/farm/).
#include "game/mobs.h"
#include "game/reader.h"
#include "game/skills.h"
#include "game/weapons.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace tcg::features {

struct FarmConfig {
  double x = 0, z = 0;  // Hunting Ground center
  double radiusM = 40;  // fight only mobs inside; walk back when farther
  // Rotation. autoRotation: every learned attack/curse skill of the class (skill table), curses
  // first, then the longest cooldown first, when off cooldown and MP allows. `skills` are always
  // in it; `excludeSkills` never (167 Portal da Cidade). `buffs`: self-buffs cast between fights
  // whenever their effect is gone (WB), else buffEveryMs after the last cast.
  std::vector<int> skills{1111};
  bool autoRotation = true;
  // combo: when set, the Rotation is exactly these skills, in this order; each cast takes the first
  // one off cooldown (MP allowing), and normal attacks fill the gaps. Overrides skills/autoRotation.
  std::vector<int> combo;
  std::vector<int> excludeSkills{167};
  std::vector<int> buffs;
  std::int64_t buffEveryMs = 0;
  // guards: shields cast inside a fight, before the next attack, when HP is below guardHpPct or
  // guardAttackers monsters are on us (off cooldown, MP allowing).
  std::vector<int> guards;
  double guardHpPct = 70;
  int guardAttackers = 2;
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
  // Never fought, not even when they attack: "Monstro com Identidade Trocada" (user, 2026-12-23: likely bait for bots).
  std::vector<std::uint32_t> ignoreTids{4249, 4078};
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
  // The Client walks straight to its target and stops at a rock: on a patrol, after detourMs without progress the
  // Navigator takes the character to detourM of it, once per target (live 2026-12-23: 30 s lost between rocks).
  std::int64_t detourMs = 4'000;
  double detourM = 5;
  double sharedFlyM = 50;  // a shared hunt flies to its next stop from here on: rough ground, no time to walk
  std::int64_t sharedFlyRetryMs = 20'000;
  double sharedOtherCost = 1.5;  // each player on a monster makes it cost this much more: the points are shared
  double sharedWayM = 30;        // choosing among them: this far away doubles what a target costs
  double sharedReachM = 12;      // a shared fight farther than this is not being hit by us
  std::int64_t unreachableSkipMs = 5 * 60'000;
  int unreachableToEscape = 3;  // this many unreachable targets in a row: the character itself is stuck
  float escapeStepM = 15;       // then walk this far, a different compass direction each time
  std::int64_t escapeMs = 6000;
  std::int64_t recallHoldMs = 15'000;  // stand still while Portal da Cidade casts (~10 s)
  int recallSkill = 167;               // Portal da Cidade: when stepping out fails twice, go back to town
  float trapClearM = 45;               // and keep the hunting ground's centre this far from it
  float trapRadiusM = 30;              // and ignore mobs this close to the spot that trapped the character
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
  std::int64_t landRetryMs = 5000;       // landing toggle retry while still in the air before a fight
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
  std::int64_t patrolWaitMs = 1000;  // at an empty stop, before walking on
  std::int64_t skipMs = 60'000;
  std::int64_t corpseMs = 8'000;  // a killed mob stays listed this long at most (live: 3 to 5 s)
  std::int64_t sitRetryMs = 2000;
  std::int64_t moveReissueMs = 3000;
  // Patrol (setPatrol): no new fight below this HP, but it walks on; targets farther than
  // With wings, a patrol this far from every stop is reached by flight: this far above both ends,
  // never lower than flyClearM (live 2026-12-22, scripts/quest-run).
  double flyMinM = 120, flyHeightM = 45, flyClearM = 22;
  // patrolEngageM are walked to by the Navigator, again when they moved patrolFollowM.
  double patrolFightHpPct = 50, patrolEngageM = 40, patrolFollowM = 15;
  double patrolDangerM = 60;          // an aggressive monster this close: rest standing instead of walking hurt
  std::int64_t jumpGraceMs = 10'000;  // after a revive the character still moves by itself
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
  bool hpAmulet = false;                         // worn: it refills HP below 50% by itself
  std::vector<std::uint32_t> mates = {};         // the others of the party: their fights are ours too, their kills count for both
  std::optional<std::vector<int>> effects = {};  // buffs and curses on the character
};

inline bool isMate(const FarmView& v, std::uint32_t player) {
  return std::find(v.mates.begin(), v.mates.end(), player) != v.mates.end();
}

// A monster that fights a player who is neither the character nor of its party.
inline bool someoneElses(const FarmView& v, const game::Monster& m, std::uint32_t me) {
  return m.hasTarget() && m.target != me && !isMate(v, m.target);
}

inline double distanceTo(const platform::Vec3& a, double x, double z) { return std::hypot(a.x - x, a.z - z); }

}  // namespace tcg::features
