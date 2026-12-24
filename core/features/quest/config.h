#pragma once
// Auto Quest's configuration and what it reads each tick, shared by the engine and its parts.
#include "features/npc_service.h"
#include "features/quest/types.h"
#include "game/mobs.h"
#include "game/quests.h"
#include "game/reader.h"
#include "game/teleports.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <unordered_map>
#include <vector>

namespace tcg::features {

class Navigator;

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
  NpcServiceConfig service;
  std::int64_t refuseSkipMs = 2 * 3600'000;       // refused service (prerequisite, full bag...)
  std::int64_t huntStallMs = 10 * 60'000;         // hunting with no kill/drop progress this long: give up for a while
  std::int64_t deliverRetryMs = 3 * 60'000;       // stuck walking to a deliverer: retry this soon (x2 each time)
  std::int64_t stuckMs = 30'000;                  // no 3 m of progress toward the NPC in this long: stuck
  std::int64_t unreachableSkipMs = 6 * 3600'000;  // another island, cliffs: retry much later
  // [quest] active_only: the user accepts Tasks and hands them in; only the objectives of the active
  // ones are worked on (quest/active_tasks.h), and with handIn the last return.
  bool activeOnly = false;
  bool handIn = false;  // active_only: finished Tasks are returned too
  // Trips on wings (QuestView::canFly, live with scripts/quest-run): to an NPC from flyMinM, to a
  // hunting ground from FarmConfig::flyMinM; this far above both ends and never lower than flyClearM.
  double flyMinM = 60, flyHeightM = 45, flyClearM = 22;
  double asideM = 15;                   // an NPC that did not answer: step aside and come again
  std::int64_t asideMs = 12'000;        // at most this long
  double huntRangeM = 500;              // the hunt patrols the spawns this close to the first one
  double activeMaxDistM = 3000;         // replaces giverMaxDistM: the user chose these Tasks
  std::int64_t resumeDelayMs = 20'000;  // idle: the user stopped accepting and moving this long
  // Whether the character can walk from a to b (same island); unset: everything is reachable.
  std::function<bool(const QuestPoint& a, const QuestPoint& b)> reachable;
  // Where the character can stand nearest to `p`, coming from `from`; nullopt: nowhere near it. coord_data
  // spawns are approximate. Unset: every spawn is fine as it is.
  std::function<std::optional<QuestPoint>(const QuestPoint& from, const QuestPoint& p)> standable;
  // Another island that a planned trip (swims included) gets to. Asked only when nothing is left to
  // do on this one. It may be slow: the Daemon caches it.
  std::function<bool(const QuestPoint& a, const QuestPoint& b)> crossable;
  // An answer of `crossable` is still being searched: false may turn into true.
  std::function<bool()> deciding;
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
  // A teleport route worth taking from a to b, with what the character has now. With activeOnly a
  // trip that has one is not made: the user decides (needs_teleport).
  std::function<std::optional<game::TeleportRoute>(const QuestPoint& a, const QuestPoint& b)> teleportRoute;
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
  std::optional<std::set<std::uint32_t>> failed;  // failed or abandoned
  std::optional<std::vector<game::ServiceNpc>> npcs;
  std::optional<std::vector<game::InventoryItem>> items;
  std::optional<game::Motion> motion;
  std::optional<game::MoveOrder> move;                   // where the Client is walking to
  bool canFly = false;                                   // a flight item is worn
  std::optional<std::vector<game::InventoryItem>> worn;  // by equipment slot
  std::optional<int> money;
  std::optional<std::vector<game::Skill>> skills;  // learned, the passive ones too
  std::optional<game::PetCorral> pets;
  std::optional<game::PublicQuestState> publicQuest;
  bool farmJump = false;  // Auto Farm may make the character jump now (FarmEngine::jumping)
};

}  // namespace tcg::features
