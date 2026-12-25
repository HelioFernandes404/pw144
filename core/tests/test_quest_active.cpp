// Auto Quest with [quest] active_only: the user accepts and (hand_in = "user") hands in, it does the objectives.
#include "fakes.h"
#include "features/quest/active_tasks.h"
#include "features/questing.h"

#include <catch_amalgamated.hpp>
#include <limits>

using namespace tcg;
using features::Closes;
using features::closesOnReturn;
using Phase = features::QuestEngine::Phase;

namespace {
constexpr std::uint32_t kNpc = 24979, kFarNpc = 24977, kMob = 25102, kFarMob = 25103;

game::ActiveQuest entry(std::uint32_t id, int method, std::uint32_t npc, int parent = -1) {
  game::ActiveQuest q;
  q.id = id;
  q.name = "t" + std::to_string(id);
  q.method = method;
  q.deliverNpc = npc;
  q.parent = parent;
  q.flow = {true, false, false, false, npc != 0};
  return q;
}

game::ActiveQuest kill(std::uint32_t id, std::uint32_t mob, int killed, std::uint32_t npc = kNpc, int parent = -1) {
  auto q = entry(id, 1, npc, parent);
  q.monsters = {{mob, 5, killed, 0, 0}};
  return q;
}

// A container whose steps come in order, with its current step.
std::vector<game::ActiveQuest> chain(game::ActiveQuest step, bool last) {
  auto root = entry(966, 0, 0);
  root.child = 1;
  root.flow.sequential = true;
  step.parent = 0;
  step.flow.hasNext = !last;
  step.flow.closesParent = last;
  return {root, step};
}

struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::QuestEngine eng;
  features::QuestView v;

  static features::QuestConfig cfg() {
    features::QuestConfig c;
    game::TaskInfo t;  // a Task the default mode accepts at once
    t.id = 20126;
    t.name = "offer";
    t.giverNpc = t.deliverNpc = kNpc;
    t.method = 1;
    t.levelMax = 24;
    t.monsterCount = 1;
    c.catalog = {t};
    c.npcSpawns = {{kNpc, {{100, 0, 0}}}, {kFarNpc, {{200, 0, 0}}}};
    c.mobSpawns = {{kMob, {{400, 0, 0}}}, {kFarMob, {{0, 0, 1500}}}};
    c.service.settleMs = 0;
    c.service.tries = 1;
    c.activeOnly = true;
    return c;
  }
  explicit Rig(features::QuestConfig c = cfg()) : eng(std::move(c), exec, bus, clock) {
    v.host = game::HostState{1, 2, {0, 0, 0}};
    v.character = game::Character{0x8d4c0, 12, 0, 0, 0, 0, 0, 0, 0};
    v.active = std::vector<game::ActiveQuest>{};
    v.finished = std::set<std::uint32_t>{};
    v.npcs = std::vector<game::ServiceNpc>{{0x8010cd73, kNpc, {101, 0, 0}}};
    v.items = std::vector<game::InventoryItem>{};
    eng.start();
  }
  void tick(std::int64_t ms = 250) {
    clock.advance(ms);
    eng.tick(v);
  }
  void run(int seconds) {
    for (int i = 0; i < seconds; ++i) tick(1000);
  }
  int commands() const { return exec.count("moveto") + exec.count("hello") + exec.count("accept") + exec.count("return"); }
};
}  // namespace

TEST_CASE("active quests: which return is the final hand-in") {
  using List = std::vector<game::ActiveQuest>;
  CHECK(closesOnReturn(List{entry(1, 3, kNpc)}, 0) == Closes::Root);  // a Task without steps
  CHECK(closesOnReturn(chain(entry(967, 3, kNpc), false), 1) == Closes::Step);
  CHECK(closesOnReturn(chain(entry(969, 3, kNpc), true), 1) == Closes::Root);

  auto l = chain(entry(969, 3, kNpc), true);
  l[1].flow.closesParent = false;  // no next one: the container closes all the same
  CHECK(closesOnReturn(l, 1) == Closes::Root);
  l[0].flow.returned = true;  // the container has its own return: that one is the hand-in
  CHECK(closesOnReturn(l, 1) == Closes::Step);
  l[0].flow.returned = false;
  l[1].flow.known = false;
  CHECK(closesOnReturn(l, 1) == Closes::Unknown);

  // Steps open at the same time: only the last one open closes the container.
  List together{entry(10, 0, 0), entry(11, 3, kNpc, 0), kill(12, kMob, 0, 0, 0)};
  CHECK(closesOnReturn(together, 1) == Closes::Step);
  together.pop_back();
  CHECK(closesOnReturn(together, 1) == Closes::Root);

  // A nested container: its last step closes both only when the outer one has nothing next.
  List nested{entry(20, 0, 0), entry(21, 0, 0, 0), entry(22, 3, kNpc, 1)};
  nested[0].flow.sequential = nested[1].flow.sequential = nested[1].flow.hasNext = true;
  CHECK(closesOnReturn(nested, 2) == Closes::Step);
  nested[1].flow.hasNext = false;
  CHECK(closesOnReturn(nested, 2) == Closes::Root);
}

TEST_CASE("active quests: nothing is accepted and nothing is handed in; done is reported once") {
  Rig r;
  r.v.active = std::vector{kill(20126, kMob, 5), entry(30, 3, kNpc)};  // complete kill, talk
  r.run(120);
  CHECK(r.eng.phase() == Phase::Idle);
  CHECK(r.commands() == 0);
  CHECK(r.bus.named("quest.target_chosen").empty());
  REQUIRE(r.bus.named("quest.all_done").size() == 1);
  CHECK(r.bus.named("quest.all_done")[0].fields["ready"] == 2);
  CHECK(r.eng.status()["active"]["ready"].size() == 2);
  CHECK(r.eng.status()["active"]["ready"][0]["name"] == "t20126");

  Rig none;  // the catalog offers a Task at 100 m
  none.run(120);
  CHECK(none.commands() == 0);
}

TEST_CASE("active quests: idle leaves the character alone, the default mode levels meanwhile") {
  Rig r;
  r.run(10);
  REQUIRE(r.eng.phase() == Phase::Idle);
  CHECK_FALSE(r.eng.levelsWhenIdle());
  auto c = Rig::cfg();
  c.activeOnly = false;
  c.catalog.clear();
  Rig d(c);
  d.run(10);
  REQUIRE(d.eng.phase() == Phase::Idle);
  CHECK(d.eng.levelsWhenIdle());
}

TEST_CASE("active quests: the default mode still accepts and delivers") {
  auto c = Rig::cfg();
  c.activeOnly = false;
  Rig r(c);
  r.tick();
  CHECK(r.bus.named("quest.target_chosen").at(0).fields["action"] == "accept");
  Rig d(c);
  d.v.active->push_back(kill(20126, kMob, 5));
  d.tick();
  CHECK(d.bus.named("quest.target_chosen").at(0).fields["action"] == "deliver");
}

TEST_CASE("active quests: a talk in the middle is done, the last one is left to the user") {
  Rig r;
  r.v.active = chain(entry(967, 3, kNpc), false);
  r.tick();
  REQUIRE(r.eng.phase() == Phase::Walking);
  r.v.host->position = {100, 0, 0};
  r.tick();
  r.tick(2000);
  CHECK(r.exec.last() == "return 967 0");
  r.v.active = chain(entry(969, 3, kNpc), true);
  r.run(60);
  CHECK(r.exec.count("return") == 1);
  CHECK(r.eng.phase() == Phase::Idle);
  CHECK(r.eng.status()["active"]["ready"][0]["task"] == 966);
}

TEST_CASE("active quests: a talk that became the last one on the way is not returned") {
  Rig r;
  r.v.active = std::vector{entry(10, 0, 0), entry(11, 3, kNpc, 0), kill(12, kMob, 0, 0, 0)};
  (*r.v.active)[0].child = 1;
  r.tick();
  REQUIRE(r.eng.phase() == Phase::Walking);
  r.v.host->position = {100, 0, 0};
  r.tick();
  REQUIRE(r.eng.phase() == Phase::Hello);
  r.v.active->pop_back();
  r.run(30);
  CHECK(r.exec.count("return") == 0);
}

TEST_CASE("active quests: nearest first, and the hunt in progress is kept") {
  Rig r;
  r.v.active = std::vector{kill(1, kFarMob, 0), kill(2, kMob, 0)};
  r.tick();
  REQUIRE(r.eng.hunt());
  CHECK(r.eng.hunt()->task == 2);
  r.v.host->position = {0, 0, 1400};  // the other one is nearer now
  r.run(5);
  CHECK(r.eng.hunt()->task == 2);
  CHECK(r.bus.named("quest.hunting").size() == 1);
  (*r.v.active)[1].monsters[0].killed = 5;
  r.tick();
  REQUIRE(r.eng.hunt());
  CHECK(r.eng.hunt()->task == 1);  // 1.5 km away: the user chose it
}

TEST_CASE("active quests: resumes on a new Task once the user stops accepting and moving") {
  Rig r;
  r.run(10);
  REQUIRE(r.eng.phase() == Phase::Idle);
  r.v.active->push_back(kill(1, kMob, 0));
  r.run(15);
  CHECK(r.eng.phase() == Phase::Idle);
  r.v.active->push_back(kill(2, kMob, 0));  // still accepting
  r.run(15);
  r.v.host->position = {10, 0, 0};  // walking to the next NPC
  r.run(15);
  CHECK(r.eng.phase() == Phase::Idle);
  r.run(10);
  CHECK(r.eng.phase() == Phase::Hunting);
  for (auto& q : *r.v.active) q.monsters[0].killed = 5;
  r.run(10);
  CHECK(r.bus.named("quest.all_done").size() == 2);  // once per round of work
}

TEST_CASE("active quests: what cannot be done is listed with its reason") {
  auto c = Rig::cfg();
  c.monsterLevel = {{kFarMob, 40}};
  c.excludedRoots = {8815};
  Rig r(c);
  nlohmann::json saved{{"5", {{"until", r.clock.epochMs() + 3600'000}, {"refusals", 1}, {"reason", "hunt_stalled"}}},
                       {"6", {{"until", r.clock.epochMs() + 3600'000}, {"refusals", 1}}}};  // written before reasons were
  r.eng.restoreSkips(saved);
  auto collect = entry(3, 2, kNpc);
  collect.items = {{777, 1}};
  r.v.active = std::vector{kill(1, kFarMob, 0), kill(2, 999, 0),  collect,          entry(4, 17, kNpc),
                           kill(5, kMob, 0),    kill(6, kMob, 0), entry(8815, 0, 0)};
  r.run(30);
  CHECK(r.eng.phase() == Phase::Idle);
  std::map<std::uint32_t, std::string> why;
  auto active = r.eng.activeWork();
  for (const auto& b : active["blocked"]) why[b["task"]] = b["reason"];
  CHECK(why == std::map<std::uint32_t, std::string>{{1, "monster_level"},
                                                    {2, "spawn_unknown"},
                                                    {3, "item_source"},
                                                    {4, "method:17"},
                                                    {5, "skipped:hunt_stalled"},
                                                    {6, "skipped:unknown"},
                                                    {8815, "tk"}});
  CHECK(active["blocked"][4]["retry_in_s"] > 0);
  CHECK(r.eng.skips()["5"]["reason"] == "hunt_stalled");
}

TEST_CASE("active quests: a step that closes by itself is waited for, then reported") {
  Rig r;
  r.v.active = chain(kill(968, kMob, 5, 0), false);
  r.run(30);
  CHECK(r.eng.phase() == Phase::Planning);
  CHECK(r.bus.named("quest.all_done").empty());
  r.run(60);
  CHECK(r.eng.phase() == Phase::Idle);
  CHECK(r.eng.activeWork()["blocked"][0]["reason"] == "not_closing");
}

TEST_CASE("active quests: a timed step is waited for without reporting the end") {
  Rig r;
  auto wait = entry(40, 5, kNpc);
  wait.acceptTime = r.clock.epochMs() / 1000;
  wait.waitSeconds = 60;
  r.v.active = chain(wait, false);
  r.run(30);
  CHECK(r.eng.phase() == Phase::Idle);
  CHECK(r.bus.named("quest.all_done").empty());
  r.run(40);
  CHECK(r.eng.phase() == Phase::Walking);  // over: the talk in the middle is ours
}

TEST_CASE("active quests: real Tasks of the first village, step by step") {
  // Templates read live 2026-12-22: who does the last step.
  auto c = Rig::cfg();
  c.npcSpawns = {{3165, {{100, 0, 0}}}, {3167, {{120, 0, 0}}}, {3166, {{140, 0, 0}}}};
  c.mobSpawns = {{1063, {{200, 0, 0}}}, {1183, {{300, 0, 0}}}, {3622, {{400, 0, 0}}}};
  auto state = [&](std::vector<game::ActiveQuest> active, std::vector<game::InventoryItem> items = {}) {
    Rig r(c);
    r.v.active = std::move(active);
    r.v.items = std::move(items);
    auto i = r.v.active->size() - 1;
    return std::string(features::activeStateName(features::activeWork(c, r.v, i, false, 0).state));
  };
  auto drop = [](std::uint32_t id, std::uint32_t mob, std::uint32_t item, std::uint32_t npc) {
    auto q = entry(id, 1, npc);
    q.monsters = {{mob, 0, 0, item, 1}};
    return q;
  };
  // 945: talk to 3167 (ours), get the drop of 1183 (ours), return to 3167 (the user's).
  CHECK(state(chain(entry(1187, 3, 3167), false)) == "talk");
  CHECK(state(chain(drop(1188, 1183, 3230, 3167), true)) == "hunt");
  CHECK(state(chain(drop(1188, 1183, 3230, 3167), true), {{0, 3230, 1}}) == "ready");
  // 471: kill 1063, which closes by itself, then talk to 3165 (the user's).
  CHECK(state(chain(kill(487, 1063, 0, 0), false)) == "hunt");
  CHECK(state(chain(kill(487, 1063, 5, 0), false)) == "closing");
  CHECK(state(chain(entry(488, 3, 3165), true)) == "ready");
  // 2135: one step only, and it does not carry the closes-parent flag.
  auto one = chain(drop(2137, 3622, 7771, 3167), true);
  one[1].flow.closesParent = false;
  CHECK(state(one) == "hunt");
  CHECK(state(one, {{0, 7771, 1}}) == "ready");
  // 938: talk only.
  CHECK(state({entry(938, 3, 3166)}) == "ready");
}

TEST_CASE("active quests: a Task that is gone ends the trip to its NPC") {
  Rig r;
  r.v.active = chain(entry(967, 3, kNpc), false);
  r.tick();
  REQUIRE(r.eng.phase() == Phase::Walking);
  r.v.active->clear();
  r.tick();
  REQUIRE(r.bus.named("quest.trip_dropped").size() == 1);
  CHECK(r.bus.named("quest.trip_dropped")[0].fields["reason"] == "task_gone");
  auto moves = r.exec.count("moveto");
  r.run(30);
  CHECK(r.exec.count("moveto") == moves);
  CHECK(r.eng.activeWork()["working"].empty());
}

TEST_CASE("active quests: the default mode drops a delivery whose Task is gone too") {
  auto c = Rig::cfg();
  c.activeOnly = false;
  c.catalog.clear();
  Rig r(c);
  r.v.active->push_back(kill(20126, kMob, 5));
  r.tick();
  REQUIRE(r.eng.phase() == Phase::Walking);
  r.v.active->clear();
  r.tick();
  CHECK(r.bus.named("quest.trip_dropped").size() == 1);
}

TEST_CASE("active quests: a jump that is not ours gives the character back, then work resumes") {
  Rig r;
  r.v.active = chain(entry(967, 3, kNpc), false);
  r.tick();
  r.v.host->position = {5, 0, 0};
  r.tick(1000);
  REQUIRE(r.eng.phase() == Phase::Walking);
  r.v.host->position = {90, 0, 0};
  r.tick();
  CHECK(r.eng.phase() == Phase::Idle);
  CHECK(r.bus.named("quest.trip_dropped").at(0).fields["reason"] == "user_jumped");
  r.run(15);
  CHECK(r.eng.phase() == Phase::Idle);
  r.run(10);
  CHECK(r.eng.phase() == Phase::Walking);
}

TEST_CASE("active quests: a revive during a hunt is not the user") {
  Rig r;
  r.v.active = std::vector{kill(1, kMob, 0)};
  r.tick();
  r.v.farmJump = true;
  r.v.host->position = {900, 0, 0};
  r.tick();
  CHECK(r.eng.phase() == Phase::Hunting);
  r.v.farmJump = false;
  r.v.host->position = {0, 0, 0};
  r.tick();
  CHECK(r.eng.phase() == Phase::Idle);
}

TEST_CASE("user watch: our own orders are not the user, other destinations and held keys are") {
  using Sign = features::UserWatch::Sign;
  using Order = game::MoveOrder;
  const std::vector<platform::Vec3> ours{{100, 0, 0}, {50, 0, 0}};
  auto after = [&](const std::optional<Order>& move, const std::vector<platform::Vec3>& orders) {
    features::UserWatch w;
    auto s = Sign::None;
    for (int i = 0; i < 8 && s == Sign::None; ++i) s = w.tick(i * 250, {0, 0, 0}, move, orders, false);
    return s;
  };
  CHECK(after(std::nullopt, ours) == Sign::None);
  CHECK(after(Order{Order::AutoPath, {50, 0, 1}}, ours) == Sign::None);
  CHECK(after(Order{Order::Straight, {100, 0, 0}}, ours) == Sign::None);
  CHECK(after(Order{Order::Straight, {70, 0, 0}}, ours) == Sign::Steering);
  CHECK(after(Order{Order::Keys, {}}, ours) == Sign::Steering);
  CHECK(after(Order{Order::Keys, {}}, {}) == Sign::None);  // not a trip
}

TEST_CASE("active quests: a hunt tours the spawns within hunt_range_m of the first, where one can stand") {
  auto c = Rig::cfg();
  c.mobSpawns[kMob] = {{400, 0, 0}, {600, 0, 0}, {850, 0, 0}, {1000, 0, 0}, {500, 0, 0}};
  c.reachable = [](const features::QuestPoint&, const features::QuestPoint& b) { return b.x != 500; };
  c.standable = [](const features::QuestPoint&, const features::QuestPoint& p) -> std::optional<features::QuestPoint> {
    if (p.x == 850) return std::nullopt;
    return features::QuestPoint{p.x + 3, p.y, p.z};
  };
  Rig r(c);
  r.v.active = std::vector{kill(1, kMob, 0)};
  r.tick();
  REQUIRE(r.eng.hunt());
  CHECK(r.eng.hunt()->stops == std::vector<features::QuestPoint>{{403, 0, 0}, {603, 0, 0}});
  r.run(300);
  CHECK(r.bus.named("quest.hunting").size() == 1);  // the patrol moves, the hunt stays
}

TEST_CASE("active quests: a Task asked for by name is hunted though it was refused before") {
  Rig r(Rig::cfg());
  r.v.active = std::vector{kill(1, kMob, 0), kill(2, kMob, 0)};
  r.eng.restoreSkips(
      {{"2", {{"until", std::numeric_limits<std::int64_t>::max() / 4}, {"refusals", 1}, {"reason", "unreachable"}}}});
  REQUIRE(r.eng.refusedLeftMs(2) > 0);
  r.eng.setOnly({2});
  CHECK(r.eng.refusedLeftMs(2) == 0);
  r.run(30);
  REQUIRE(r.eng.hunt());
  CHECK(r.eng.hunt()->task == 2);
}

TEST_CASE("active quests: a trip worth a teleport is the user's to decide; only the chosen Tasks are done") {
  auto c = Rig::cfg();
  c.teleportRoute = [](const features::QuestPoint& a, const features::QuestPoint& b) -> std::optional<game::TeleportRoute> {
    if (std::hypot(a.x - b.x, a.z - b.z) < 1000) return std::nullopt;
    game::TeleportRoute t;
    t.fee = 700;
    return t;
  };
  Rig r(c);
  r.v.active = std::vector{kill(1, kFarMob, 0), kill(2, kMob, 0)};
  r.eng.setOnly({1});
  r.run(10);
  CHECK(r.eng.phase() == Phase::Idle);
  REQUIRE(r.eng.works().size() == 2);
  CHECK(r.eng.works()[0].reason == "needs_teleport");
  REQUIRE(r.eng.works()[0].teleport);
  CHECK(r.eng.works()[0].teleport->fee == 700);
  CHECK(r.eng.works()[1].reason == "not_selected");
  r.eng.setOnly({});
  r.run(30);
  REQUIRE(r.eng.hunt());
  CHECK(r.eng.hunt()->task == 2);
}
