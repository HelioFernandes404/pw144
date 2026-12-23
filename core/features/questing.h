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
// With activeOnly the user accepts (and hands in, unless handIn): quest/active_tasks.h picks the work
// instead of 1-3. An Errand (quest/errand.h) is one Task asked for by name: it goes before all that.
// Talking to an NPC = walk within npcRangeM of its spawn (coord_data), find it among the service
// NPCs in memory, send NPC hello, then accept / return. The outcome is read back from the active
// and finished lists; a refused task is skipped for refuseSkipMs.
#include "features/executor.h"
#include "features/navigator.h"
#include "features/npc_service.h"
#include "features/quest/active_tasks.h"
#include "features/quest/config.h"
#include "features/quest/errand.h"
#include "features/quest/hunt_tracker.h"
#include "features/quest/refusals.h"
#include "features/quest/rules.h"
#include "features/quest/user_watch.h"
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
  std::int64_t refusedLeftMs(std::uint32_t task) const { return refusals_.leftMs(task); }
  int refusals() const { return refused_; }
  bool activeOnly() const { return c_.activeOnly; }
  // Idle with nothing to do: Auto Farm levels meanwhile. With activeOnly the character is the user's.
  bool levelsWhenIdle() const { return phase_ == Phase::Idle && !c_.activeOnly; }
  // Active Tasks by what they need, as of the last look (activeOnly).
  nlohmann::json activeWork() const { return active_.describe(); }
  const std::vector<ActiveWork>& works() const { return active_.works(); }
  // Looks again without acting, for the socket commands (also while stopped).
  void look(const QuestView& v) {
    if (v.host && v.character && v.active) active_.survey(v, hunt_.request() ? hunt_.request()->task : 0);
  }
  void setOnly(std::set<std::uint32_t> only) { active_.setOnly(std::move(only)); }
  const std::set<std::uint32_t>& only() const { return active_.only(); }
  // The user (or a goto of theirs) has the character: no work until resumeDelayMs of calm.
  void yield(const std::string& reason);
  // The reward to take from `task` (or one of its steps); 0-based.
  void choose(std::uint32_t task, std::uint32_t choice) { active_.handIn().choices[task] = choice; }
  const std::map<std::uint32_t, std::uint32_t>& chosen() const { return active_.handIn().choices; }

  // One Task asked for by name, instead of the usual work; starts the engine when stopped.
  struct ErrandReport {
    enum class State { None, Running, Paused, Done, Failed };  // Paused: the user has the character
    State state = State::None;
    std::string reason;  // Failed
  };
  void run(Errand e);
  void endErrand();  // forgets it, whatever its state
  ErrandReport errand() const;
  const QuestConfig& config() const { return c_; }
  Eligibility offered(const game::TaskInfo& t, const QuestView& v) const { return check(t, v); }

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
  std::uint32_t rootOf(std::uint32_t task) const;  // the Task a step belongs to; itself when unknown
  int expOf(std::uint32_t task) const;             // a step counts as its task; 0: unknown
  std::vector<std::uint32_t> planOrder() const { return plan_.value_or(std::vector<std::uint32_t>{}); }
  const std::unordered_map<std::uint32_t, game::MonsterRank>& monsterRanks() const { return c_.monsterRank; }
  // Nearest spawn of an NPC or monster tid reachable from `from`, in metres; -1 when none.
  double spawnDistance(std::uint32_t tid, const platform::Vec3& from) const;
  // Refusals per task so far ({"task": count}), for the Quest Planner.
  nlohmann::json refusalHistory() const { return refusals_.history(); }

 private:
  using Service = NpcRequest::Kind;
  void plan(const QuestView& v);
  bool tripStillValid(const QuestView& v);  // false: the trip was dropped
  void dropTrip(const std::string& reason, bool toUser);
  void order(const platform::Vec3& to);  // a walk of our own, outside the Navigator
  void planActive(const QuestView& v);   // activeOnly
  void planErrand(const QuestView& v);
  void closeErrand(ErrandReport::State state, const std::string& reason);
  void work(const ActiveWork& w, const game::ActiveQuest& q, const QuestView& v);
  void huntTask(const game::ActiveQuest& q, const QuestView& v);
  void beginVisit(const game::ActiveQuest& q, const platform::Vec3& here);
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
  bool steppingAside(const QuestView& v);
  void visit(const QuestView& v);  // method 4: stand inside dest_'s box until the step closes
  void serve(const QuestView& v);
  bool served(const QuestView& v);
  void begin(std::uint32_t task, std::uint32_t npc, Service s, const QuestView& v, std::optional<QuestPoint> at = {});
  void navigate(const QuestView& v);  // the start of a long trip to dest_: flown when it can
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
  ActiveTasks active_;
  UserWatch user_;
  std::optional<platform::Vec3> aside_;  // stepping away from an NPC that did not answer
  std::optional<Errand> errand_;
  ErrandReport report_;
  std::vector<platform::Vec3> orders_;  // our walks outside the Navigator, newest last
  std::int64_t surveyMs_ = 0;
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
