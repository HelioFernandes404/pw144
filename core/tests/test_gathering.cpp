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
  std::optional<int> maxHp;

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
    engine->tick({host, action, mines, map, motion, hp, maxHp});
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
  REQUIRE(r.engine->phase() == Phase::Planning);  // none to go to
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
  r.host.position.y = 64;  // up at cruise height
  for (int i = 0; i < 20; ++i) r.tick(1000);
  CHECK(r.engine->phase() == Phase::Evading);  // still hovering
  for (int i = 0; i < 10; ++i) r.tick(1000);
  CHECK(r.exec.last() == "land");
  CHECK(r.bus.named("nav.fly_failed").empty());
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

TEST_CASE("by air: a near Mine behind an avoid zone loses to a farther one in the clear") {
  Rig r;
  r.exec.fly = true;
  r.cfg.flyMinM = 30;
  r.cfg.air.avoid.push_back({{40, -20}, {60, -20}, {60, 20}, {40, 20}});
  r.cfg.air.trails.push_back({{20, 0, 0}, {20, 190, 0}, {90, 190, 0}, {90, 0, 0}});
  r.areaMode();
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.entry(100, 0, 3079);   // 100 m, but some 400 m along the trail
  r.entry(-150, 0, 3079);  // 150 m, straight
  r.engine->start();
  r.tick();
  auto chosen = r.bus.named("route.target_chosen");
  REQUIRE(chosen.size() == 1);
  CHECK(r.engine->status()["plan"]["x"] == -150);
}

TEST_CASE("fly_clearance: cruises low over the terrain and gathers on a clear line, before the climb ends") {
  Rig r;
  r.exec.fly = true;
  r.cfg.flyMinM = 30;
  r.cfg.stayAirborne = true;
  r.cfg.flyClearanceM = 25;
  r.cfg.ground = [](float, float) { return std::optional(200.0F); };
  r.areaMode();
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.entry(70, 0, 3079);
  r.mines.push_back({7, 3079, {70, 200, 0}, game::findMine(3079)});
  r.motion = game::Motion{3, 2, 200};
  r.host.position.y = 200;
  r.engine->start();
  for (int i = 0; i < 3; ++i) r.tick();
  auto started = r.bus.named("nav.fly_started");
  REQUIRE(started.size() == 1);
  CHECK(started[0].fields["altitude"] == 225);  // not 260
  CHECK(r.exec.last() == "flyto 70 235 0");     // up along the way, too low yet for the way down
  r.host.position.y = 224;                      // still 1 m short of the cruise height
  r.tick();
  r.tick();
  CHECK(r.exec.last() == "gather 7");
  CHECK(r.exec.count("land") == 0);
}

TEST_CASE("fly_clearance: a near Mine across a mountain loses to a farther one on the plain") {
  Rig r;
  r.exec.fly = true;
  r.cfg.flyMinM = 30;
  r.cfg.stayAirborne = true;
  r.cfg.flyClearanceM = 25;
  r.cfg.ground = [](float x, float) { return std::optional(x > 30 && x < 60 ? 430.0F : 200.0F); };
  r.areaMode();
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.entry(90, 0, 3079);
  r.entry(-180, 0, 3079);
  r.motion = game::Motion{3, 2, 200};
  r.host.position.y = 200;
  r.engine->start();
  r.tick();
  CHECK(r.engine->status()["plan"]["x"] == -180);
}

namespace {
// In the air at 226 m over a plain at 200 m, the gather order given to a Mine 70 m away.
void lowFlightRig(Rig& r) {
  r.exec.fly = true;
  r.cfg.flyMinM = 30;
  r.cfg.stayAirborne = true;
  r.cfg.flyClearanceM = 25;
  r.cfg.evadeHoverMs = 15'000;
  r.cfg.evadeMax = 0;
  r.cfg.ground = [](float, float) { return std::optional(200.0F); };
  r.areaMode();
  r.entry(70, 0, 3079);
  r.mines.push_back({7, 3079, {70, 200, 0}, game::findMine(3079)});
  r.motion = game::Motion{3, 2, 200};
  r.host.position.y = 226;
  r.hp = r.maxHp = 5000;
}
}  // namespace

TEST_CASE("hit while flying down to a far Mine: up high, then the same Mine") {
  Rig r;
  lowFlightRig(r);
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.engine->start();
  for (int i = 0; i < 4; ++i) r.tick();
  REQUIRE(r.exec.last() == "gather 7");
  r.hp = 4800;
  for (int i = 0; i < 4; ++i) r.tick();
  CHECK(r.bus.named("route.evade").empty());
  CHECK(r.bus.named("nav.fly_started").back().fields["altitude"] == 260);
  CHECK(r.exec.last() == "flyto 22 270 0");  // steep: 44 m up in 22 m
  CHECK(r.engine->status()["plan"]["x"] == 70);
  r.host.position.y = 260;
  for (int i = 0; i < 12; ++i) r.tick(1000);
  CHECK(r.exec.last() == "gather 7");
}

TEST_CASE("hit next to the Mine gives it up; low HP waits up high before the next one") {
  Rig r;
  lowFlightRig(r);
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.engine->start();
  for (int i = 0; i < 4; ++i) r.tick();
  r.host.position = {60, 204, 0};
  r.hp = 2000;
  r.tick();
  CHECK(r.bus.named("route.evade").size() == 1);
  r.entry(-60, 0, 3079);
  r.mines.push_back({8, 3079, {-60, 200, 0}, game::findMine(3079)});
  for (int i = 0; i < 4; ++i) r.tick();
  r.host.position = {-50, 260, 0};
  for (int i = 0; i < 40; ++i) r.tick(1000);
  CHECK(r.exec.count("gather 8") == 0);
  r.hp = 4500;
  for (int i = 0; i < 3; ++i) r.tick(1000);
  CHECK(r.exec.count("gather 8") == 1);
}

TEST_CASE("a death closes the Mines around it; known dangers are never chosen") {
  Rig r;
  r.cfg.dangers = {{-100, 0, 30}};
  r.areaMode();
  r.entry(20, 0, 3079);
  r.entry(-90, 0, 3079);
  r.entry(180, 0, 3079);
  r.engine->start();
  r.tick();
  CHECK(r.engine->status()["plan"]["x"] == 20);
  r.engine->setPaused(true);  // dead
  r.engine->died({10, 0, 0});
  r.engine->setPaused(false);  // revived
  r.tick();
  CHECK(r.engine->status()["plan"]["x"] == 180);
}

TEST_CASE("hit at a Mine with the next one near: rises first, never waits on the ground") {
  Rig r;
  lowFlightRig(r);
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.engine->start();
  for (int i = 0; i < 4; ++i) r.tick();
  r.host.position = {60, 204, 0};
  r.entry(45, 0, 3079);  // 15 m away: too near for a flight of its own
  r.mines.push_back({8, 3079, {45, 200, 0}, game::findMine(3079)});
  r.hp = 4500;
  auto flights = r.bus.named("nav.fly_started").size();
  for (int i = 0; i < 5; ++i) {
    r.hp = *r.hp - 50;  // the monster goes on
    r.tick();
  }
  CHECK(r.bus.named("nav.fly_started").size() == flights + 1);
  CHECK(r.exec.last() == "hold 8");
  r.host.position.y = 260;
  for (int i = 0; i < 14; ++i) r.tick(1000);
  CHECK(r.exec.last() == "gather 8");
}

TEST_CASE("up high near the Mine before any gather: waits there, no flight every tick") {
  Rig r;
  lowFlightRig(r);
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.host.position = {52, 260, 0};  // 18 m from the Mine, at the high cruise height
  r.hp = 2000;                     // too hurt to go down
  r.engine->start();
  for (int i = 0; i < 20; ++i) r.tick();
  CHECK(r.bus.named("nav.fly_started").empty());
  CHECK(r.exec.last() != "gather 7");
  r.hp = 4500;
  for (int i = 0; i < 3; ++i) r.tick();
  CHECK(r.exec.last() == "gather 7");
}

namespace {
// At the Mine, the gather running, evade_hp on.
struct GatheringRig : Rig {
  features::NavConfig nc;
  std::unique_ptr<features::Navigator> nav;
  GatheringRig() {
    cfg.evadeHp = 0.3;
    lowFlightRig(*this);
    nc.allowFly = true;
    nav = std::make_unique<features::Navigator>(nc, exec, bus, clock);
    engine->setNavigator(nav.get());
    engine->start();
    for (int i = 0; i < 4; ++i) tick();
    host.position = {69, 200, 0};
    action.kind = game::ActionKind::Gathering;
    tick();
    REQUIRE(engine->phase() == Phase::Gathering);
  }
  void hit(int lost, std::int64_t ms = 250) {
    hp = *hp - lost;
    tick(ms);
  }
};
}  // namespace

TEST_CASE("evade_hp: a hit that leaves the gather running is borne, and the Mine gathered") {
  GatheringRig r;
  r.hit(700);
  r.hit(500, 1000);
  CHECK(r.engine->phase() == Phase::Gathering);
  r.action.kind = game::ActionKind::Idle;
  r.tick();
  r.remove(7);
  r.tick();
  CHECK(r.bus.named("route.evade").empty());
  CHECK(r.bus.named("gathering.gathered").size() == 1);
}

TEST_CASE("evade_hp: a hit that cancels the gather gives the Mine up") {
  GatheringRig r;
  r.hit(700);
  r.action.kind = game::ActionKind::Idle;
  r.tick(500);
  CHECK(r.bus.named("route.evade").empty());  // the Mine may vanish yet: gathered
  r.tick(500);
  r.tick(500);
  REQUIRE(r.bus.named("route.evade").size() == 1);
  CHECK(r.bus.named("route.evade")[0].fields["reason"] == "cancelled");
  CHECK(r.bus.named("route.evade")[0].fields["lost"] == 700);
  CHECK(r.bus.named("gathering.failed")[0].fields["reason"] == "attacked");
}

TEST_CASE("evade_hp: a gather that stops long after a hit is ordered again, not given up") {
  GatheringRig r;
  r.hit(700);
  r.tick(4000);
  r.action.kind = game::ActionKind::Idle;
  for (int i = 0; i < 9; ++i) r.tick(500);
  CHECK(r.bus.named("route.evade").empty());
  CHECK(r.exec.last() == "gather 7");
}

TEST_CASE("evade_hp: at 30% it leaves, gather running or not, tick or hit") {
  GatheringRig r;
  for (int hp : {4000, 3100, 2400, 1800}) {  // borne, down to 36%
    r.hp = hp;
    r.tick(4000);
  }
  CHECK(r.bus.named("route.evade").empty());
  r.hit(300);
  REQUIRE(r.bus.named("route.evade").size() == 1);
  CHECK(r.bus.named("route.evade")[0].fields["reason"] == "low_hp");
}

TEST_CASE("evade_hp: ticks do not turn a flight back; a hit does") {
  Rig r;
  r.cfg.evadeHp = 0.3;
  lowFlightRig(r);
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  r.engine->start();
  r.hp = 5000;
  r.tick();
  r.hp = 4832;  // before the descent: the effect it carries from the last place
  r.tick();
  for (int i = 0; i < 80 && r.engine->phase() != Phase::Gathering; ++i) {
    if (i % 12 == 11) r.hp = *r.hp - 168;  // every 3 s
    r.tick();
  }
  REQUIRE(r.engine->phase() == Phase::Gathering);
  auto begun = r.bus.named("gathering.started").size();
  for (int i = 0; i < 4; ++i) r.tick();
  CHECK(r.bus.named("gathering.failed").empty());
  r.hp = *r.hp - 901;  // still flying down, far from it
  r.tick();
  CHECK(r.bus.named("gathering.started").size() == begun);
  REQUIRE(r.bus.named("gathering.failed").size() == 1);
  CHECK(r.bus.named("gathering.failed")[0].fields["reason"] == "hit_on_the_way");
}

TEST_CASE("obstacles: the Route flies round a tower, but not through an avoid zone") {
  Rig r;
  r.exec.fly = true;
  r.cfg.flyMinM = 30;
  r.cfg.stayAirborne = true;
  r.cfg.flyClearanceM = 25;
  bool around = true, zones = false;
  SECTION("round it") {}
  SECTION("heights without obstacles: straight, as before") { around = false; }
  SECTION("both sides are avoid zones: over it") { zones = true; }
  if (zones) r.cfg.air.avoid = {{{85, 14}, {115, 14}, {115, 190}, {85, 190}}, {{85, -14}, {115, -14}, {115, -190}, {85, -190}}};
  r.areaMode();
  features::NavConfig nc;
  nc.allowFly = true;
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  r.engine->setNavigator(&nav);
  auto tower = [](float x, float z) { return std::abs(x - 100) <= 10 && std::abs(z) <= 10 ? 400.0F : 200.0F; };
  r.engine->setGround([tower](float x, float z) { return std::optional(tower(x, z)); }, around);
  r.entry(190, 0, 3079);
  r.motion = game::Motion{3, 2, 200};
  r.host.position.y = 225;
  r.engine->start();
  for (int i = 0; i < 3; ++i) r.tick();
  auto started = r.bus.named("nav.fly_started");
  REQUIRE(started.size() == 1);
  CHECK((started[0].fields["altitude"] == 225) == (around && !zones));  // 425: over the tower
}

namespace {
// Two Mines 40 m apart, flying to the nearer one, with other players in view.
struct RivalRig : Rig {
  features::NavConfig nc;
  std::unique_ptr<features::Navigator> nav;
  std::vector<game::OtherPlayer> players;
  explicit RivalRig(bool yield = true) {
    cfg.yieldToPlayers = yield;
    lowFlightRig(*this);
    entry(110, 0, 3079);
    mines.push_back({8, 3079, {110, 200, 0}, game::findMine(3079)});
    nc.allowFly = true;
    nav = std::make_unique<features::Navigator>(nc, exec, bus, clock);
    engine->setNavigator(nav.get());
    engine->start();
  }
  void steps(int n) {
    for (int i = 0; i < n; ++i) {
      clock.advance(250);
      engine->tick({host, action, mines, map, motion, hp, maxHp, players});
    }
  }
};
}  // namespace

TEST_CASE("yield_to_players: on the way it turns to the next Mine when a player stands at the chosen one") {
  RivalRig r;
  r.steps(4);
  REQUIRE(r.engine->phase() == Phase::Gathering);  // the order that flies it down is out
  r.players = {{9, {71, 200, 0}}};
  r.steps(8);
  auto rivals = r.bus.named("route.rival");
  REQUIRE(rivals.size() == 1);
  CHECK(rivals[0].fields["kind"] == "standing");
  CHECK(r.bus.named("gathering.failed")[0].fields["reason"] == "rival");
  CHECK(r.bus.named("route.target_chosen").back().fields["x"] == 110.0);
}

TEST_CASE("yield_to_players: its own gather under way is never left") {
  RivalRig r;
  r.steps(4);
  r.action.kind = game::ActionKind::Gathering;
  r.players = {{9, {71, 200, 0}}};
  r.steps(12);
  CHECK(r.bus.named("route.rival").empty());
  CHECK(r.engine->phase() == Phase::Gathering);
}

TEST_CASE("yield_to_players: a player faster to the Mine takes it off the way") {
  RivalRig r;
  r.host.position.x = -150;  // too far to go down yet
  for (int i = 0; i < 8; ++i) {
    r.players = {{9, {70, 200, 30 - 2.0F * static_cast<float>(i)}}};
    r.steps(1);
  }
  REQUIRE(r.bus.named("route.rival").size() == 1);
  CHECK(r.bus.named("route.rival")[0].fields["kind"] == "arriving");
  CHECK(r.bus.named("route.mine_gone")[0].fields["reason"] == "rival");
  CHECK(r.bus.named("route.target_chosen").back().fields["x"] == 110.0);
}

TEST_CASE("yield_to_players off: other players change nothing") {
  RivalRig r(false);
  r.players = {{9, {71, 200, 0}}};
  r.steps(12);
  CHECK(r.bus.named("route.rival").empty());
  CHECK(r.engine->phase() == Phase::Gathering);
}

namespace {
// watch_monsters: flying down to the Mine at (70, 0), one monster of the given home around.
struct GuardRig : Rig {
  static constexpr std::uint32_t kSelf = 522864;
  features::NavConfig nc;
  std::unique_ptr<features::Navigator> nav;
  game::Monster mob;
  features::MobBook book;
  explicit GuardRig(float homeX, features::MobBook::Kind kind = features::MobBook::Kind::Cancels, bool neighbour = false) {
    cfg.evadeHp = 0.3;
    cfg.watchMonsters = true;
    lowFlightRig(*this);
    nc.allowFly = true;
    nav = std::make_unique<features::Navigator>(nc, exec, bus, clock);
    engine->setNavigator(nav.get());
    if (neighbour) entry(110, 0, 3079);
    if (kind != features::MobBook::Kind::Unknown)
      for (int i = 0; i < 3; ++i) book.hit(7069, {300, kind == features::MobBook::Kind::Cancels, 5, false, false});
    engine->setMobBook(&book);
    engine->start();
    mob.id = 5;
    mob.tid = 7069;
    mob.position = {homeX, 200, 0};
    step(4);
    host.position = {69, 203, 0};
    step();
    REQUIRE(engine->phase() == Phase::Gathering);
  }
  void step(int n = 1, std::int64_t ms = 250) {
    for (int i = 0; i < n; ++i) {
      clock.advance(ms);
      engine->tick({host, action, mines, map, motion, hp, maxHp, {}, std::vector<game::Monster>{mob}, kSelf});
    }
  }
  void attack() {
    mob.target = kSelf;
    mob.position.x = 72;
  }
  // Up to the hover height and through the wait.
  void waitUp() {
    host.position.y = 260;
    for (int i = 0; i < 90 && engine->phase() == Phase::Evading; ++i) step();
  }
  nlohmann::json evade(std::size_t i) const { return bus.named("route.evade").at(i).fields; }
};
}  // namespace

TEST_CASE("watch_monsters: a Mine left to a lured monster is not tried again") {
  GuardRig r(110);
  r.attack();
  r.step();
  REQUIRE(r.bus.named("route.evade").size() == 1);  // before any hit
  CHECK(r.evade(0)["reason"] == "targeted");
  CHECK(r.evade(0)["home"] == "far");
  CHECK(r.evade(0)["back"] == false);
  CHECK(r.bus.named("gathering.failed").back().fields["reason"] == "attacked");
  r.mob.target = game::Monster::kNoTarget;
  r.mob.position.x = 110;
  auto orders = std::count(r.exec.log.begin(), r.exec.log.end(), "gather 7");
  r.waitUp();
  r.step(200);
  CHECK(std::count(r.exec.log.begin(), r.exec.log.end(), "gather 7") == orders);
}

TEST_CASE("left with the gather running: the Client is told to end it before any flight") {
  GuardRig r(80, features::MobBook::Kind::Harmless, true);
  r.action.kind = game::ActionKind::Gathering;
  r.step();
  r.hp = 1400;
  r.exec.log.clear();
  r.step(4);
  CHECK(std::count(r.exec.log.begin(), r.exec.log.end(), "cancelgather") == 2);  // every half second
  CHECK(std::count(r.exec.log.begin(), r.exec.log.end(), "takeoff") == 0);
  r.action.kind = game::ActionKind::Idle;
  r.exec.log.clear();
  r.step(3);
  CHECK(std::count(r.exec.log.begin(), r.exec.log.end(), "cancelgather") == 0);
  CHECK(std::count(r.exec.log.begin(), r.exec.log.end(), "takeoff") == 1);
}

TEST_CASE("a gather of its own, and the one just finished, are never cancelled") {
  GuardRig r(300, features::MobBook::Kind::Cancels, true);
  r.action.kind = game::ActionKind::Gathering;
  r.step(20);
  r.remove(7);
  r.host.position = {69, 200, 0};
  r.step(3);
  CHECK(r.bus.named("gathering.gathered").size() == 1);
  CHECK(std::count(r.exec.log.begin(), r.exec.log.end(), "cancelgather") == 0);
}

TEST_CASE("held in the same place for 30 s: asks once for a new login") {
  GuardRig r(80, features::MobBook::Kind::Harmless, true);
  r.action.kind = game::ActionKind::Gathering;
  r.step();
  r.hp = 1400;
  r.step(100);  // 25 s
  CHECK_FALSE(r.engine->takeRelogRequest());
  r.step(30);
  CHECK(r.engine->takeRelogRequest());
  CHECK_FALSE(r.engine->takeRelogRequest());
  REQUIRE(r.bus.named("route.stuck").size() == 1);
  CHECK(r.bus.named("route.stuck")[0].fields["held"] == true);
  r.step(200);  // not again so soon
  CHECK(r.bus.named("route.stuck").size() == 1);
}

TEST_CASE("watch_monsters: the Mine is given up at once when the monster lives beside it") {
  GuardRig r(80, features::MobBook::Kind::Unknown, true);
  for (int i = 0; i < 3; ++i) r.book.hit(7069, {300, true, 5, false, false});  // else it had gone to the other Mine
  r.attack();
  r.step();
  CHECK(r.evade(0)["home"] == "near");
  CHECK(r.evade(0)["back"] == false);
  CHECK(r.bus.named("gathering.failed").size() == 1);
  CHECK(r.engine->phase() != Phase::Evading);
}

TEST_CASE("watch_monsters: with the gather running, a target or a hit that does not cancel it is borne") {
  GuardRig r(80);
  r.action.kind = game::ActionKind::Gathering;
  r.step();
  r.attack();
  r.step(4);
  r.hp = 4000;
  r.step(8);
  CHECK(r.bus.named("route.evade").empty());
  CHECK(r.engine->phase() == Phase::Gathering);
}

TEST_CASE("watch_monsters: at 30% HP it leaves a gather that runs") {
  GuardRig r(110);
  r.attack();
  r.action.kind = game::ActionKind::Gathering;
  r.step();
  r.hp = 1400;
  r.step();
  CHECK(r.evade(0)["reason"] == "low_hp");
  CHECK(r.evade(0)["back"] == false);
}

TEST_CASE("mob book: a monster whose hits do not cancel never turns it away, before the gather or during it") {
  GuardRig r(80, features::MobBook::Kind::Harmless);
  r.attack();
  r.step(4);
  r.hp = 4850;  // hit on the way down
  r.step(4);
  CHECK(r.engine->phase() == Phase::Gathering);
  r.action.kind = game::ActionKind::Gathering;
  r.step();
  r.hp = 4600;
  r.step(8);
  CHECK(r.bus.named("route.evade").empty());
  REQUIRE(r.bus.named("route.mob_hit").size() == 1);
  CHECK(r.bus.named("route.mob_hit")[0].fields["cancelled"] == false);
  CHECK(r.book.records().at(7069).borne == 4);
  r.hp = 1400;  // 28%
  r.step();
  CHECK(r.evade(0)["reason"] == "low_hp");
}

TEST_CASE("mob book: an unknown kind is tried, and three cancelled gathers teach it") {
  GuardRig r(80, features::MobBook::Kind::Unknown);
  r.attack();
  r.step(4);
  r.hp = 4700;
  r.step(2);
  CHECK(r.bus.named("route.evade").empty());  // hit before the gather began: stays and sees
  r.action.kind = game::ActionKind::Gathering;
  r.step();
  r.hp = 4400;
  r.step();
  r.action.kind = game::ActionKind::Idle;
  r.step(6);
  REQUIRE(r.bus.named("route.evade").size() == 1);
  CHECK(r.evade(0)["reason"] == "cancelled");
  CHECK(r.book.records().at(7069).cancels == 1);
  CHECK(r.book.kind(7069) == features::MobBook::Kind::Unknown);
}

TEST_CASE("watch_monsters: with no other Mine to fly to, it rises out of reach all the same") {
  GuardRig r(80);
  r.attack();
  r.step();
  CHECK(r.evade(0)["back"] == false);
  CHECK(r.engine->phase() == Phase::Evading);
  r.waitUp();
  CHECK(r.engine->phase() == Phase::Planning);
}

TEST_CASE("after a pause, HP lost meanwhile is no hit, and a gather that went on is not ordered again") {
  GuardRig r(80);
  r.action.kind = game::ActionKind::Gathering;
  r.step();
  auto orders = r.exec.count("gather");
  r.engine->setPaused(true);
  r.hp = 4000;
  r.step(3);
  r.engine->setPaused(false);
  r.step(3);
  CHECK(r.exec.count("gather") == orders);
  CHECK(r.engine->phase() == Phase::Gathering);
  CHECK(r.bus.named("route.evade").empty());
}

TEST_CASE("a hit after the gather had ended did not cancel it") {
  GuardRig r(80, features::MobBook::Kind::Unknown);
  r.action.kind = game::ActionKind::Gathering;
  r.step();
  r.action.kind = game::ActionKind::Idle;
  r.step(6);  // done; the Mine takes a moment to vanish
  r.attack();
  r.hp = 4600;
  r.step(5);
  CHECK(r.bus.named("route.evade").empty());
  CHECK(r.book.records().empty());
}

TEST_CASE("an unreadable Mine table is not a gathered Mine") {
  GuardRig r(80);
  r.action.kind = game::ActionKind::Gathering;
  r.step();
  for (int i = 0; i < 12; ++i) {
    r.clock.advance(250);
    r.engine->tick({r.host, r.action, std::nullopt, r.map, r.motion, r.hp, r.maxHp});
  }
  CHECK(r.engine->gathered() == 0);
  CHECK(r.engine->phase() == Phase::Gathering);
}

TEST_CASE("without the map list, a Mine left to its monster is not picked again by the patrol") {
  GuardRig r(80);
  r.map.reset();
  r.attack();
  r.step();
  REQUIRE(r.bus.named("route.evade").size() == 1);
  r.waitUp();
  r.host.position = {69, 203, 0};
  r.step(60);
  CHECK(r.bus.named("route.evade").size() == 1);
  CHECK(r.bus.named("gathering.started").size() == 1);
}

TEST_CASE("the HP comes up to a second after the cancel: it is a cancel all the same") {
  GuardRig r(80, features::MobBook::Kind::Unknown);
  r.action.kind = game::ActionKind::Gathering;
  r.step(3);
  r.attack();
  r.action.kind = game::ActionKind::Idle;
  auto orders = r.exec.count("gather");
  for (std::int64_t waited = 0; waited < 900; waited += 250) {
    r.step();
  }
  r.hp = 4600;
  r.step(2);
  REQUIRE(r.bus.named("route.evade").size() == 1);
  CHECK(r.evade(0)["reason"] == "cancelled");
  CHECK(r.exec.count("gather") == orders);
  REQUIRE(r.book.records().size() == 1);
  CHECK(r.book.records().begin()->second.cancels == 1);
}

TEST_CASE("a hit that leaves less than another half more: it leaves above evade_hp too") {
  GuardRig r(80, features::MobBook::Kind::Harmless);
  r.hp = 3700;
  r.action.kind = game::ActionKind::Gathering;
  r.step(3);
  r.attack();
  r.hp = 2000;  // 40% of 5000, after 1,700
  r.step();
  REQUIRE(r.bus.named("route.evade").size() == 1);
  CHECK(r.evade(0)["reason"] == "low_hp");
}

TEST_CASE("watch_monsters: the book learns who lives beside the Mine and how the visit ended") {
  GuardRig r(80);
  r.step(30);
  REQUIRE(r.book.places().size() == 1);
  CHECK(r.book.places().begin()->second.guards.count(7069) == 1);
  r.attack();
  r.step();
  CHECK(r.book.places().begin()->second.lost == 1);
  CHECK(r.book.guardedSeconds(r.book.places().begin()->first) > 37);
}

TEST_CASE("watch_monsters: a Mine with a canceller beside it comes after a farther one without") {
  Rig r;
  r.cfg.evadeHp = 0.3;
  r.cfg.watchMonsters = true;
  lowFlightRig(r);
  features::MobBook book;
  for (int i = 0; i < 3; ++i) book.hit(7069, {300, true, 5, false, false});
  book.livesBy({70, 0, 3079}, 7069);
  r.engine->setMobBook(&book);
  r.entry(110, 0, 3079);
  r.engine->start();
  r.tick();
  REQUIRE(r.bus.named("route.target_chosen").size() == 1);
  CHECK(r.bus.named("route.target_chosen")[0].fields["x"] == 110);
}

namespace {
struct HuntedRig : Rig {
  static constexpr std::uint32_t kSelf = 522864;
  features::NavConfig nc;
  std::unique_ptr<features::Navigator> nav;
  features::MobBook book;
  game::Monster mob;
  std::vector<game::OtherPlayer> players;
  explicit HuntedRig(bool other = true) {
    cfg.evadeHp = 0.3;
    cfg.watchMonsters = cfg.fleePlayers = true;
    lowFlightRig(*this);
    nc.allowFly = true;
    nav = std::make_unique<features::Navigator>(nc, exec, bus, clock);
    engine->setNavigator(nav.get());
    engine->setMobBook(&book);
    if (other) {
      map->push_back({-190, 180, 3079, game::findMine(3079), 0});  // over 300 m away
      map->push_back({110, 0, 3079, game::findMine(3079), 0});     // too near to the attacker
    }
    engine->start();
    mob.id = 5, mob.tid = 7069, mob.position = {150, 200, 0};
    step(4);
    host.position = {69, 203, 0};
    action.kind = game::ActionKind::Gathering;
    step(2);
    REQUIRE(engine->phase() == Phase::Gathering);
  }
  void step(int n = 1) {
    for (int i = 0; i < n; ++i) {
      clock.advance(250);
      engine->tick({host, action, mines, map, motion, hp, maxHp, players, std::vector<game::Monster>{mob}, kSelf});
    }
  }
};
}  // namespace

TEST_CASE("flee_players: attacked by a player it leaves the running gather for a Mine far from them") {
  HuntedRig r;
  r.players = {{333968, {70, 203, 0}, HuntedRig::kSelf}};
  r.step(2);
  CHECK(r.bus.named("route.player_attack").empty());  // selected, not attacked
  r.hp = 4000;
  r.step();
  REQUIRE(r.bus.named("route.player_attack").size() == 1);
  CHECK(r.bus.named("route.player_attack")[0].fields["player"] == 333968);
  CHECK(r.bus.named("gathering.failed")[0].fields["reason"] == "player");
  r.action.kind = game::ActionKind::Idle;
  r.step(2);
  CHECK(r.bus.named("route.target_chosen").back().fields["x"] == -190);
  CHECK(r.bus.named("route.evade").empty());
  CHECK(r.book.records().empty());  // no monster to blame

  auto deaths = r.engine->status()["dangers"].get<int>();
  r.engine->died(r.host.position);
  CHECK(r.engine->status()["dangers"].get<int>() == deaths);
}

TEST_CASE("flee_players: a monster's hit with a player looking on is the monster's") {
  HuntedRig r;
  r.players = {{333968, {70, 203, 0}, HuntedRig::kSelf}};
  r.mob.target = HuntedRig::kSelf;
  r.mob.position = {72, 200, 0};
  r.step();
  r.hp = 4000;
  r.step();
  CHECK(r.bus.named("route.player_attack").empty());
}

TEST_CASE("flee_players: one who attacked before comes near: it leaves before the hit") {
  HuntedRig r;
  r.players = {{333968, {70, 203, 0}, HuntedRig::kSelf}};
  r.hp = 4000;
  r.step();
  REQUIRE(r.bus.named("route.player_avoided").size() == 1);
  r.players.clear();
  r.action.kind = game::ActionKind::Idle;
  // Down at the far Mine.
  r.host.position = {-189, 203, 180};
  r.mines.push_back({8, 3079, {-190, 200, 180}, game::findMine(3079)});
  r.hp = 5000;
  r.step(80);
  REQUIRE(r.engine->phase() == Phase::Gathering);
  r.players = {{333968, {-90, 203, 180}, 0}};  // 100 m away
  r.step();
  REQUIRE(r.bus.named("route.player_avoided").size() == 2);
  CHECK(r.bus.named("route.player_avoided")[1].fields["reason"] == "close");
}

TEST_CASE("flee_players: with no Mine far enough it rises out of the way") {
  HuntedRig r(false);
  r.players = {{333968, {70, 203, 0}, HuntedRig::kSelf}};
  r.hp = 4000;
  r.step();
  CHECK(r.engine->phase() == Phase::Evading);
}

namespace {
struct HidingRig : HuntedRig {
  explicit HidingRig() {
    engine->setSafeZones({{100, 60}, {-100, 100}});
    players = {{333968, {70, 203, 0}, kSelf}};
    hp = 4000;
    step();
    REQUIRE(engine->phase() != Phase::Hiding);  // the first time it only leaves
    action.kind = game::ActionKind::Idle;
    hp = 5000;
    players.clear();
    step(200);  // 50 s out of sight
    players = {{333968, {150, 203, 0}, 0}};
    host.position = {0, 260, 0};
    step();
  }
};
}  // namespace

TEST_CASE("flee_players: the same player again: ten minutes in the safe zone they do not reach first") {
  HidingRig r;
  REQUIRE(r.engine->phase() == Phase::Hiding);
  auto hide = r.bus.named("route.hide");
  REQUIRE(hide.size() == 1);
  CHECK(hide[0].fields["x"] == -100);  // the other one is nearer to them than to us
  r.players.clear();
  r.hp = 3000;  // hit on the way: it goes on
  r.step(4);
  CHECK(r.engine->phase() == Phase::Hiding);
  r.engine->setPaused(true);  // a Challenge
  r.step(4);
  r.engine->setPaused(false);
  CHECK(r.engine->phase() == Phase::Hiding);
  r.host.position = {-100, 260, 100};
  r.step(4 * 590);
  CHECK(r.engine->phase() == Phase::Hiding);
  r.step(4 * 20);
  CHECK(r.engine->phase() != Phase::Hiding);
  REQUIRE(r.bus.named("route.hide_ended").size() == 1);
  CHECK(r.bus.named("route.hide_ended")[0].fields["reason"] == "waited");
}

TEST_CASE("flee_players: they wait outside the safe zone: it stays longer, fifteen minutes at most") {
  HidingRig r;
  r.host.position = {-100, 260, 100};
  r.players = {{333968, {-60, 203, 100}, 0}};
  r.step(4 * 700);
  CHECK(r.engine->phase() == Phase::Hiding);
  r.step(4 * 210);
  REQUIRE(r.bus.named("route.hide_ended").size() == 1);
  CHECK(r.bus.named("route.hide_ended")[0].fields["reason"] == "waited");
}

TEST_CASE("flee_players: killed by a known attacker, it hides once alive again") {
  HuntedRig r;
  r.engine->setSafeZones({{100, 60}, {-100, 100}});
  r.players = {{333968, {70, 203, 0}, HuntedRig::kSelf}};
  r.hp = 4000;
  r.step();
  auto dangers = r.engine->status()["dangers"].get<int>();
  r.hp = 0;
  r.engine->died(r.host.position);
  r.step();
  CHECK(r.bus.named("route.hide").empty());
  r.hp = 5000;
  r.step();
  CHECK(r.engine->phase() == Phase::Hiding);
  CHECK(r.engine->status()["dangers"].get<int>() == dangers);
}

TEST_CASE("flee_players: struck with no Mine to go to, it rises out of the way") {
  HuntedRig r(false);
  r.action.kind = game::ActionKind::Idle;
  r.mines.clear();
  r.map->at(0).remainingMs = 600'000;
  r.step(8);
  REQUIRE(r.engine->phase() == Phase::Planning);  // none to go to
  r.players = {{333968, {60, 203, 0}, HuntedRig::kSelf}};
  r.hp = 4000;
  r.step();
  CHECK(r.engine->phase() == Phase::Evading);
}

TEST_CASE("a pause or a lost map list does not end the climb away from the monsters") {
  bool pause = GENERATE(true, false);
  GuardRig r(80);
  r.attack();
  r.step();
  REQUIRE(r.engine->phase() == Phase::Evading);
  if (pause) {
    r.engine->setPaused(true);
    r.step(4);
    r.engine->setPaused(false);
    r.exec.log.clear();
    r.step();
    CHECK(std::count(r.exec.log.begin(), r.exec.log.end(), "takeoff") == 1);
  } else {
    r.clock.advance(250);
    r.engine->tick({r.host, r.action, r.mines, std::nullopt, r.motion, r.hp, r.maxHp, {}, {}, GuardRig::kSelf});
  }
  CHECK(r.engine->phase() == Phase::Evading);
}

TEST_CASE("the same loss of HP across a pause is no tick of a lasting effect") {
  GuardRig r(300);
  r.action.kind = game::ActionKind::Gathering;
  r.step(2);
  r.hp = 4700;
  r.step(4);
  r.engine->setPaused(true);
  r.step(4);
  r.engine->setPaused(false);
  r.step(3);
  r.hp = 4400;  // 3 s after the first
  r.step();
  r.action.kind = game::ActionKind::Idle;
  r.step(6);
  REQUIRE(r.bus.named("route.evade").size() == 1);
  CHECK(r.evade(0)["reason"] == "cancelled");
}

TEST_CASE("a Mine table unreadable to the end of the try is no gathered Mine") {
  GuardRig r(300);
  r.action.kind = game::ActionKind::Gathering;
  r.step(2);
  r.action.kind = game::ActionKind::Idle;
  for (int i = 0; i < 260; ++i) {
    r.clock.advance(500);
    r.engine->tick({r.host, r.action, std::nullopt, r.map, r.motion, r.hp, r.maxHp, {}, {}, GuardRig::kSelf});
  }
  CHECK(r.bus.named("gathering.gathered").empty());
  CHECK(r.bus.named("gathering.failed").at(0).fields["reason"] == "gather_timeout");
}
