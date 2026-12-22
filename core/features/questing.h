#pragma once
// Auto Quest (GLOSSARY: Auto Quest; re/notes/quests.md).
//
// Each tick, in this order:
//   1. Deliver: an active task whose objectives are met (talk tasks always; kill tasks when every
//      wanted monster's kills, or its drop item count, are reached) is returned at its deliver NPC.
//   2. Hunt: an incomplete kill task asks the Daemon to run Auto Farm on that monster's spawn
//      area, fighting only its tid (HuntRequest).
//   3. Accept: the nearest task of the catalog whose giver NPC is within reach, whose level band
//      fits, and that is neither active nor finished, is accepted at its giver.
// Talking to an NPC = walk within npcRangeM of its spawn (coord_data), find it among the service
// NPCs in memory, send NPC hello, then accept / return. The outcome is read back from the active
// and finished lists; a refused task is skipped for refuseSkipMs.
#include "features/executor.h"
#include "features/navigator.h"
#include "features/npc_service.h"
#include "features/quest/config.h"
#include "features/quest/hunt_tracker.h"
#include "features/quest/refusals.h"
#include "features/quest/rules.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace tcg::features {

class QuestEngine {
 public:
  enum class Phase { Stopped, Planning, Walking, Hello, Serving, Hunting, Visiting, Idle };

  QuestEngine(QuestConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock);
  QuestEngine(const QuestEngine&) = delete;  // hunt_ refers to c_
  QuestEngine& operator=(const QuestEngine&) = delete;

  void start();
  void stop(const std::string& reason = "stopped");
  void setPaused(bool paused) { paused_ = paused; }
  void tick(const QuestView& view);

  // The kill task being hunted, when Auto Farm should run for it.
  std::optional<HuntRequest> hunt() const { return phase_ == Phase::Hunting ? hunt_.request() : std::nullopt; }
  Phase phase() const { return phase_; }
  static const char* phaseName(Phase p);
  nlohmann::json status() const;
  // Skipped tasks as {"task": wall-clock ms until}, to keep them across daemon restarts.
  nlohmann::json skips() const { return refusals_.save(); }
  void restoreSkips(const nlohmann::json& j) { refusals_.restore(j); }
  int refusals() const { return refused_; }

  // The catalog, to fill the facts read from the Client once per session (game::fillTaskFacts).
  std::vector<game::TaskInfo>& catalog() { return c_.catalog; }
  void setFactsLoaded() { factsLoaded_ = true; }
  bool factsLoaded() const { return factsLoaded_; }
  // Tasks the character could accept now, most exp first, then nearest giver (kind, level, reach filters).
  std::vector<const game::TaskInfo*> candidates(const QuestView& v) const;
  // Why the tasks of the character's level are not candidates: reason -> {count, the ids with most exp}.
  nlohmann::json rejections(const QuestView& v) const;
  // Quest Planner ranking: accept in this order (ids not eligible are passed over). Empty: nearest.
  // The Quest Planner's answer: only these tasks, in this order (empty: none of them). Without a
  // plan (planner down) the nearest eligible task is taken; while one is asked for, wait a while.
  void setPlan(std::vector<std::uint32_t> order) {
    plan_ = std::move(order);
    planAskedMs_ = -1;
  }
  void clearPlan() {
    plan_.reset();
    planAskedMs_ = -1;
  }
  void planRequested() {
    plan_.reset();
    planAskedMs_ = clock_.monoMs();
  }
  int expOf(std::uint32_t task) const;  // a step counts as its task; 0: unknown
  std::vector<std::uint32_t> planOrder() const { return plan_.value_or(std::vector<std::uint32_t>{}); }
  const std::unordered_map<std::uint32_t, game::MonsterRank>& monsterRanks() const { return c_.monsterRank; }
  // Nearest spawn of an NPC or monster tid reachable from `from`, in metres; -1 when none.
  double spawnDistance(std::uint32_t tid, const platform::Vec3& from) const;
  // Refusals per task so far ({"task": count}), for the Quest Planner.
  nlohmann::json refusalHistory() const { return refusals_.history(); }

 private:
  using Service = NpcRequest::Kind;
  void plan(const QuestView& v);
  bool planRound(const QuestView& v, std::string& idle);
  using Tasks = std::vector<game::ActiveQuest>;
  Tasks workable(const QuestView& v) const;  // the active tasks that are ours, most exp first
  bool planDelivery(const QuestView& v, const Tasks& tasks);
  bool planClosing(const QuestView& v, const Tasks& tasks);
  bool planVisit(const QuestView& v, const Tasks& tasks);
  bool planHunt(const QuestView& v, const Tasks& tasks);
  bool planAccept(const QuestView& v, std::string& idle);
  bool complete(const game::ActiveQuest& q, const QuestView& v) const;
  Eligibility check(const game::TaskInfo& t, const QuestView& v) const;
  std::optional<QuestPoint> nearestNpcSpawn(std::uint32_t tid, const platform::Vec3& from) const;
  void cancelNav();
  void walk(const QuestView& v);
  void visit(const QuestView& v);  // method 4: stand inside dest_'s box until the step closes
  void serve(const QuestView& v);
  bool served(const QuestView& v);
  void begin(std::uint32_t task, std::uint32_t npc, Service s, const QuestView& v);
  void refuse(std::uint32_t task, const std::string& reason);
  bool factsLoaded_ = false;
  bool navUsed_ = false;
  std::optional<std::vector<std::uint32_t>> plan_;
  std::int64_t planAskedMs_ = -1;

  QuestConfig c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  Phase phase_ = Phase::Stopped;
  bool paused_ = false;
  HuntTracker hunt_;
  Refusals refusals_;
  std::uint32_t task_ = 0, npcTid_ = 0;
  Service service_ = Service::Accept;
  NpcService npc_;
  NpcRequest buy_;
  int buyBefore_ = 0;
  QuestPoint dest_{};
  std::int64_t siteMs_ = -1;  // Visiting: standing in the site since (-1: on the way)
  std::int64_t phaseMs_ = 0, lastMoveMs_ = 0, progressMs_ = 0;
  double bestDist_ = 0;
  game::QuestSite site_{};
  std::uint32_t closing_ = 0;  // step done, waiting for the server to close it
  std::int64_t closingMs_ = 0;
  bool allowCross_ = false;  // this round looks at other islands too
  int accepted_ = 0, delivered_ = 0, refused_ = 0;
  std::string idleReason_, name_;
};

}  // namespace tcg::features
