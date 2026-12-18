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
  std::vector<QuestMonster> monsters;
};

// The host's task interface address, nullopt when it does not validate.
std::optional<std::uint32_t> taskInterface(const platform::Memory& m, std::uint32_t host);

// Active tasks in list order (parents before their children). nullopt when unreadable.
std::optional<std::vector<ActiveQuest>> readActiveQuests(const platform::Memory& m, std::uint32_t host);

// Ids in the finished list.
std::optional<std::set<std::uint32_t>> readFinishedQuests(const platform::Memory& m, std::uint32_t host);

// One top-level task of data\tasks.data (the fixed block only; sub-tasks are not listed).
struct TaskInfo {
  std::uint32_t id = 0;
  std::string name;
  std::uint32_t giverNpc = 0, deliverNpc = 0;
  int method = 0;
  int levelMin = 0, levelMax = 0;
  int monsterCount = 0;
  int timeLimitS = 0;   // > 0: timed task
  int teamMembers = 0;  // > 0: a party is required
  // From the Client's template table (taskFacts), 0 until filled.
  int exp = 0, gold = 0;
  std::vector<std::uint32_t> monsterTids;
};

// The ATaskTempl* of a task id from the Client's template table (re/notes/quests.md).
std::optional<std::uint32_t> taskTemplate(const platform::Memory& m, std::uint32_t id);

// Fills exp, gold and monsterTids of each task from the Client. Returns how many were found.
int fillTaskFacts(const platform::Memory& m, std::vector<TaskInfo>& tasks);

// Parses the task file bytes. Empty when the header is not version 0x7c.
std::vector<TaskInfo> parseTaskFile(std::span<const std::byte> file);
std::vector<TaskInfo> loadTaskFile(const std::filesystem::path& path);

}  // namespace tcg::game
