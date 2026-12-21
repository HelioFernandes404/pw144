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
#include "game/mobs.h"
#include "game/quests.h"
#include "game/reader.h"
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

inline constexpr const char* kNpcDialog = "Win_NPC";

struct QuestPoint {
  float x = 0, y = 0, z = 0;
};

// An item a task needs to be accepted, sold by a service NPC (NPC shop, C2S 0x25 type 1).
struct ShopOffer {
  std::uint32_t npc = 0;  // NPC tid that sells it
  int index = 0;          // 0-based position in the NPC's sell service list (packet field)
  int price = 0;          // unit price in coins (budget checks; 0 = unknown)
};

struct QuestConfig {
  std::vector<game::TaskInfo> catalog;                                   // data\tasks.data
  std::unordered_map<std::uint32_t, ShopOffer> shopOffers;               // item tid -> NPC shop offer
  std::unordered_map<std::uint32_t, std::vector<QuestPoint>> npcSpawns;  // NPC tid -> coord_data points
  std::unordered_map<std::uint32_t, std::vector<QuestPoint>> mobSpawns;  // monster tid -> points
  // Root Tasks run by another activity (TK): never accepted, and neither they nor their steps worked on.
  std::set<std::uint32_t> excludedRoots;
  std::set<int> methods{0, 1, 2, 3};  // several steps, kill, hand over given items, talk
  double giverMaxDistM = 900;         // only givers this close to the character (same island in practice)
  double huntRadiusM = 60;
  double npcRangeM = 3;  // NPC services need the character next to the NPC (5 m was refused at times)
  std::int64_t moveReissueMs = 3000;
  std::int64_t walkTimeoutMs = 4 * 60'000;
  std::int64_t replyTimeoutMs = 6000;
  // Stand still this long before the hello: one sent while still walking gets every service of the
  // session ignored (re/notes/quests.md, "Talk returns").
  std::int64_t settleMs = 1000;
  int serviceTries = 2;                           // hello + service again after a silent timeout, then refused
  std::int64_t helloGapMs = 1500;                 // hello, then the service
  std::int64_t refuseSkipMs = 2 * 3600'000;       // refused service (prerequisite, full bag...)
  std::int64_t huntStallMs = 10 * 60'000;         // hunting with no kill/drop progress this long: give up for a while
  std::int64_t deliverRetryMs = 3 * 60'000;       // stuck walking to a deliverer: retry this soon (x2 each time)
  std::int64_t stuckMs = 30'000;                  // no 3 m of progress toward the NPC in this long: stuck
  std::int64_t unreachableSkipMs = 6 * 3600'000;  // another island, cliffs: retry much later
  // Whether the character can walk from a to b (same island); unset: everything is reachable.
  std::function<bool(const QuestPoint& a, const QuestPoint& b)> reachable;
  // Another island that a planned trip (swims included) gets to. Asked only when nothing is left to
  // do on this one. It may be slow: the Daemon caches it.
  std::function<bool(const QuestPoint& a, const QuestPoint& b)> crossable;
  int crossMinExp = 1000;                  // returns worth less do not cross to another island
  std::int64_t siteWaitMs = 3 * 60'000;    // standing in a site: the Client reports it within a minute or so
  std::int64_t closeWaitMs = 60'000;       // a step without deliverer closes by itself
  double waitExpPerMin = 250;              // wait for a rare monster while the task still pays this much (cap below)
  std::int64_t huntRotateMs = 2 * 60'000;  // no progress at one spawn this long: try the next one
  std::int64_t huntStallMaxMs = 45 * 60'000;
  int maxQuestLevelAbove = 0;  // accept only levelMin <= level + this
  // Task kind filters (docs/design/phase-0.5-navigation.md): no timed or party tasks, no boss,
  // elites only up to eliteMaxAbove levels over the character, no task without exp (once the
  // facts are loaded from the Client; the Quest Planner may still pick one for its item).
  std::unordered_map<std::uint32_t, game::MonsterRank> monsterRank;
  std::unordered_map<std::uint32_t, int> monsterLevel;
  int eliteMaxAbove = 2;
  int monsterMaxAbove = 5;           // any wanted monster this far over the character: not for us
  std::int64_t planWaitMs = 60'000;  // a plan was asked for: wait this long before the nearest task
  // Trips longer than navMinM go through the Navigator (legs, recovery, advisor); unset: straight.
  Navigator* nav = nullptr;
  double navMinM = 30;
  std::int64_t navTimeoutMs = 20 * 60'000;
};

struct QuestView {
  std::optional<game::HostState> host;
  std::optional<game::Character> character;
  std::optional<std::vector<game::ActiveQuest>> active;
  std::optional<std::set<std::uint32_t>> finished;
  std::optional<std::vector<game::ServiceNpc>> npcs;
  std::optional<std::vector<game::InventoryItem>> items;
  std::optional<game::Motion> motion;
};

// What Auto Farm must do for the current kill task.
struct HuntRequest {
  std::uint32_t task = 0;
  double x = 0, z = 0, radiusM = 0;
  std::set<std::uint32_t> tids;
  bool operator==(const HuntRequest&) const = default;
};

class QuestEngine {
 public:
  enum class Phase { Stopped, Planning, Walking, Hello, Serving, Hunting, Visiting, Idle };

  QuestEngine(QuestConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock);

  void start();
  void stop(const std::string& reason = "stopped");
  void setPaused(bool paused) { paused_ = paused; }
  void tick(const QuestView& view);

  // The kill task being hunted, when Auto Farm should run for it.
  std::optional<HuntRequest> hunt() const { return phase_ == Phase::Hunting ? hunt_ : std::nullopt; }
  Phase phase() const { return phase_; }
  static const char* phaseName(Phase p);
  nlohmann::json status() const;
  // Skipped tasks as {"task": wall-clock ms until}, to keep them across daemon restarts.
  nlohmann::json skips() const;
  void restoreSkips(const nlohmann::json& j);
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
  nlohmann::json refusalHistory() const;
  // Why a catalog task is not eligible by kind ("" = eligible).
  std::string kindFilter(const game::TaskInfo& t, int level) const;

  // Objectives met (exposed for tests). `nowUnix` is wall-clock unix seconds for method 5.
  static bool complete(const game::ActiveQuest& q, const std::vector<game::InventoryItem>* items, std::int64_t nowUnix = 0);

 private:
  enum class Service { Accept, Return, Buy };
  void plan(const QuestView& v);
  bool planRound(const QuestView& v, std::string& idle);
  void walk(const QuestView& v);
  void visit(const QuestView& v);  // method 4: stand inside dest_'s box until the step closes
  void serve(const QuestView& v);
  void begin(std::uint32_t task, std::uint32_t npc, Service s, const QuestView& v);
  void refuse(std::uint32_t task, const std::string& reason);
  void closeDialog();
  std::optional<QuestPoint> nearestSpawn(std::uint32_t tid, const platform::Vec3& from,
                                         const std::unordered_map<std::uint32_t, std::vector<QuestPoint>>& m,
                                         const std::vector<QuestPoint>& tried = {}) const;
  bool skipped(std::uint32_t task) const;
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
  std::optional<HuntRequest> hunt_;
  std::uint32_t task_ = 0, npcTid_ = 0, npcId_ = 0;
  Service service_ = Service::Accept;
  std::uint32_t buyItem_ = 0, buyIndex_ = 0;
  int buyCount_ = 0, buyBefore_ = 0;
  QuestPoint dest_{};
  platform::Vec3 standPos_{};
  std::int64_t standMs_ = -1;  // since when the character stands at standPos_ (-1: walking)
  int serviceTry_ = 0;
  std::int64_t phaseMs_ = 0, lastMoveMs_ = 0, sentMs_ = 0, progressMs_ = 0;
  double bestDist_ = 0;
  int huntProgress_ = -1;
  std::int64_t huntProgressMs_ = 0, huntStartMs_ = 0;
  bool huntArrived_ = false;
  std::int64_t huntGroundMs_ = -1;  // at this spawn since (or last progress there); -1: on the way
  game::QuestSite site_{};
  std::uint32_t closing_ = 0;  // step done, waiting for the server to close it
  std::int64_t closingMs_ = 0;
  std::vector<QuestPoint> huntTried_;  // spawns without luck since the last progress
  bool allowCross_ = false;            // this round looks at other islands too
  std::map<std::uint32_t, std::int64_t> skipUntil_;
  std::map<std::uint32_t, int> refusalsOf_;
  int accepted_ = 0, delivered_ = 0, refused_ = 0;
  std::string idleReason_, name_;
};

}  // namespace tcg::features
