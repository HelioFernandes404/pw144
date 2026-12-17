#pragma once
// Auto Leveling, minimal combat (GLOSSARY: Auto Leveling, Hunting Ground, Rotation;
// docs/design/phase-0.4.md step 3).
//
// On one Hunting Ground: pick the best selectable mob nobody else is fighting (exp/HP from
// elements.data, closer first), select it, normal attack, cast the Rotation skills when their
// cooldown is 0. Mobs attacking us come first. HP potion below potionHpPct; out of combat,
// meditate below restHpPct / restMpPct until restUntilPct. Out of HP potions when one is needed:
// stop. The character's death is left to HostMonitor (Auto Leveling stops).
#include "features/executor.h"
#include "game/mobs.h"
#include "game/reader.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace tcg::features {

struct LevelingConfig {
  double x = 0, z = 0;                               // Hunting Ground center
  double radiusM = 40;                               // fight only mobs inside; walk back when farther
  std::vector<int> skills{1111};                     // Rotation (Mercenary: Ataque Contínuo)
  std::vector<std::uint32_t> hpPotions{8617, 8618};  // preference order
  double potionHpPct = 50;
  double restHpPct = 70, restMpPct = 50, restUntilPct = 95;
  int maxLevelAbove = 3;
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

struct LevelingView {
  std::optional<game::HostState> host;
  std::optional<game::ActionState> action;
  std::optional<game::Character> character;
  std::optional<game::Vitals> vitals;
  std::optional<std::vector<game::Monster>> monsters;
  std::optional<std::vector<game::Skill>> skills;
  std::optional<std::vector<game::InventoryItem>> items;
};

class LevelingEngine {
 public:
  enum class Phase { Stopped, Paused, Seeking, Fighting, Resting, Returning };

  LevelingEngine(LevelingConfig config, std::unordered_map<std::uint32_t, game::MonsterTemplate> templates,
                 ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock);

  void start(int level = 0);
  void stop(const std::string& reason = "stopped");
  // While paused (Challenge open, not in world, dead) no command is sent.
  void setPaused(bool paused);
  void tick(const LevelingView& view);

  Phase phase() const { return phase_; }
  static const char* phaseName(Phase p);
  nlohmann::json status() const;
  int kills() const { return kills_; }
  const LevelingConfig& config() const { return c_; }

 private:
  struct Candidate {
    const game::Monster* mob = nullptr;
    double score = 0, distance = 0;
  };
  void engage(const game::Monster& m, const game::Character& me, const game::HostState& host, bool defending);
  void fight(const LevelingView& v, const game::Character& me);
  void skip(std::uint32_t id, std::uint32_t tid, const std::string& reason);
  bool skipped(std::uint32_t id) const;
  bool usePotion(const LevelingView& v);
  std::optional<Candidate> best(const LevelingView& v, const game::Character& me) const;
  std::string nameOf(std::uint32_t tid) const;

  LevelingConfig c_;
  std::unordered_map<std::uint32_t, game::MonsterTemplate> templates_;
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
};

}  // namespace tcg::features
