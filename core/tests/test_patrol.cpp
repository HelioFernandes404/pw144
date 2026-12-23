// Auto Farm's patrol: the loop over the spawns of a quest's monsters.
#include "fakes.h"
#include "features/farm.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::Patrol;
using Phase = features::FarmEngine::Phase;
using Stops = std::vector<Patrol::Stop>;

namespace {
constexpr std::uint32_t kMob = 1236, kWolf = 1237;

Stops tour(Patrol& p, platform::Vec3 here, int n) {
  Stops out;
  for (int i = 0; i < n; ++i) {
    auto s = p.next(here);
    if (!s) break;
    out.push_back(*s);
    here = {static_cast<float>(s->x), 0, static_cast<float>(s->z)};
  }
  return out;
}

struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  static features::NavConfig navCfg() {
    features::NavConfig c;
    c.allowFly = true;
    return c;
  }
  features::Navigator nav{navCfg(), exec, bus, clock};
  features::FarmEngine eng;
  features::FarmView v;

  static features::FarmConfig cfg() {
    features::FarmConfig c;
    c.radiusM = 60;
    c.autoPoints = false;
    return c;
  }
  static std::unordered_map<std::uint32_t, game::MonsterTemplate> templates() {
    game::MonsterTemplate t;
    t.tid = kMob;
    t.level = 13;
    t.hp = 900;
    t.exp = 64;
    auto wolf = t;
    wolf.tid = kWolf;
    wolf.aggressive = true;
    return {{kMob, t}, {kWolf, wolf}};
  }
  explicit Rig(const Stops& stops, double rangeM = 500) : eng(cfg(), templates(), nav, exec, bus, clock) {
    v.host = game::HostState{1, 2, {0, 0, 0}};
    v.action = game::ActionState{};
    v.character = game::Character{0x8d4c0, 12, 1000, 0, 7, 5, 7, 41, 0};
    v.vitals = game::Vitals{270, 270, 204, 204, false, false};
    v.monsters = std::vector<game::Monster>{};
    eng.setTargets({kMob});
    eng.setGround(0, 0);
    eng.setPatrol(stops, rangeM);
    eng.start(12);
  }
  void run(int seconds) {
    for (int i = 0; i < seconds * 4; ++i) {
      clock.advance(250);
      eng.tick(v);
    }
  }
  void mob(float x, float z) { v.monsters = std::vector<game::Monster>{{7, kMob, 13, 0, 0, 0, true, {x, 0, z}}}; }
  auto stops() const { return bus.named("farm.patrol_stop"); }
};
}  // namespace

TEST_CASE("patrol: every stop once, nearest first, before any is visited again") {
  Patrol p;
  p.set({{0, 0}, {100, 0}, {250, 0}, {-120, 0}}, {kMob});
  auto t = tour(p, {0, 0, 0}, 7);
  CHECK(t == Stops{{100, 0}, {250, 0}, {-120, 0}, {0, 0}, {100, 0}, {250, 0}, {-120, 0}});
  Patrol one;
  one.set({{5, 5}}, {kMob});
  CHECK_FALSE(one.next({5, 0, 5}));
}

TEST_CASE("patrol: a stop is reached within 18 m, passed by, or when no way leads closer") {
  Patrol p;
  p.set({{0, 0}, {100, 0}, {200, 0}}, {kMob});
  CHECK(p.next({0, 0, 0}) == Patrol::Stop{100, 0});
  CHECK_FALSE(p.reached({60, 0, 0}, {100, 0}, 0));
  CHECK(p.reached({83, 0, 0}, {100, 0}, 1000));
  CHECK(p.next({83, 0, 0}) == Patrol::Stop{200, 0});
  CHECK_FALSE(p.reached({175, 0, 0}, {200, 0}, 2000));  // 25 m short
  CHECK_FALSE(p.reached({175, 0, 0}, {200, 0}, 5000));
  CHECK(p.reached({175, 0, 0}, {200, 0}, 6000));
  CHECK_FALSE(p.reached({0, 0, 0}, {200, 0}, 90'000));  // standing still far away is not arriving
}

TEST_CASE("patrol: where the monsters really were replaces the spawn next to it, for the session") {
  Patrol p;
  p.set({{0, 0}, {100, 0}}, {kMob});
  p.saw(kMob, {110, 5});
  p.saw(kMob, {112, 5});  // the same place
  p.saw(kMob, {50, 200});
  CHECK(p.stops() == Stops{{0, 0}, {110, 5}, {50, 200}});
  p.set({{0, 0}, {100, 0}}, {kMob});
  CHECK(p.stops() == Stops{{0, 0}, {110, 5}});
  p.set({{0, 0}, {100, 0}}, {999});
  CHECK(p.stops() == Stops{{0, 0}, {100, 0}});
}

TEST_CASE("patrol: nothing in sight: on to the next spawn, without waiting for a respawn") {
  Rig r({{0, 0}, {150, 0}, {300, 0}});
  r.run(2);
  REQUIRE(r.stops().size() == 1);
  CHECK(r.stops()[0].fields["x"] == 150);
  CHECK(r.eng.phase() == Phase::Returning);
  r.v.host->position = {135, 0, 0};
  r.run(2);
  REQUIRE(r.stops().size() == 2);
  CHECK(r.stops()[1].fields["x"] == 300);
}

TEST_CASE("patrol: a target that appears mid-walk, ahead or behind, is fought at once") {
  for (float x : {230.0F, 175.0F}) {
    Rig r({{0, 0}, {400, 0}});
    r.run(2);
    r.v.host->position = {200, 0, 0};
    r.run(1);
    REQUIRE(r.eng.phase() == Phase::Returning);
    r.mob(x, 10);  // far from both spawns
    r.run(1);
    CHECK(r.eng.phase() == Phase::Fighting);
    CHECK_FALSE(r.nav.active());
  }
}

TEST_CASE("patrol: a far target is walked to; when it vanishes the patrol goes on") {
  Rig r({{0, 0}, {400, 0}});
  r.run(2);
  r.v.host->position = {200, 0, 0};
  r.mob(50, 0);  // 150 m behind
  r.run(1);
  CHECK(r.eng.phase() == Phase::Returning);
  CHECK(r.nav.destination().x == 50);
  r.v.host->position = {85, 0, 0};
  r.run(1);
  CHECK(r.eng.phase() == Phase::Fighting);

  Rig gone({{0, 0}, {400, 0}});
  gone.run(2);
  gone.v.host->position = {200, 0, 0};
  gone.mob(50, 0);
  gone.run(1);
  gone.v.monsters->clear();
  gone.run(1);
  CHECK(gone.eng.phase() == Phase::Returning);
  CHECK(gone.nav.destination().x == 400);
}

TEST_CASE("patrol: nearest first; another player's fight and what is out of range are left") {
  Rig r({{0, 0}, {400, 0}}, 100);
  r.v.monsters = std::vector<game::Monster>{{1, kMob, 13, 0, 0, 0, true, {30, 0, 0}},
                                            {2, kMob, 13, 0, 0, 0, true, {20, 0, 0}},
                                            {3, kMob, 13, 0, 0, 0x70fb0, true, {5, 0, 0}},
                                            {4, 999, 13, 0, 0, 0, true, {3, 0, 0}}};
  r.run(1);
  REQUIRE(r.bus.named("farm.target_chosen").size() == 1);
  CHECK(r.bus.named("farm.target_chosen")[0].fields["id"] == 2);
  Rig far({{0, 0}, {400, 0}}, 100);
  far.mob(0, 150);
  far.run(2);
  CHECK(far.nav.destination().x == 400);
}

TEST_CASE("patrol: without one the farm waits at its ground") {
  Rig still({});
  still.run(60);
  CHECK(still.stops().empty());
  CHECK(still.exec.count("moveto") == 0);
}

TEST_CASE("patrol: below 50% HP it walks on without fighting; it stands to rest only when it must") {
  Rig r({{0, 0}, {150, 0}});
  r.v.vitals->hp = 130;  // 48%
  r.mob(20, 0);
  r.run(3);
  CHECK(r.exec.count("select") == 0);
  CHECK(r.eng.phase() == Phase::Returning);
  r.v.vitals->hp = 135;
  r.run(1);
  CHECK(r.eng.phase() == Phase::Fighting);

  Rig low({{0, 0}, {150, 0}});
  low.v.vitals->hp = 80;  // the farm's own limit
  low.run(1);
  CHECK(low.eng.phase() == Phase::Resting);

  Rig danger({{0, 0}, {150, 0}});
  danger.v.vitals->hp = 130;
  danger.v.monsters = std::vector<game::Monster>{{9, kWolf, 13, 0, 0, 0, true, {50, 0, 0}}};
  danger.run(1);
  CHECK(danger.eng.phase() == Phase::Resting);

  Rig alone({{0, 0}});  // nowhere to walk
  alone.v.vitals->hp = 130;
  alone.run(1);
  CHECK(alone.eng.phase() == Phase::Resting);
}

TEST_CASE("patrol: with wings a hunt far away starts with a flight; between its stops it walks") {
  Rig r({{900, 0}, {960, 0}});
  r.eng.setGround(900, 0);
  r.eng.setPatrol({{900, 0}, {960, 0}}, 500);
  r.eng.setWings(true);
  r.run(2);
  CHECK(r.exec.count("takeoff") == 1);
  Rig near({{100, 0}, {400, 0}});
  near.eng.setGround(100, 0);
  near.eng.setPatrol({{100, 0}, {400, 0}}, 500);
  near.eng.setWings(true);
  near.run(2);
  CHECK(near.exec.count("takeoff") == 0);
}

TEST_CASE("patrol: a rock on the straight way to the target: round it by the Navigator, once") {
  Rig r({{0, 0}, {400, 0}});
  r.mob(20, 0);
  r.run(1);
  REQUIRE(r.exec.count("select") == 1);
  r.v.character->selectedTarget = 7;
  r.run(3);
  CHECK(r.bus.named("nav.started").empty());  // may still be on its way
  r.run(2);
  REQUIRE(r.bus.named("nav.started").size() == 1);
  CHECK(r.bus.named("nav.started")[0].fields["x"] == 20);
  CHECK(r.bus.named("farm.target_skipped").empty());
  r.v.host->position = {12, 0, 9};  // on the way round, in sight of it: not straight at it again
  r.run(1);
  CHECK(r.eng.phase() == Phase::Returning);
  r.v.host->position = {17, 0, 0};
  r.run(1);
  CHECK(r.eng.phase() == Phase::Fighting);
}
