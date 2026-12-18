#include <filesystem>
#include <fstream>
#include "fakes.h"
#include "features/questing.h"
#include "game/movemap.h"

#include <cstring>

#include <catch_amalgamated.hpp>

using namespace tcg;

namespace {
game::TaskInfo task(std::uint32_t id, std::uint32_t giver, std::uint32_t deliver, int method, int lmin, int lmax, int monsters) {
  game::TaskInfo t;
  t.id = id;
  t.name = "t" + std::to_string(id);
  t.giverNpc = giver;
  t.deliverNpc = deliver;
  t.method = method;
  t.levelMin = lmin;
  t.levelMax = lmax;
  t.monsterCount = monsters;
  return t;
}

struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::QuestEngine eng;
  features::QuestView v;

  static features::QuestConfig cfg() {
    features::QuestConfig c;
    c.catalog = {task(20126, 24979, 24979, 1, 12, 24, 1), task(20093, 24977, 24977, 1, 10, 19, 2),
                 task(20127, 24978, 24978, 1, 13, 24, 1),   // level too high
                 task(20087, 24964, 24968, 2, 8, 18, 0),    // collect: not handled
                 task(20999, 99999, 99999, 1, 1, 150, 1)};  // giver too far
    c.npcSpawns = {
        {24979, {{100, 0, 0}}}, {24977, {{200, 0, 0}}}, {24978, {{50, 0, 0}}}, {24964, {{10, 0, 0}}}, {99999, {{5000, 0, 0}}}};
    c.mobSpawns = {{25102, {{300, 0, 300}, {400, 0, 0}}}};
    c.settleMs = 0;  // the standing-still wait and the retry have their own test
    c.serviceTries = 1;
    return c;
  }
  explicit Rig(features::QuestConfig c = cfg()) : eng(std::move(c), exec, bus, clock) {
    v.host = game::HostState{1, 2, {0, 0, 0}};
    v.character = game::Character{0x8d4c0, 12, 0, 0, 0, 0, 0, 0, 0};
    v.active = std::vector<game::ActiveQuest>{};
    v.finished = std::set<std::uint32_t>{};
    v.npcs = std::vector<game::ServiceNpc>{{0x8010cd73, 24979, {101, 0, 0}}, {0x8010cd71, 24977, {200, 0, 1}}};
    v.items = std::vector<game::InventoryItem>{};
    eng.start();
  }
  void tick(std::int64_t ms = 250) {
    clock.advance(ms);
    eng.tick(v);
  }
  void arrive(float x, float z) { v.host->position = {x, 0, z}; }
};

game::ActiveQuest killQuest(std::uint32_t id, std::uint32_t npc, int killed, int wanted) {
  game::ActiveQuest q;
  q.id = id;
  q.name = "kill";
  q.deliverNpc = npc;
  q.method = 1;
  q.monsters = {{25102, wanted, killed, 0, 0}};
  return q;
}
}  // namespace

TEST_CASE("quest: accepts the nearest fitting task at its giver, then confirms it from the active list") {
  Rig r;
  r.tick();
  REQUIRE(r.eng.phase() == features::QuestEngine::Phase::Walking);
  auto chosen = r.bus.named("quest.target_chosen");
  REQUIRE(chosen.size() == 1);
  CHECK(chosen[0].fields["task"] == 20126);  // 20093's giver is farther, 20127 too high, 20087 collect
  CHECK(chosen[0].fields["action"] == "accept");
  r.tick();
  CHECK(r.exec.last() == "moveto 100 0");
  r.arrive(99, 0);
  r.tick();
  CHECK(r.exec.last() == "hello " + std::to_string(0x8010cd73));
  r.tick(2000);
  CHECK(r.exec.last() == "accept 20126");
  r.v.active->push_back(killQuest(20126, 24979, 0, 5));
  r.tick();
  CHECK(r.bus.named("quest.accepted").size() == 1);
  CHECK(r.exec.last() == "command Win_NPC IDCANCEL");  // the NPC dialog blocks moving
}

TEST_CASE("quest: an incomplete kill task becomes a hunt on the nearest spawn of its monster") {
  Rig r;
  r.v.active->push_back(killQuest(20126, 24979, 2, 5));
  r.tick();
  REQUIRE(r.eng.phase() == features::QuestEngine::Phase::Hunting);
  auto h = r.eng.hunt();
  REQUIRE(h);
  CHECK(h->task == 20126);
  CHECK(h->tids == std::set<std::uint32_t>{25102});
  CHECK(h->x == 400);  // (400, 0) is nearer than (300, 300)
  CHECK(r.bus.named("quest.hunting").size() == 1);
  r.tick();
  CHECK(r.bus.named("quest.hunting").size() == 1);  // same hunt: no new event
  r.arrive(300, 290);                               // nearer to the other spawn now
  r.tick();
  CHECK(r.eng.hunt()->x == 400);  // the ground stays put
  CHECK(r.bus.named("quest.hunting").size() == 1);
}

TEST_CASE("quest: a complete kill task is delivered at its NPC and confirmed when it leaves the list") {
  Rig r;
  r.v.active->push_back(killQuest(20126, 24979, 5, 5));
  r.tick();
  CHECK_FALSE(r.eng.hunt());
  CHECK(r.bus.named("quest.target_chosen")[0].fields["action"] == "deliver");
  r.arrive(100, 0);
  r.tick();
  r.tick(2000);
  CHECK(r.exec.last() == "return 20126 0");
  r.v.active->clear();
  r.v.finished->insert(20126);
  r.tick();
  CHECK(r.bus.named("quest.delivered").size() == 1);
}

TEST_CASE("quest: drop-item objectives count the inventory; zero means one") {
  auto q = killQuest(20126, 24979, 0, 0);
  q.monsters[0].dropItem = 20675;
  std::vector<game::InventoryItem> none, one{{4, 20675, 1}};
  CHECK_FALSE(features::QuestEngine::complete(q, &none));
  CHECK(features::QuestEngine::complete(q, &one));
  game::ActiveQuest talk;
  talk.method = 3;
  CHECK(features::QuestEngine::complete(talk, nullptr));
}

TEST_CASE("quest: a refused accept is skipped and the next task is tried") {
  Rig r;
  r.tick();
  r.arrive(100, 0);
  r.tick();
  r.tick(2000);
  r.tick(7000);  // no reply
  REQUIRE(r.bus.named("quest.refused").size() == 1);
  CHECK(r.bus.named("quest.refused")[0].fields["reason"] == "accept_refused");
  r.tick();
  CHECK(r.bus.named("quest.target_chosen").back().fields["task"] == 20093);
}

TEST_CASE("quest: NPC missing at its spot and walking timeout are refusals") {
  Rig r;
  r.v.npcs->clear();
  r.tick();
  r.arrive(100, 0);
  r.tick();
  CHECK(r.bus.named("quest.refused")[0].fields["reason"] == "npc_not_found");
  r.tick();  // 20093 now; never arrives
  r.tick(5 * 60'000);
  CHECK(r.bus.named("quest.refused")[1].fields["reason"] == "unreachable");
}

TEST_CASE("quest: no progress toward the NPC for stuckMs is a long refusal") {
  Rig r;
  r.tick();
  REQUIRE(r.eng.phase() == features::QuestEngine::Phase::Walking);
  r.arrive(20, 0);  // some progress
  r.tick(10'000);
  r.tick(25'000);
  CHECK(r.bus.named("quest.refused").empty());
  r.tick(10'000);  // 35 s without 3 m more
  REQUIRE(r.bus.named("quest.refused").size() == 1);
  CHECK(r.bus.named("quest.refused")[0].fields["reason"] == "stuck");
  r.tick();
  r.tick(60 * 60'000);  // an hour later 20126 is still skipped
  CHECK(r.bus.named("quest.target_chosen").back().fields["task"] != 20126);
}

TEST_CASE("quest: a hunt without progress for huntStallMs is dropped for a while") {
  Rig r;
  r.v.active->push_back(killQuest(20126, 24979, 0, 1));
  r.tick();
  REQUIRE(r.eng.hunt());
  r.arrive(static_cast<float>(r.eng.hunt()->x), static_cast<float>(r.eng.hunt()->z));  // the wait counts from here
  r.tick();
  r.tick(9 * 60'000);
  r.v.active->back().monsters[0].killed = 0;
  r.tick();
  CHECK(r.eng.hunt());
  r.tick(2 * 60'000);
  CHECK_FALSE(r.eng.hunt());
  REQUIRE(r.bus.named("quest.refused").size() == 1);
  CHECK(r.bus.named("quest.refused")[0].fields["reason"] == "hunt_stalled");
}

TEST_CASE("quest: skips survive a restart through skips()/restoreSkips()") {
  Rig r;
  r.v.npcs->clear();
  r.tick();
  r.arrive(100, 0);
  r.tick();  // npc_not_found: 20126 skipped
  auto saved = r.eng.skips();
  REQUIRE(saved.contains("20126"));
  CHECK(saved["20126"]["refusals"] == 1);
  Rig r2;
  r2.eng.restoreSkips(saved);
  r2.tick();
  CHECK(r2.bus.named("quest.target_chosen")[0].fields["task"] == 20093);
}

TEST_CASE("quest: givers and spawns the character cannot walk to are ignored") {
  auto c = Rig::cfg();
  c.reachable = [](const features::QuestPoint&, const features::QuestPoint& b) { return b.x != 100; };  // 24979 off-island
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::QuestEngine eng(c, exec, bus, clock);
  features::QuestView v;
  v.host = game::HostState{1, 2, {0, 0, 0}};
  v.character = game::Character{0x8d4c0, 12, 0, 0, 0, 0, 0, 0, 0};
  v.active = std::vector<game::ActiveQuest>{};
  v.finished = std::set<std::uint32_t>{};
  eng.start();
  eng.tick(v);
  CHECK(bus.named("quest.target_chosen")[0].fields["task"] == 20093);
}

TEST_CASE("movemap: islands are labelled from the bit grid, LSB first, row 0 south") {
  // 16 x 3 cells: row 0 = cells 0-2 and 5-7 walkable (two islands), row 1 = cell 2 links nothing new.
  std::vector<std::byte> f(28 + 2 * 3, std::byte{0});
  auto put = [&](std::size_t off, std::uint32_t v) { std::memcpy(f.data() + off, &v, 4); };
  put(0, 1);
  put(8, 2);                      // row bytes
  put(12, 3);                     // rows
  put(16, 16);                    // width
  f[28] = std::byte{0b11100111};  // row 0: cells 0,1,2,5,6,7
  f[30] = std::byte{0b00000100};  // row 1: cell 2
  auto m = game::parseMoveRegion(f, 100, -10);
  REQUIRE(m);
  // zTop -10, 3 rows: row 0 (south) spans z -13..-12, row 1 -12..-11, row 2 -11..-10.
  auto a = m->islandAt(100.5f, -12.5f, 0), b = m->islandAt(106.5f, -12.5f, 0);
  CHECK(a != 0);
  CHECK(b != 0);
  CHECK(a != b);
  CHECK(m->islandAt(102.5f, -11.5f, 0) == a);  // row 1, cell 2 joins island a
  CHECK(m->islandAt(100.5f, -10.5f, 0) == 0);  // row 2 (north) is all blocked
  CHECK(m->islandAt(103.5f, -12.5f, 1) == a);  // snaps to the nearest walkable cell
}

TEST_CASE("quest: a hunted task the server finishes by itself counts as delivered") {
  Rig r;
  r.v.active->push_back(killQuest(20126, 24979, 0, 5));
  r.tick();
  REQUIRE(r.eng.hunt());
  r.v.active->clear();
  r.v.finished->insert(20126);
  r.tick();
  CHECK(r.bus.named("quest.delivered").size() == 1);
  CHECK_FALSE(r.eng.hunt());
}

TEST_CASE("quest: tasks with untranslated or N/A names are never accepted") {
  auto c = Rig::cfg();
  c.catalog.insert(c.catalog.begin(), task(27917, 24964, 24964, 3, 1, 150, 0));
  c.catalog.front().name = "\xe7\xa9\xbf\xe4\xba\x91";  // 穿云
  c.catalog.insert(c.catalog.begin(), task(24416, 24964, 24964, 3, 1, 150, 0));
  c.catalog.front().name = "N/A^ff0000x";
  c.methods = {1, 3};
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::QuestEngine eng(c, exec, bus, clock);
  features::QuestView v;
  v.host = game::HostState{1, 2, {0, 0, 0}};
  v.character = game::Character{0x8d4c0, 12, 0, 0, 0, 0, 0, 0, 0};
  v.active = std::vector<game::ActiveQuest>{};
  v.finished = std::set<std::uint32_t>{};
  eng.start();
  eng.tick(v);
  CHECK(bus.named("quest.target_chosen")[0].fields["task"] == 20126);  // not the nearer 24964 ones
}

TEST_CASE("quest: a stuck walk to deliver a finished task is retried within minutes") {
  Rig r;
  r.v.active->push_back(killQuest(20126, 24979, 5, 5));
  r.tick();
  REQUIRE(r.eng.phase() == features::QuestEngine::Phase::Walking);
  r.tick(35'000);  // no progress
  REQUIRE(r.bus.named("quest.refused").size() == 1);
  r.tick(4 * 60'000);
  CHECK(r.bus.named("quest.target_chosen").size() == 2);  // back on it
  CHECK(r.bus.named("quest.target_chosen").back().fields["action"] == "deliver");
}

TEST_CASE("quest: walks on to the NPC's real position when it stands away from its coord_data spot") {
  Rig r;
  (*r.v.npcs)[0].position = {110, 0, 0};  // 24979 is 10 m from its spot (100, 0)
  r.tick();
  r.arrive(100, 0);
  r.tick(4000);
  CHECK(r.exec.last() == "moveto 110 0");
  r.arrive(108, 0);
  r.tick();
  CHECK(r.exec.last() == "hello " + std::to_string(0x8010cd73));
}

TEST_CASE("movemap: the route walks around a wall") {
  // 8 x 5 cells, row 0 south. A wall at column 4 in rows 0..3; row 4 (north) is open.
  std::vector<std::byte> f(28 + 1 * 5, std::byte{0});
  auto put = [&](std::size_t off, std::uint32_t v) { std::memcpy(f.data() + off, &v, 4); };
  put(0, 1);
  put(8, 1);  // row bytes
  put(12, 5);
  put(16, 8);
  for (int r = 0; r < 4; ++r) f[28 + r] = std::byte{0b11101111};
  f[28 + 4] = std::byte{0xff};
  auto m = game::parseMoveRegion(f, 0, 0);  // x 0..8, z -5..0
  REQUIRE(m);
  auto path = m->route(0.5f, -4.5f, 7.5f, -4.5f, 0, 1);  // row 0, west to east
  REQUIRE(!path.empty());
  bool north = false;
  for (auto [x, z] : path) north |= z > -1.0f;  // went through row 4
  CHECK(north);
  CHECK(path.back().first == 7.5f);
  CHECK(path.back().second == -4.5f);
  // A hazard on the only gap (row 4, column 4) closes the way.
  CHECK(m->route(0.5f, -4.5f, 7.5f, -4.5f, 0, 1, {{4.5f, -0.5f, 0.8f}}).empty());
}

TEST_CASE("quest kind filters: timed, party, boss, high elite and no-exp tasks are left out") {
  auto c = Rig::cfg();
  c.monsterRank = {{1, game::MonsterRank::Boss}, {2, game::MonsterRank::Elite}, {3, game::MonsterRank::Elite}};
  c.monsterLevel = {{1, 12}, {2, 15}, {3, 14}, {77, 32}};
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::QuestEngine eng(c, exec, bus, clock);
  game::TaskInfo t;
  t.method = 1;
  t.monsterCount = 1;
  CHECK(eng.kindFilter(t, 12).empty());
  t.timeLimitS = 900;
  CHECK(eng.kindFilter(t, 12) == "timed");
  t.timeLimitS = 0;
  t.teamMembers = 3;
  CHECK(eng.kindFilter(t, 12) == "party");
  t.teamMembers = 0;
  t.monsterTids = {1};
  CHECK(eng.kindFilter(t, 12) == "boss");
  t.monsterTids = {2};
  CHECK(eng.kindFilter(t, 12) == "elite");  // 15 > 12 + 2
  t.monsterTids = {3};
  CHECK(eng.kindFilter(t, 12).empty());  // 14: within +2
  t.monsterTids.clear();
  eng.setFactsLoaded();
  CHECK(eng.kindFilter(t, 12) == "no_exp");
  t.exp = 600;
  CHECK(eng.kindFilter(t, 12).empty());
  t.monsterTids = {77};  // a normal monster, 20 levels up
  CHECK(eng.kindFilter(t, 12) == "monster_level");
}

TEST_CASE("quest planner order: accepts the planner's first eligible task instead of the nearest") {
  Rig r;
  r.eng.setPlan({20999, 20093, 20126});  // 20999: giver too far, passed over
  r.tick();
  REQUIRE(r.bus.named("quest.target_chosen").size() == 1);
  CHECK(r.bus.named("quest.target_chosen")[0].fields["task"] == 20093);
  auto ids = r.eng.candidates(r.v);
  REQUIRE(ids.size() == 2);
  CHECK(ids[0]->id == 20126);  // nearest giver first
}

TEST_CASE("quest planner: an empty plan accepts nothing; a pending plan waits; no plan takes the nearest") {
  Rig r;
  r.eng.planRequested();
  r.tick();
  CHECK(r.bus.named("quest.target_chosen").empty());  // waiting for the planner
  r.eng.setPlan({});
  r.tick();
  CHECK(r.bus.named("quest.target_chosen").empty());
  REQUIRE_FALSE(r.bus.named("quest.idle").empty());
  CHECK(r.bus.named("quest.idle").back().fields["reason"] == "the planner chose none of the tasks");
  r.eng.clearPlan();
  r.tick();
  REQUIRE(r.bus.named("quest.target_chosen").size() == 1);
  CHECK(r.bus.named("quest.target_chosen")[0].fields["task"] == 20126);
}

TEST_CASE("quest: talks to the NPC only once standing still, and once more after silence") {
  auto c = Rig::cfg();
  c.settleMs = 1000;
  c.serviceTries = 2;
  Rig r(c);
  auto hellos = [&] {
    return std::count_if(r.exec.log.begin(), r.exec.log.end(), [](const std::string& l) { return l.starts_with("hello"); });
  };
  r.tick();
  for (int i = 0; i < 8; ++i) {  // in range, still walking
    r.arrive(99.0F + 0.3F * static_cast<float>(i), 0);
    r.tick();
  }
  CHECK(hellos() == 0);
  for (int i = 0; i < 5; ++i) r.tick();
  CHECK(hellos() == 1);
  for (int i = 0; i < 200 && r.bus.named("quest.refused").empty(); ++i) r.tick();
  CHECK(hellos() == 2);
  CHECK(r.bus.named("quest.refused").size() == 1);
}

TEST_CASE("quest: without a plan the task with the most exp wins over the nearest") {
  auto c = Rig::cfg();
  c.catalog[0].exp = 600;    // 20126, 100 m away
  c.catalog[1].exp = 15000;  // 20093, 200 m away
  Rig r(c);
  r.tick();
  REQUIRE(r.bus.named("quest.target_chosen").size() == 1);
  CHECK(r.bus.named("quest.target_chosen")[0].fields["task"] == 20093);
}

TEST_CASE("quest: another island only when nothing is left here; a paying hunt waits for its rare monster") {
  auto c = Rig::cfg();
  c.catalog[0].exp = 600;
  c.catalog[1].exp = 15000;  // 20093, 200 m away, across the water
  c.reachable = [](const features::QuestPoint&, const features::QuestPoint& b) { return b.x < 150; };
  int asked = 0;
  c.crossable = [&](const features::QuestPoint&, const features::QuestPoint&) { return ++asked, true; };
  Rig r(c);
  r.tick();
  REQUIRE(r.bus.named("quest.target_chosen").size() == 1);
  CHECK(r.bus.named("quest.target_chosen")[0].fields["task"] == 20126);  // local first
  CHECK(asked == 0);

  Rig s(c);
  s.v.finished->insert(20126);
  s.tick();
  REQUIRE(s.bus.named("quest.target_chosen").size() == 1);
  CHECK(s.bus.named("quest.target_chosen")[0].fields["task"] == 20093);

  Rig h(c);  // hunting across the water: the trip does not count as waiting, then 45 min (cap), not 10
  h.v.finished->insert(20126);
  h.v.active->push_back(killQuest(20093, 24977, 0, 1));
  h.tick();
  REQUIRE(h.eng.hunt());
  for (int i = 0; i < 12; ++i) h.tick(60'000);
  CHECK(h.bus.named("quest.refused").empty());
  h.arrive(static_cast<float>(h.eng.hunt()->x), static_cast<float>(h.eng.hunt()->z));
  for (int i = 0; i < 44; ++i) h.tick(60'000);
  CHECK(h.bus.named("quest.refused").empty());
  for (int i = 0; i < 3; ++i) h.tick(60'000);
  CHECK(h.bus.named("quest.refused").size() == 1);
}

TEST_CASE("movemap: land() reads rows south first and leaves ledges out") {
  auto dir = std::filesystem::temp_directory_path() / "tcg-movemap-land";
  std::filesystem::create_directories(dir);
  // 128 x 1024 cells of region r0-c0 (x from -4096, z down from 5632): the south 100 rows are an
  // island, a 4 x 4 patch in the north is a ledge.
  constexpr std::size_t kRows = 1024, kBytes = 128;
  std::vector<std::byte> f(28 + kBytes * kRows, std::byte{0});
  auto put = [&](std::size_t off, std::uint32_t v) { std::memcpy(f.data() + off, &v, 4); };
  put(0, 1);
  put(8, kBytes);
  put(12, kRows);
  put(16, kBytes * 8);
  for (std::size_t r = 0; r < 100; ++r)
    for (std::size_t b = 0; b < kBytes; ++b) f[28 + r * kBytes + b] = std::byte{0xFF};
  for (std::size_t r = 1000; r < 1004; ++r) f[28 + r * kBytes] = std::byte{0x0F};
  std::ofstream(dir / "r0_0-c0_0-l0.prmap", std::ios::binary)
      .write(reinterpret_cast<const char*>(f.data()), static_cast<std::streamsize>(f.size()));
  game::MoveMap m(dir);
  float south = 5632 - 1024 + 50, ledge = 5632 - 1024 + 1002;
  CHECK(m.land(-4000, south) == true);
  CHECK(m.islandSize(-4000, south) == 100 * 1024);
  CHECK(m.land(-4000, 5632 - 50) == false);  // its mirror image
  CHECK(m.walkable(-4094, ledge) == true);
  CHECK(m.land(-4094, ledge) == false);
  std::filesystem::remove_all(dir);
}

TEST_CASE("quest: across the water a paying hunt comes before a return without exp") {
  auto c = Rig::cfg();
  c.catalog[0].exp = 0;
  c.catalog[1].exp = 15000;
  c.reachable = [](const features::QuestPoint&, const features::QuestPoint&) { return false; };
  c.crossable = [](const features::QuestPoint&, const features::QuestPoint&) { return true; };
  Rig r(c);
  r.v.active->push_back(killQuest(20126, 24979, 1, 1));  // done, worth nothing
  r.v.active->push_back(killQuest(20093, 24977, 0, 1));
  r.tick();
  REQUIRE(r.eng.hunt());
  CHECK(r.eng.hunt()->task == 20093);
}

TEST_CASE("quest: a task with several monsters hunts only what is missing, at that monster's spawns") {
  auto c = Rig::cfg();
  c.mobSpawns[1] = {{10, 0, 0}};
  c.mobSpawns[2] = {{300, 0, 0}, {500, 0, 0}};
  c.mobSpawns[3] = {{0, 0, 200}};
  Rig r(c);
  auto q = killQuest(20126, 24979, 0, 0);
  q.monsters = {{1, 4, 0, 0, 0}, {2, 9, 0, 0, 0}, {3, 1, 0, 0, 0}};
  r.v.active->push_back(q);
  r.tick();
  REQUIRE(r.eng.hunt());
  CHECK(r.eng.hunt()->tids == std::set<std::uint32_t>{1, 2, 3});
  CHECK(r.eng.hunt()->x == 10);
  r.v.active->back().monsters[0].killed = 4;
  r.tick();
  CHECK(r.eng.hunt()->tids == std::set<std::uint32_t>{2, 3});
  CHECK(r.eng.hunt()->z == 200);  // the nearest of what is left
  r.v.active->back().monsters[2].killed = 1;
  r.tick();
  CHECK(r.eng.hunt()->tids == std::set<std::uint32_t>{2});
  CHECK(r.eng.hunt()->x == 300);
  // Nothing spawns there: the next spawn of the same monster, then back.
  r.arrive(300, 0);
  r.tick();
  r.tick(3 * 60'000);
  CHECK(r.eng.hunt()->x == 500);
  r.arrive(500, 0);
  r.tick();
  r.tick(3 * 60'000);
  CHECK(r.eng.hunt()->x == 300);
  r.v.active->back().monsters[1].killed = 9;
  r.tick();
  CHECK_FALSE(r.eng.hunt());
  CHECK(r.bus.named("quest.target_chosen").back().fields["action"] == "deliver");
}
