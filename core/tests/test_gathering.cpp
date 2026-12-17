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
  void tick(std::int64_t ms = 250) {
    clock.advance(ms);
    engine->tick({host, action, mines});
  }
};

}  // namespace

TEST_CASE("walks waypoints and completes a lap") {
  Rig r;
  r.engine->start();
  CHECK(r.bus.named("route.lap_started").size() == 1);
  r.host.position.y = 57;
  r.tick();  // at waypoint 0 -> reached, heads to 1
  CHECK(r.exec.last() == "moveto 100 0");
  CHECK(r.exec.lastY == 57.0f);  // waypoints use the character's height
  r.at(99, 0);
  r.tick();
  CHECK(r.exec.last() == "moveto 100 100");
  r.at(100, 99);
  r.tick();
  CHECK(r.bus.named("route.lap_completed").size() == 1);
  CHECK(r.bus.named("route.lap_started").size() == 2);
  CHECK(r.exec.last() == "moveto 0 0");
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
  CHECK(r.engine->phase() == Phase::Walking);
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

TEST_CASE("no gather action twice -> failure; two failures skip the Mine") {
  Rig r;
  r.at(0, 0);
  r.mine(4, 3074, 1, 0);
  r.engine->start();
  for (int round = 0; round < 2; ++round) {
    r.tick();      // pick
    r.tick();      // in range -> gather
    r.tick(6000);  // resend
    r.tick(6000);  // fail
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
