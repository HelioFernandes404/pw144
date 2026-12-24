#pragma once
// Quests (tasks): the host's active and finished lists in Client memory, and the task catalog
// from data\tasks.data (re/notes/quests.md).
#include "game/offsets.h"
#include "platform/memory.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace tcg::game {

struct QuestMonster {
  std::uint32_t tid = 0;
  int wanted = 0;
  int killed = 0;              // the entry's kill counter
  std::uint32_t dropItem = 0;  // != 0: progress is an item count, not kills
  int dropWanted = 0;
  float dropChance = 0;  // of dropItem per kill (template facts only)
};

struct QuestItem {
  std::uint32_t tid = 0;
  int count = 0;
};

// A place to stand in (method 4).
struct QuestSite {
  float minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0;
};

// How a task closes and what comes after it (template flags, 0x924650).
struct TaskFlow {
  bool known = false;         // template read
  bool sequential = false;    // its steps come one after the other
  bool hasNext = false;       // it has a next sibling
  bool closesParent = false;  // its success finishes the parent whatever else is open
  bool returned = false;      // finished, it waits for a return at an NPC instead of closing by itself
};

// One of the rewards to pick from on the return.
struct AwardChoice {
  std::vector<QuestItem> items;
  bool random = false;  // the server rolls one of them
};

// Public quest stage: a monster whose kill gives contribution, and how much when killed alone.
struct Contributor {
  std::uint32_t tid = 0;
  int points = 0;
};

struct ActiveQuest {
  std::uint32_t id = 0;
  int parent = -1;  // index in the list, -1 for a top-level task
  int child = -1;
  std::uint32_t templ = 0;  // ATaskTempl* in the Client
  std::string name;         // UTF-8
  std::uint32_t giverNpc = 0, deliverNpc = 0;
  int method = 0;
  int levelMin = 0, levelMax = 0;
  std::int64_t acceptTime = 0;  // unix seconds (active entry +0x07)
  int waitSeconds = 0;          // method 5 (template +0x38b)
  std::vector<QuestMonster> monsters;
  std::vector<QuestItem> items;           // wanted (method 2)
  std::vector<QuestSite> sites;           // method 4
  int siteMap = 0;                        // world id of the sites, 1 = world
  std::vector<Contributor> contributors;  // public quest stage: monsters whose kill counts
  TaskFlow flow;
  std::vector<AwardChoice> choices;  // when there is more than one; its position is what the return sends
};

// The host's task interface address, nullopt when it does not validate.
std::optional<std::uint32_t> taskInterface(const platform::Memory& m, std::uint32_t host);

// Active tasks in list order (parents before their children). nullopt when unreadable.
std::optional<std::vector<ActiveQuest>> readActiveQuests(const platform::Memory& m, std::uint32_t host);

// The finished list also holds tasks that failed or were abandoned: those do not count as done.
struct QuestHistory {
  std::set<std::uint32_t> done, failed;
};
std::optional<QuestHistory> readQuestHistory(const platform::Memory& m, std::uint32_t host);
// Ids done (QuestHistory::done).
std::optional<std::set<std::uint32_t>> readFinishedQuests(const platform::Memory& m, std::uint32_t host);

// What the Client shows of the public quest it follows (re/notes/public-quest.md); root 0: none.
struct PublicQuestState {
  std::uint32_t root = 0, stage = 0;
  int points = 0, classRank = 0, rank = 0;  // contribution of the character; ranks below 1: none
};
std::optional<PublicQuestState> readPublicQuest(const platform::Memory& m);

// One step of a container task (method 0).
struct SubTask {
  std::uint32_t id = 0;
  std::uint32_t deliverNpc = 0;
  int method = 0;
  int timeLimitS = 0;
  int waitSeconds = 0;
  int siteMap = 0;
  bool site = false;
  std::vector<std::uint32_t> monsterTids;
  std::vector<QuestMonster> kills;
  std::vector<QuestItem> items;
  QuestSite box;                          // when site
  std::vector<Contributor> contributors;  // public quest stage: monsters whose kill counts
};

// One top-level task of data\tasks.data (the fixed block only; sub-tasks are not listed).
struct TaskInfo {
  std::uint32_t id = 0;
  std::string name;
  std::uint32_t giverNpc = 0, deliverNpc = 0;
  int method = 0;
  int levelMin = 0, levelMax = 0;
  int monsterCount = 0;
  int timeLimitS = 0;                  // > 0: timed task
  int waitSeconds = 0;                 // method 5 (template +0x38b)
  int teamMembers = 0;                 // > 0: a party is required
  std::vector<std::uint32_t> classes;  // that may take it; empty: every one
  // From the Client's template table (taskFacts), 0 until filled.
  int exp = 0, gold = 0;
  std::vector<std::uint32_t> monsterTids;  // of its steps too
  std::vector<QuestMonster> kills;         // its own
  std::vector<std::uint32_t> premises;     // tasks that must be finished before
  int premisesNeeded = 0;                  // how many of them; 0: all
  bool retakeFailed = true;                // may be taken again after failing or abandoning it
  std::vector<QuestItem> needed;           // required to accept (template +0x170/+0x174)
  std::vector<QuestItem> items;            // wanted (method 2)
  std::vector<QuestItem> given;            // on accept
  std::vector<SubTask> steps;              // method 0, flattened in order
};

// The ATaskTempl* of a task id from the Client's template table (re/notes/quests.md).
std::optional<std::uint32_t> taskTemplate(const platform::Memory& m, std::uint32_t id);

// What returning a Task, or one of its steps, gives.
struct TaskAward {
  std::uint32_t task = 0;
  int exp = 0, gold = 0;
  std::vector<AwardChoice> choices;  // one: no choice to make
};
// The awards of root Task `id` and of its steps, those that give something; nullopt: not loaded.
std::optional<std::vector<TaskAward>> taskAwards(const platform::Memory& m, std::uint32_t id);

// Fills exp, gold and monsterTids of each task from the Client. Returns how many were found.
int fillTaskFacts(const platform::Memory& m, std::vector<TaskInfo>& tasks);

// Parses the task file bytes. Empty when the header is not version 0x7c.
std::vector<TaskInfo> parseTaskFile(std::span<const std::byte> file);
std::vector<TaskInfo> loadTaskFile(const std::filesystem::path& path);

}  // namespace tcg::game
