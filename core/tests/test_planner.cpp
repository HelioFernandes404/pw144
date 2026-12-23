// tcg quest suggest and why, the shops of the Client's data, and the purchase itself.
#include "fakes.h"
#include "features/npc_visit.h"
#include "features/quest/explain.h"
#include "features/quest/planner.h"
#include "game/shops.h"

#include <catch_amalgamated.hpp>

#include <chrono>
#include <filesystem>

using namespace tcg;
using namespace tcg::features;

namespace {
PlanTask talk(std::uint32_t id, float x, int exp, int levelMin = 1) {
  PlanTask t;
  t.id = id;
  t.levelMin = levelMin;
  t.exp = exp;
  t.stops = {{PlanStop::Kind::Accept, 1, {x, 0, 0}, 0, 0, 0, 10}, {PlanStop::Kind::Talk, 2, {x + 45, 0, 0}, 0, 0, 0, 10}};
  return t;
}
std::vector<std::uint32_t> ids(const QuestPlan& p, const std::vector<PlanTask>& t) {
  std::vector<std::uint32_t> out;
  for (const auto& o : p.order) out.push_back(t[o.task].id);
  return out;
}
}  // namespace

TEST_CASE("plan: a level gained on the way opens the next Task") {
  std::vector<PlanTask> tasks{talk(2, 0, 500, 11), talk(1, 0, 100)};
  PlanStart start{{0, 0, 0}, 10, 0, {}, [](int) { return 100; }};
  auto plan = planQuests(tasks, start, {}, {});
  CHECK(ids(plan, tasks) == std::vector<std::uint32_t>{1, 2});
  CHECK(plan.exp == 600);
  CHECK(plan.level == 16);
  start.expToLeave = [](int) { return 1000; };
  CHECK(ids(planQuests(tasks, start, {}, {}), tasks) == std::vector<std::uint32_t>{1});
}

TEST_CASE("plan: premises, level ceilings and monsters too strong") {
  std::vector<PlanTask> tasks{talk(1, 0, 10), talk(2, 0, 100), talk(3, 0, 100), talk(4, 0, 100)};
  tasks[1].premises = {1};
  tasks[2].monsterLevel = 30;
  tasks[3].levelMax = 9;
  PlanStart start{{0, 0, 0}, 10, 0, {}, {}};
  CHECK(ids(planQuests(tasks, start, {}, {}), tasks) == std::vector<std::uint32_t>{1, 2});
  tasks[1].premises = {99};
  CHECK(ids(planQuests(tasks, start, {}, {}), tasks) == std::vector<std::uint32_t>{1});
  start.finished = {99};
  CHECK(planQuests(tasks, start, {}, {}).order.size() == 2);
}

TEST_CASE("plan: the time given decides between far and near") {
  std::vector<PlanTask> tasks{talk(1, 0, 100), talk(2, 5000, 1000)};
  PlanStart start{{0, 0, 0}, 10, 0, {}, {}};
  PlanLimits limits;
  limits.seconds = 600;
  auto shortPlan = planQuests(tasks, start, {}, limits);
  CHECK(ids(shortPlan, tasks) == std::vector<std::uint32_t>{1});
  CHECK(shortPlan.seconds <= 600);
  limits.seconds = 3600;
  CHECK(planQuests(tasks, start, {}, limits).exp == 1100);
  PlanSpeeds wings;
  wings.wings = true;
  CHECK(travelSeconds(wings, {0, 0, 0}, {1000, 0, 0}) < travelSeconds({}, {0, 0, 0}, {1000, 0, 0}));
  CHECK(travelSeconds(wings, {0, 0, 0}, {30, 0, 0}) == travelSeconds({}, {0, 0, 0}, {30, 0, 0}));
}

TEST_CASE("plan: a long list and four hours stay quick") {
  std::vector<PlanTask> tasks;
  for (std::uint32_t i = 0; i < 120; ++i)
    tasks.push_back(talk(i + 1, static_cast<float>(i * 37 % 1500), 50 + static_cast<int>(i)));
  PlanLimits limits;
  limits.seconds = 4 * 3600;
  auto t0 = std::chrono::steady_clock::now();
  auto plan = planQuests(tasks, {{0, 0, 0}, 10, 0, {}, {}}, {}, limits);
  CHECK(plan.order.size() > 60);
  CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
}

TEST_CASE("plan: Tasks to choose from, with kills by drop chance and Tasks behind others") {
  QuestConfig c;
  game::TaskInfo a;
  a.id = 1, a.name = "a", a.giverNpc = 10, a.deliverNpc = 11, a.method = 1, a.levelMin = 5, a.exp = 100;
  a.kills = {{20, 0, 0, 30, 4, 0.5F}};
  a.monsterTids = {20};
  a.monsterCount = 1;
  auto b = a, far = a, high = a;
  b.id = 2, b.premises = {1};
  far.id = 3, far.giverNpc = 12;
  high.id = 4, high.levelMin = 40;
  c.catalog = {b, a, far, high};
  c.npcSpawns = {{10, {{0, 0, 0}}}, {11, {{50, 0, 0}}}, {12, {{9000, 0, 0}}}};
  c.mobSpawns = {{20, {{30, 0, 0}}}};
  c.monsterLevel = {{20, 9}};
  QuestView v;
  v.host = game::HostState{1, 2, {0, 0, 0}};
  v.character = game::Character{1, 10, 0, 0, 0, 0, 0, 0, 0};
  v.active = std::vector<game::ActiveQuest>{};
  v.finished = std::set<std::uint32_t>{};
  v.items = std::vector<game::InventoryItem>{};
  PlanSource s{c, v, true, 3, 1500, [](std::uint32_t) { return 7; }, {}};
  auto tasks = planTasks(s, {});
  REQUIRE(tasks.size() == 2);
  CHECK(tasks[0].id == 1);
  CHECK(tasks[1].id == 2);
  REQUIRE(tasks[0].stops.size() == 3);
  CHECK(tasks[0].stops[1].count == 8);
  CHECK(tasks[0].stops[1].exp == 56);
  CHECK(tasks[0].monsterLevel == 9);
  s.skipped = [](std::uint32_t id) { return id == 1; };
  CHECK(planTasks(s, {}).empty());  // 2 waits for 1
}

TEST_CASE("why: every reason a Task is not offered") {
  QuestConfig c;
  c.npcSpawns = {{10, {{0, 0, 0}}}};
  game::TaskInfo t;
  t.id = 5, t.name = "t", t.giverNpc = 10, t.deliverNpc = 10, t.method = 3, t.levelMin = 20, t.exp = 10;
  t.premises = {1, 2};
  t.needed = {{700, 3}};
  QuestView v;
  v.host = game::HostState{1, 2, {0, 0, 0}};
  v.character = game::Character{1, 10, 0, 0, 0, 0, 0, 0, 0};
  v.finished = std::set<std::uint32_t>{1};
  v.items = std::vector<game::InventoryItem>{};
  auto r = whyNot(c, t, v, true);
  REQUIRE(r.size() == 3);
  CHECK(r[0].what == "level");
  CHECK(r[0].needed == 20);
  CHECK(r[1].what == "prerequisite");
  CHECK(r[1].ids == std::vector<std::uint32_t>{2});
  CHECK(r[2].what == "missing_item");
  t.levelMin = 1, t.premises = {1}, t.needed = {};
  CHECK(whyNot(c, t, v, true).empty());
  v.finished->insert(5);
  CHECK(whyNot(c, t, v, true)[0].what == "finished");
}

TEST_CASE("real elements.data: what NPCs sell") {
  auto root = std::filesystem::path(TCG_SOURCE_DIR) / "The Classic PW 1.4.4";
  if (!std::filesystem::exists(root / "data" / "elements.data")) SKIP("Client install not present");
  auto shops = game::loadShops(root);
  CHECK(shops.size() == 675);
  const auto& goods = shops.at(24979);
  REQUIRE_FALSE(goods.empty());
  for (const auto& g : goods) CHECK((g.index >= 0 && g.index < 256));
  CHECK(game::loadShops("/nonexistent").empty());
}
