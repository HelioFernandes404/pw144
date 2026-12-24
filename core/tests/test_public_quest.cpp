// Public quest: what each stage asks of the character, and a fight shared with everybody.
#include "fakes.h"
#include "features/farm.h"
#include "features/quest/public_quest.h"
#include "fixture.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::publicStep;
using What = features::PublicStep::What;
using Phase = features::FarmEngine::Phase;

namespace {
constexpr std::uint32_t kRoot = 20759, kElite = 25873;

// Hunt, pause, hunt, pause, reward.
game::TaskInfo info() {
  game::TaskInfo t;
  t.id = kRoot;
  for (std::uint32_t id = 20760; id <= 20764; ++id) {
    game::SubTask s;
    s.id = id;
    if (id == 20760) s.contributors = {{25868, 80}, {25869, 30}};
    if (id == 20762) s.contributors = {{kElite, 300}};
    t.steps.push_back(s);
  }
  return t;
}

std::vector<game::ActiveQuest> at(std::uint32_t stage, std::vector<game::Contributor> counts = {}) {
  game::ActiveQuest other, root, step;
  other.id = 7395;
  root.id = kRoot;
  step.id = stage;
  step.parent = 1;
  step.contributors = std::move(counts);
  return {other, root, step};
}
}  // namespace

TEST_CASE("public quest: the stage says what to do") {
  auto t = info();
  CHECK(publicStep(kRoot, &t, {}).what == What::Accept);
  auto hunt = publicStep(kRoot, &t, at(20760, {{25868, 80}, {25869, 30}}));
  CHECK(hunt.what == What::Hunt);
  CHECK(hunt.stage == 20760);
  CHECK(hunt.points.at(25868) == 80);
  CHECK(hunt.tids == std::set<std::uint32_t>{25868, 25869});
  CHECK(publicStep(kRoot, &t, at(20761)).what == What::Stay);  // elites come next
  CHECK(publicStep(kRoot, &t, at(20763)).what == What::Return);
  CHECK(publicStep(kRoot, nullptr, at(20763)).what == What::Stay);
}

TEST_CASE("public quest: the list runs ahead of the server: the server's stage is the one to work on") {
  auto t = info();
  game::PublicQuestState server{kRoot, 20762};
  auto s = publicStep(kRoot, &t, at(20763), server);
  CHECK(s.what == What::Hunt);
  CHECK(s.stage == 20762);
  CHECK(s.tids == std::set<std::uint32_t>{kElite});
  server.stage = 0;  // not told yet
  CHECK(publicStep(kRoot, &t, at(20763), server).what == What::Return);
  CHECK(publicStep(kRoot, &t, at(20763), game::PublicQuestState{20777, 20762}).what == What::Return);
}

TEST_CASE("public quest: the hunt starts where most of them spawn, not at the nearest one") {
  auto stops = features::crowdedSpawns({{0, 0, 0}, {300, 0, 0}, {310, 0, 0}, {320, 0, 0}, {345, 0, 0}});
  REQUIRE(stops.size() == 3);
  CHECK(stops.front().x == 300);
  CHECK(stops.back().x == 0);
}

TEST_CASE("public quest: a shared hunt flies to its stop; another walks when a spawn is near") {
  for (bool shared : {false, true}) {
    platform::FakeClock clock;
    observability::RecordingBus bus;
    test::FakeExecutor exec;
    features::NavConfig nc;
    nc.allowFly = true;
    features::Navigator nav{nc, exec, bus, clock};
    features::FarmEngine eng({}, {}, nav, exec, bus, clock);
    eng.setTargets({kElite});
    eng.setGround(90, 0);
    eng.setPatrol({{90, 0}, {200, 0}}, 90);
    eng.setShared(shared);
    eng.setWings(true);
    features::FarmView v;
    v.host = game::HostState{1, 2, {0, 0, 0}};
    v.action = game::ActionState{};
    v.character = game::Character{0x8d4c0, 72, 1000, 0, 7, 5, 7, 41, 0};
    v.vitals = game::Vitals{5550, 5550, 1029, 1029, false, false};
    v.monsters = std::vector<game::Monster>{};
    eng.start(72);
    for (int i = 0; i < 8; ++i) clock.advance(250), eng.tick(v);
    CHECK(nav.flying() == shared);
  }
}

TEST_CASE("public quest: the target with most contribution per HP is taken, unless it is far or taken") {
  for (auto [x, others] : {std::pair{20.0F, 0}, {85.0F, 0}, {20.0F, 3}}) {
    platform::FakeClock clock;
    observability::RecordingBus bus;
    test::FakeExecutor exec;
    features::Navigator nav{{}, exec, bus, clock};
    game::MonsterTemplate dog, bird;
    dog.tid = 25868, dog.level = 60, dog.hp = 30686, dog.exp = 100;
    bird.tid = 25871, bird.level = 71, bird.hp = 41992, bird.exp = 100;
    features::FarmEngine eng({}, {{25868, dog}, {25871, bird}}, nav, exec, bus, clock);
    eng.setTargets({25868, 25871});
    eng.setPatrol({{0, 0}}, 90);
    eng.setShared(true, {{25868, 80}, {25871, 30}});
    features::FarmView v;
    v.host = game::HostState{1, 2, {0, 0, 0}};
    v.action = game::ActionState{};
    v.character = game::Character{0x8d4c0, 72, 1000, 0, 7, 5, 7, 41, 0};
    v.vitals = game::Vitals{5550, 5550, 1029, 1029, false, false};
    v.monsters = std::vector<game::Monster>{{1, 25871, 71, 0, 0, 0, true, {-1, 0, 0}}, {2, 25868, 60, 0, 0, 0, true, {x, 0, 0}}};
    v.players = std::vector<game::OtherPlayer>{};
    for (int i = 0; i < others; ++i) v.players->push_back({static_cast<std::uint32_t>(10 + i), {x, 0, 0}, 2});
    eng.start(72);
    for (int i = 0; i < 4; ++i) clock.advance(250), eng.tick(v);
    auto chosen = bus.named("farm.target_chosen");
    REQUIRE(!chosen.empty());
    CHECK(chosen[0].fields["tid"] == (x < 50 && !others ? 25868 : 25871));
  }
}

TEST_CASE("farm: the bait monster is never fought, not even when it attacks") {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::Navigator nav{{}, exec, bus, clock};
  game::MonsterTemplate bait;
  bait.tid = 4249;
  bait.level = 1;
  bait.hp = 36;
  bait.exp = 1;
  features::FarmEngine eng({}, {{4249, bait}}, nav, exec, bus, clock);
  features::FarmView v;
  v.host = game::HostState{1, 2, {0, 0, 0}};
  v.action = game::ActionState{};
  v.character = game::Character{0x8d4c0, 72, 1000, 0, 7, 5, 7, 41, 0};
  v.vitals = game::Vitals{5550, 5550, 1029, 1029, false, false};
  game::Monster m;
  m.id = 7;
  m.tid = 4249;
  m.level = 1;
  m.selectable = true;
  m.position = {3, 0, 0};
  m.target = 0x8d4c0;
  v.monsters = {m};
  eng.start(72);
  for (int i = 0; i < 20; ++i) clock.advance(250), eng.tick(v);
  CHECK(bus.named("farm.target_chosen").empty());
}

TEST_CASE("public quest: no stage in the list is no order; a step of another Task is not ours") {
  auto t = info();
  auto between = at(20760, {{25868, 80}});
  between.pop_back();
  CHECK(publicStep(kRoot, &t, between).what == What::Unknown);
  auto others = at(7396, {{1, 1}});
  others[2].parent = 0;
  CHECK(publicStep(kRoot, &t, others).what == What::Unknown);
}

TEST_CASE("public quest: a monster another player fights is hit too, only when the hunt is shared") {
  for (bool shared : {false, true}) {
    platform::FakeClock clock;
    observability::RecordingBus bus;
    test::FakeExecutor exec;
    features::Navigator nav{{}, exec, bus, clock};
    features::FarmConfig c;
    c.autoPoints = false;
    game::MonsterTemplate elite;
    elite.tid = kElite;
    elite.level = 75;
    elite.hp = 467737;
    elite.exp = 100;
    features::FarmEngine eng(c, {{kElite, elite}}, nav, exec, bus, clock);
    eng.setTargets({kElite});
    eng.setPatrol({{0, 0}}, 90);
    eng.setShared(shared);
    features::FarmView v;
    v.host = game::HostState{1, 2, {0, 0, 0}};
    v.action = game::ActionState{};
    v.character = game::Character{0x8d4c0, 72, 1000, 0, 7, 5, 7, 41, 0};
    v.vitals = game::Vitals{5550, 5550, 1029, 1029, false, false};
    game::Monster m;
    m.id = 0x80100001;
    m.tid = kElite;
    m.level = 75;
    m.hp = 300000;
    m.maxHp = 467737;
    m.position = {5, 0, 0};
    m.target = 999;  // another player
    m.selectable = true;
    v.monsters = {m};
    v.players = std::vector<game::OtherPlayer>{};
    eng.start(72);
    for (int i = 0; i < 8; ++i) clock.advance(250), eng.tick(v);
    CHECK((eng.phase() == Phase::Fighting) == shared);
    if (!shared) continue;
    v.character->selectedTarget = m.id;
    // A boss outlasts the usual limit of a fight as long as its HP falls.
    for (int i = 0; i < 400; ++i) {
      clock.advance(250);
      (*v.monsters)[0].hp -= 100;
      eng.tick(v);
    }
    CHECK(eng.phase() == Phase::Fighting);
    CHECK(bus.named("farm.target_skipped").empty());
  }
}

TEST_CASE("public quest: contribution, rank and stage as the Client keeps them") {
  test::WorldFixture w;
  w.zero(offsets::globals::public_quest & ~0xfffu, 0x1000);
  std::uint32_t at = offsets::globals::public_quest;
  for (std::int32_t x : {20759, 20762, 20761, 330, 5, 66}) w.mem.put<std::int32_t>(at, x), at += 4;
  auto q = game::readPublicQuest(w.mem);
  REQUIRE(q);
  CHECK(q->root == kRoot);
  CHECK(q->stage == 20762);
  CHECK(q->points == 330);
  CHECK(q->classRank == 5);
  CHECK(q->rank == 66);
}
