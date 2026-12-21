#include "fakes.h"
#include "features/gathering.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::GatheringEngine;
using Phase = GatheringEngine::Phase;

namespace {

struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::RouteConfig cfg;
  std::unique_ptr<GatheringEngine> engine;
  game::HostState host{1, 2, {0, 0, 0}};
  game::ActionState action;
  std::vector<game::Mine> mines;
  std::optional<std::vector<features::MapCandidate>> map;  // nullopt = patrol fallback
  std::optional<game::Motion> motion;
  std::optional<int> hp;

  Rig() {
    cfg.waypoints = {{0, 0, 0}, {100, 0, 0}, {100, 0, 100}};
    cfg.radiusM = 30;
    cfg.categories = {game::MineCategory::Metal, game::MineCategory::Wood};
    engine = std::make_unique<GatheringEngine>(cfg, exec, bus, clock);
  }
  void mine(std::uint32_t id, std::uint32_t tid, float x, float z) { mines.push_back({id, tid, {x, 0, z}, game::findMine(tid)}); }
  void remove(std::uint32_t id) {
    std::erase_if(mines, [&](auto& m) { return m.id == id; });
  }
  void at(float x, float z) { host.position = {x, 0, z}; }
  void entry(int x, int z, std::uint32_t tid, std::int64_t remainingMs = 0) {
    if (!map) map.emplace();
    map->push_back({x, z, tid, game::findMine(tid), remainingMs});
  }
  void areaMode() {
    cfg.area = {{-200, -200}, {200, -200}, {200, 200}, {-200, 200}};
    engine = std::make_unique<GatheringEngine>(cfg, exec, bus, clock);
    map.emplace();
  }
  void tick(std::int64_t ms = 250) {
    clock.advance(ms);
    engine->tick({host, action, mines, map, motion, hp});
  }
};

}  // namespace

TEST_CASE("patrol fallback walks the waypoints in a loop") {
  Rig r;
  r.engine->start();
  CHECK(r.bus.named("route.session_started").size() == 1);
  r.host.position.y = 57;
  r.tick();  // at waypoint 0 -> reached, heads to 1
  CHECK(r.exec.last() == "moveto 100 0");
  CHECK(r.exec.lastY == 57.0f);  // waypoints use the character's height
  r.at(99, 0);
  r.tick();
  CHECK(r.exec.last() == "moveto 100 100");
  r.at(100, 99);
  r.tick();
  CHECK(r.exec.last() == "moveto 0 0");
  CHECK(r.bus.named("route.fallback").size() == 1);
  CHECK(r.engine->phase() == Phase::Patrolling);
}

TEST_CASE("detours to a Mine, gathers, succeeds on vanish next to it") {
  Rig r;
  r.at(50, 0);
  r.mine(7, 3079, 60, 5);  // metal, 11 m away
  r.engine->start();
  r.tick();
  REQUIRE(r.engine->phase() == Phase::Approaching);
  CHECK(r.bus.named("gathering.started").size() == 1);
  r.tick();
  CHECK(r.exec.last() == "moveto 60 5");
  r.at(59, 4);  // within 2.5 m
  r.tick();
  CHECK(r.exec.last() == "gather 7");
  CHECK(r.engine->phase() == Phase::Gathering);
  r.action.kind = game::ActionKind::Gathering;
  r.tick(1000);
  r.action.kind = game::ActionKind::Idle;
  r.remove(7);
  r.tick();
  CHECK(r.bus.named("gathering.gathered").size() == 1);
  CHECK(r.engine->gathered() == 1);
  CHECK(r.engine->phase() == Phase::Patrolling);
}

TEST_CASE("ignores Mines outside the radius or of excluded categories") {
  Rig r;
  r.at(0, 0);
  r.mine(1, 3079, 40, 0);  // 40 m > 30
  r.mine(2, 4370, 5, 0);   // category Other
  r.engine->start();
  r.tick();
  CHECK(r.bus.named("gathering.started").empty());
}

TEST_CASE("a Mine taken by someone else is not a failure against it") {
  Rig r;
  r.at(0, 0);
  r.mine(3, 3074, 10, 0);
  r.engine->start();
  r.tick();
  r.remove(3);
  r.tick();
  auto f = r.bus.named("gathering.failed");
  REQUIRE(f.size() == 1);
  CHECK(f[0].fields["reason"] == "vanished_before_gather");
  CHECK(f[0].fields["failures"] == 0);
  CHECK(r.engine->failed() == 0);
}

TEST_CASE("never gathering, never closer -> re-ordered, then failure; two failures skip the Mine") {
  Rig r;
  r.at(0, 0);
  r.mine(4, 3074, 1, 0);
  r.engine->start();
  for (int round = 0; round < 2; ++round) {
    r.tick();                                  // pick
    r.tick();                                  // in range -> gather
    for (int i = 0; i < 6; ++i) r.tick(6000);  // stalled: re-ordered up to gatherMaxSends, then fail
  }
  auto f = r.bus.named("gathering.failed");
  REQUIRE(f.size() == 2);
  CHECK(f[1].fields["reason"] == "no_gather_action");
  CHECK(f[1].fields["failures"] == 2);
  r.tick();
  CHECK(r.bus.named("gathering.started").size() == 2);  // skipped now
}

TEST_CASE("pausing stops commands; resuming re-approaches the target") {
  Rig r;
  r.at(0, 0);
  r.mine(5, 3074, 10, 0);
  r.engine->start();
  r.tick();
  r.engine->setPaused(true);
  auto before = r.exec.log.size();
  r.tick(60000);
  CHECK(r.exec.log.size() == before);
  r.engine->setPaused(false);
  r.tick();
  CHECK(r.engine->phase() == Phase::Approaching);
  CHECK(r.exec.last() == "moveto 10 0");
}

TEST_CASE("stuck on a waypoint -> skipped") {
  Rig r;
  r.at(50, 50);
  r.engine->start();
  r.tick();
  for (int i = 0; i < 130; ++i) r.tick();
  CHECK(r.bus.named("route.waypoint_skipped").size() == 1);
}

// ---------------------------------------------------------------- Route Area mode

TEST_CASE("area mode: plans from the map list, matches the object, gathers, observes the respawn") {
  Rig r;
  r.areaMode();
  r.entry(50, 0, 3079);          // available, metal
  r.entry(-150, 0, 3074, 5000);  // respawning
  r.engine->start();
  r.tick();
  REQUIRE(r.engine->phase() == Phase::Traveling);
  auto chosen = r.bus.named("route.target_chosen");
  REQUIRE(chosen.size() == 1);
  CHECK(chosen[0].fields["tid"] == 3079);
  r.tick();
  CHECK(r.exec.last() == "moveto 50 0");
  r.at(-60, 0);
  r.mine(9, 3079, 51, 1);  // the object is visible from far away: keep traveling
  r.tick();
  CHECK(r.engine->phase() == Phase::Traveling);
  r.at(40, 0);
  r.tick();
  CHECK(r.engine->phase() == Phase::Approaching);
  r.at(50, 1);
  r.tick();
  CHECK(r.exec.last() == "gather 9");
  r.action.kind = game::ActionKind::Gathering;
  r.tick(1000);
  r.remove(9);
  r.tick();
  CHECK(r.engine->gathered() == 1);
  // Next list: the gathered entry now carries a respawn deadline.
  r.map->at(0).remainingMs = 299'750;
  r.tick();
  auto seen = r.bus.named("map.respawn_observed");
  REQUIRE(seen.size() == 1);
  CHECK(seen[0].fields["respawn_s"] == 300);
}

TEST_CASE("area mode: a Mine not there on arrival is dropped and another is chosen") {
  Rig r;
  r.areaMode();
  r.entry(20, 0, 3079);
  r.entry(-60, 0, 3074);
  r.engine->start();
  r.tick();
  r.at(20, 1);  // arrived, no object
  for (int i = 0; i < 14; ++i) r.tick();
  auto gone = r.bus.named("route.mine_gone");
  REQUIRE(gone.size() == 1);
  CHECK(gone[0].fields["reason"] == "not_there");
  r.tick();
  auto chosen = r.bus.named("route.target_chosen");
  REQUIRE(chosen.size() == 2);
  CHECK(chosen[1].fields["tid"] == 3074);
}

TEST_CASE("area mode: none available -> waits at the first to respawn, gathers when it does") {
  Rig r;
  r.areaMode();
  r.entry(30, 0, 3079, 40'000);
  r.entry(-20, 0, 3074, 90'000);
  r.engine->start();
  r.tick();
  REQUIRE(r.engine->phase() == Phase::Waiting);
  CHECK(r.bus.named("route.target_chosen")[0].fields["tid"] == 3079);
  r.tick();
  CHECK(r.exec.last() == "moveto 30 0");
  r.at(30, 0);
  r.mine(11, 3079, 30, 1);
  r.map->at(0).remainingMs = 0;  // respawned
  r.tick();
  CHECK(r.engine->phase() == Phase::Traveling);
  r.tick();
  CHECK(r.engine->phase() == Phase::Approaching);
}

TEST_CASE("area mode: a planned Mine taken by someone else is dropped") {
  Rig r;
  r.areaMode();
  r.entry(100, 0, 3079);
  r.engine->start();
  r.tick();
  r.map->at(0).remainingMs = 280'000;  // next list: respawning
  r.tick(2000);
  auto gone = r.bus.named("route.mine_gone");
  REQUIRE(gone.size() == 1);
  CHECK(gone[0].fields["reason"] == "taken");
}

TEST_CASE("area mode: Mines outside the Route Area are ignored") {
  Rig r;
  r.areaMode();
  r.entry(500, 0, 3079);
  r.engine->start();
  r.tick();
  CHECK(r.bus.named("route.target_chosen").empty());
  CHECK(r.engine->phase() == Phase::Planning);
}

TEST_CASE("area mode: no progress -> unreachable, the whole cluster is dropped") {
  Rig r;
  r.areaMode();
  r.entry(0, -70, 3079);
  r.entry(10, -75, 3074);   // same cluster, behind the same obstacle
  r.entry(-100, 50, 3076);  // elsewhere
  r.engine->start();
  r.tick();
  for (int i = 0; i < 60; ++i) r.tick();  // 15 s without moving
  auto gone = r.bus.named("route.mine_gone");
  REQUIRE(gone.size() == 1);
  CHECK(gone[0].fields["reason"] == "unreachable");
  r.tick();
  auto chosen = r.bus.named("route.target_chosen");
  REQUIRE(chosen.size() == 2);
  CHECK(chosen[1].fields["tid"] == 3076);
}

TEST_CASE("area mode by air: a far Mine is flown to; taken mid-flight -> lands and re-plans") {
  Rig r;
  r.exec.fly = true;
  r.cfg.flyMinM = 30;
  r.areaMode();
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.entry(150, 0, 3079);
  r.entry(-150, 0, 3079);
  r.engine->start();
  r.tick();  // plans the nearest (150 m) and takes off
  r.tick();
  CHECK(std::find(r.exec.log.begin(), r.exec.log.end(), "takeoff") != r.exec.log.end());
  r.motion = game::Motion{3, 2, 0};   // in the air
  r.map->at(0).remainingMs = 60'000;  // someone else gathered it
  r.clock.advance(2000);
  r.tick();
  CHECK(r.bus.named("route.mine_gone").size() == 1);
  CHECK(r.exec.last() == "land");
}

TEST_CASE("in the air outside a flight: lands before anything else") {
  Rig r;
  r.exec.fly = true;
  r.areaMode();
  r.entry(10, 0, 3079);
  r.motion = game::Motion{3, 2, 0};
  r.engine->start();
  r.tick();
  r.tick(3500);  // in the air for more than a jump
  CHECK(r.exec.last() == "land");
}

TEST_CASE("a jump while walking is not a flight: no land (land is the flight toggle)") {
  Rig r;
  r.exec.fly = true;
  r.areaMode();
  r.entry(100, 0, 3079);
  r.engine->start();
  r.tick();
  r.motion = game::Motion{3, 2, 0};
  r.tick(500);
  r.tick(500);
  r.motion = game::Motion{0, 0, 0};
  r.tick(500);
  CHECK(std::find(r.exec.log.begin(), r.exec.log.end(), "land") == r.exec.log.end());
}

TEST_CASE("in the air with landing refused: gives up after a few tries and carries on") {
  Rig r;
  r.exec.fly = false;  // land() refused
  r.areaMode();
  r.entry(10, 0, 3079);
  r.mine(7, 3079, 10, 0);
  r.motion = game::Motion{3, 2, 0};
  r.engine->start();
  for (int i = 0; i < 6; ++i) r.tick(5000);
  CHECK(r.bus.named("gathering.started").size() == 1);
}

TEST_CASE("attacked while gathering: flies up, hovers, lands and goes back to the same Mine") {
  Rig r;
  r.exec.fly = true;
  r.cfg.flyMinM = 30;
  r.cfg.evadeHoverMs = 15'000;
  r.areaMode();
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.entry(2, 0, 3079);
  r.mine(7, 3079, 2, 0);
  r.hp = 5000;
  r.engine->start();
  r.tick();
  r.tick();
  REQUIRE(r.bus.named("gathering.started").size() == 1);
  r.hp = 3500;  // hit
  r.tick();
  CHECK(r.bus.named("route.evade").size() == 1);
  CHECK(r.engine->phase() == Phase::Evading);
  r.tick();
  CHECK(std::find(r.exec.log.begin(), r.exec.log.end(), "takeoff") != r.exec.log.end());
  r.motion = game::Motion{3, 2, 0};
  r.host.position.y = 60;  // up at cruise height
  for (int i = 0; i < 20; ++i) r.tick(1000);
  CHECK(r.engine->phase() == Phase::Evading);  // still hovering
  for (int i = 0; i < 10; ++i) r.tick(1000);
  CHECK(r.exec.last() == "land");
  r.motion = game::Motion{0, 0, 0};
  r.host.position.y = 0;
  r.tick();
  r.tick();
  CHECK((r.engine->phase() == Phase::Approaching || r.engine->phase() == Phase::Gathering));
  CHECK(r.bus.named("gathering.failed").empty());
}

TEST_CASE("stay airborne: at a Mine the gather order is sent from the air, no landing") {
  Rig r;
  r.exec.fly = true;
  r.cfg.flyMinM = 30;
  r.cfg.stayAirborne = true;
  r.areaMode();
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.entry(10, 0, 3079);
  r.mine(7, 3079, 10, 0);
  r.motion = game::Motion{3, 2, 0};  // flying, 10 m from the Mine
  r.host.position.y = 60;
  r.engine->start();
  for (int i = 0; i < 6; ++i) r.tick(1000);
  CHECK(r.engine->phase() == Phase::Gathering);
  CHECK(r.exec.last() == "gather 7");
  CHECK(std::find(r.exec.log.begin(), r.exec.log.end(), "land") == r.exec.log.end());
}

TEST_CASE("stay airborne: a pause (Challenge) mid-flight stops but does not land") {
  Rig r;
  r.exec.fly = true;
  r.cfg.flyMinM = 30;
  r.cfg.stayAirborne = true;
  r.areaMode();
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.entry(150, 0, 3079);
  r.engine->start();
  r.tick();
  r.tick();
  r.motion = game::Motion{3, 2, 0};
  r.tick(2000);
  r.engine->setPaused(true);
  CHECK(std::find(r.exec.log.begin(), r.exec.log.end(), "land") == r.exec.log.end());
}

TEST_CASE("a gather interrupted with the Mine still there is ordered again, not failed") {
  Rig r;
  r.at(0, 0);
  r.mine(4, 3074, 1, 0);
  r.engine->start();
  r.tick();
  r.tick();  // gather sent
  r.action.kind = game::ActionKind::Gathering;
  r.tick();
  r.action.kind = game::ActionKind::Idle;  // hit: the bar stopped
  r.tick(1000);
  r.tick(3000);
  CHECK(r.exec.last() == "gather 4");
  CHECK(r.bus.named("gathering.failed").empty());
  r.action.kind = game::ActionKind::Gathering;
  r.tick();
  r.remove(4);
  r.tick();
  CHECK(r.bus.named("gathering.gathered").size() == 1);
}

TEST_CASE("coming down from the air toward the Mine is progress: no re-order, no failure") {
  Rig r;
  r.at(0, 0);
  r.host.position.y = 60;
  r.mine(4, 3074, 1, 0);
  r.engine->start();
  r.tick();
  r.tick();  // gather sent
  auto sent = r.exec.log.size();
  for (int i = 0; i < 10; ++i) {
    r.host.position.y -= 5;  // descending 5 m/s
    r.tick(1000);
  }
  CHECK(r.exec.log.size() == sent);
  CHECK(r.bus.named("gathering.failed").empty());
}

TEST_CASE("evade_retries 0: the first hit at a Mine gives it up and the Route plans another") {
  Rig r;
  r.exec.fly = true;
  r.cfg.flyMinM = 30;
  r.cfg.evadeHoverMs = 15'000;
  r.cfg.evadeMax = 0;
  r.areaMode();
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.entry(2, 0, 3079);
  r.mine(7, 3079, 2, 0);
  r.hp = 5000;
  r.engine->start();
  r.tick();
  r.tick();
  REQUIRE(r.bus.named("gathering.started").size() == 1);
  r.hp = 3500;  // hit
  r.tick();
  CHECK(r.bus.named("route.evade").size() == 1);
  CHECK(r.bus.named("gathering.failed").size() == 1);
  CHECK(r.bus.named("gathering.failed")[0].fields["reason"] == "attacked");
  CHECK(r.engine->phase() != Phase::Evading);
  CHECK(r.engine->status()["excluded"] == 1);
}
