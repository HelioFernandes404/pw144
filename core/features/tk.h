#pragma once
// TK (GLOSSARY: TK, Tier; docs/design/phase-0.8-tk.md; re/notes/tk.md).
//
// Deterministic: every tick the next step is decided from the state read in memory only
// (decideTk, a pure function), so a relog or a Daemon restart resumes where the game is:
//   root Task active -> the next missing part of one container (box, kills, wait/turn-in);
//   else a token in the pack -> accept at the envoy; else -> buy the token at the envoy.
// TkEngine carries the step out (Navigator trips, NPC services, a HuntRequest for Auto Farm).
// A step that times out is retried once; a second timeout stops TK (step_timeout:<step>).
#include "features/executor.h"
#include "features/navigator.h"
#include "features/questing.h"
#include "game/quests.h"
#include "game/reader.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace tcg::features {

// One "Por Justiça" choice: the player picks it at the envoy (live 2026-12-21); accepting the
// container makes the root and only that container active.
struct TkVariant {
  std::uint32_t container = 0;
  std::uint32_t monster = 0;  // its kill objective
};

// One level band of TK (re/notes/tk.md, "Task tree").
struct TkTier {
  std::string name;  // "70-74"
  int levelMin = 0, levelMax = 0;
  std::uint32_t root = 0;             // root Task
  std::uint32_t token = 0;            // item needed to accept (Sinal de Prêmio e Castigo N)
  std::uint32_t envoy = 0;            // NPC that sells the token, gives TK and takes the wait step
  int shopIndex = 0;                  // 0-based index of the token in the envoy's sell list
  int price = 0;                      // coins
  std::uint32_t reward = 0;           // item the root awards (a cycle without it failed); 0 = not decoded
  std::uint32_t boxNpc = 0;           // takes the box (Louve os Bons)
  std::vector<TkVariant> variants{};  // empty: not decoded, the root itself is accepted
};

// Every Tier from the client data; only `TkConfig::tiers` are run.
const std::vector<TkTier>& tkTiers();
// Root Task ids of every Tier (Auto Quest leaves them alone).
std::set<std::uint32_t> tkRoots();

struct TkConfig {
  std::set<std::string> tiers{"70-74"};  // enabled Tier names
  std::uint32_t variant = 0;             // monster tid of the variant to pick; 0 = the one nearest the box NPC
  int maxCycles = 0;                     // 0 = no limit
  int maxDeaths = 3;                     // deaths in one cycle
  int moneyMargin = 20'000;              // kept on top of the token price (teleport fees)
  std::optional<int> shopIndex;          // overrides the Tier's index (live check of the index base)
  double flyMinM = 30;                   // the Navigator flies trips longer than this (flight first)
  double flyAltitudeM = 60;              // climb this far above the takeoff ground, then fly straight
  int waitMarginS = 15;                  // after accept + wait before turning the wait step in
  double approachM = 40;                 // the trip ends this close to the NPC's spawn; the rest is the approach
  double hopAboveNpcM = 2.5;             // an air hop cruises this far above the NPC's feet (under its roof)
  double hopArriveM = 1.5;               // an air hop ends its cruise this close to the NPC, then drops onto it
  double approachMaxDyM = 4;             // NPC this much higher/lower (roof, ledge): hop over by air
  std::int64_t approachStallMs = 6000;   // walking to the NPC without progress: hop over by air
  int airHops = 2;                       // per step, then the step fails
  std::int64_t airHopTimeoutMs = 2 * 60'000;
  double npcRangeM = 3;  // QuestEngine's empirical NPC service constants
  std::int64_t settleMs = 1000;
  std::int64_t helloGapMs = 1500;
  std::int64_t replyTimeoutMs = 6000;
  int serviceTries = 2;  // hello + service again after a silent reply
  std::int64_t moveReissueMs = 3000;
  std::int64_t travelTimeoutMs = 20 * 60'000;  // one trip to an NPC
  std::int64_t closeTimeoutMs = 90'000;        // a finished step the server should close itself
  std::int64_t waitReturnRetryMs = 60'000;     // the wait step refused ("not yet"): try again
  std::int64_t waitReturnCapMs = 50 * 60'000;  // ...for at most this long (60 min text vs 1200 s data)
  double huntRadiusM = 60;
  std::int64_t huntRotateMs = 3 * 60'000;                                // no kill at one spawn this long: the next spawn
  std::int64_t huntStallMs = 15 * 60'000;                                // no kill at all this long: the step timed out
  std::unordered_map<std::uint32_t, std::vector<QuestPoint>> npcSpawns;  // coord_data, NPC tid -> points
  std::unordered_map<std::uint32_t, std::vector<QuestPoint>> mobSpawns;  // monster tid -> points
  Navigator* nav = nullptr;
};

// What decideTk reads (all from memory).
struct TkFacts {
  int level = 0;
  int money = 0;
  const std::vector<game::ActiveQuest>* active = nullptr;
  const std::vector<game::InventoryItem>* items = nullptr;  // pack + task pack
  std::int64_t nowUnix = 0;
  int cyclesDone = 0;
  int deathsThisCycle = 0;
};

struct TkStep {
  enum class Kind { Buy, Accept, Box, Hunt, Wait, Return, Closing, Stop };
  Kind kind = Kind::Stop;
  const TkTier* tier = nullptr;
  std::uint32_t task = 0;        // the Task to accept / return / hunt / wait for
  std::uint32_t npc = 0;         // NPC tid to visit
  int method = 0;                // of the active part (Return of a wait step: 5)
  std::set<std::uint32_t> tids;  // Hunt: monsters still wanted
  int killed = 0;                // Hunt: kills so far (progress)
  std::string reason;            // Stop
  static const char* kindName(Kind k);
  // Same key = same step (progress inside a Hunt does not change it).
  std::string key() const;
};

// The container to accept: TkConfig::variant, else the monster spawn nearest the box NPC.
std::uint32_t chooseVariant(const TkTier& tier, const TkConfig& c);

// The next step for this state; Stop carries the reason. Pure: same facts, same step.
TkStep decideTk(const TkFacts& f, const TkConfig& c);

struct TkView {
  std::optional<game::HostState> host;
  std::optional<game::Character> character;
  bool dead = false;
  std::optional<int> money;
  std::optional<std::vector<game::ActiveQuest>> active;
  std::optional<std::vector<game::InventoryItem>> items;  // pack + task pack
  std::optional<std::vector<game::ServiceNpc>> npcs;
  std::optional<game::Motion> motion;
};

class TkEngine {
 public:
  TkEngine(TkConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock);

  void start(int level = 0);
  void stop(const std::string& reason = "stopped");
  bool running() const { return running_; }
  void setPaused(bool paused) { paused_ = paused; }
  void tick(const TkView& v);
  // The kill step being hunted: Auto Farm runs on it.
  std::optional<HuntRequest> hunt() const { return running_ && step_.kind == TkStep::Kind::Hunt ? hunt_ : std::nullopt; }
  const TkStep& step() const { return step_; }
  int cycles() const { return cycles_; }
  const std::string& stopReason() const { return stopReason_; }
  nlohmann::json status() const;

 private:
  enum class Sub { Travel, Approach, AirHop, Hello, Serving, Stand, Hunting, Closing };
  void begin(const TkStep& s, const TkView& v);
  void fail(const std::string& why, const TkView& v);
  void service(const TkView& v);
  void travel(const TkView& v);
  void approach(const TkView& v);
  void airHop(const TkView& v);
  void huntTick(const TkView& v);
  void cancelNav();
  void closeDialog();
  std::optional<QuestPoint> nearest(const std::vector<QuestPoint>& pts, const platform::Vec3& from) const;

  TkConfig c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  bool running_ = false, paused_ = false, wasDead_ = false, navUsed_ = false;
  std::string stopReason_;
  TkStep step_;
  Sub sub_ = Sub::Travel;
  int attempt_ = 0, serviceTry_ = 0, airHops_ = 0;
  double approachBest_ = -1;
  std::int64_t approachProgressMs_ = 0;
  QuestPoint dest_{};
  platform::Vec3 standPos_{};
  std::int64_t stepMs_ = 0, subMs_ = 0, standMs_ = -1, lastMoveMs_ = 0, sentMs_ = 0, firstReturnMs_ = -1;
  // Hunt
  std::optional<HuntRequest> hunt_;
  std::vector<QuestPoint> huntOrder_;  // spawns of the hunted monsters, nearest first at step start
  std::size_t huntSpawn_ = 0;
  int huntKilled_ = -1;
  std::int64_t huntProgressMs_ = 0, huntSpawnMs_ = 0;
  // Cycle
  bool rootActive_ = false;
  std::string tierName_;
  int cycles_ = 0, deaths_ = 0;
  std::int64_t cycleStartMs_ = 0;
  int cycleExp_ = 0, cycleLevel_ = 0, cycleMoney_ = 0;
  const TkTier* cycleTier_ = nullptr;
  int rewardStart_ = 0;
  std::int64_t exitMs_ = -1;  // the root left the active list: waiting for its reward
  int buyMoney_ = -1;         // money when the buy was sent
};

}  // namespace tcg::features
