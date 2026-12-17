#include "fakes.h"
#include "features/host_monitor.h"

#include <catch_amalgamated.hpp>

using namespace tcg;

namespace {
struct ReviveExec : test::FakeExecutor {
  int revives = 0;
  bool reviveInTown() override {
    ++revives;
    return true;
  }
};
struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  ReviveExec exec;
  features::HostMonitor mon{{}, exec, bus, clock};
  void tick(game::Vitals v, game::InventorySpace inv = {32, 10}, std::int64_t ms = 250) {
    clock.advance(ms);
    mon.tick(v, inv);
  }
};
}  // namespace

TEST_CASE("damage is aggregated into one event per window") {
  Rig r;
  r.tick({281, 281, 204, 204, false});
  r.tick({270, 281, 204, 204, false});
  r.tick({250, 281, 204, 204, false});
  CHECK(r.bus.named("host.damaged").empty());
  r.tick({250, 281, 204, 204, false}, {32, 10}, 6000);
  auto d = r.bus.named("host.damaged");
  REQUIRE(d.size() == 1);
  CHECK(d[0].fields["lost"] == 31);
}

TEST_CASE("death blocks the Route, revives in town, then asks for a relog") {
  Rig r;
  r.tick({281, 281, 204, 204, false});
  r.tick({0, 281, 204, 204, true});
  CHECK(r.mon.blocksRoute());
  CHECK(r.bus.named("host.died").size() == 1);
  r.tick({0, 281, 204, 204, true}, {32, 10}, 5000);
  CHECK(r.exec.revives == 1);
  for (int i = 0; i < 3; ++i) r.tick({0, 281, 204, 204, true}, {32, 10}, 30'000);
  CHECK(r.exec.revives == 3);
  CHECK(r.mon.takeRelogRequest());
  CHECK_FALSE(r.mon.takeRelogRequest());
  r.tick({281, 281, 204, 204, false});
  CHECK_FALSE(r.mon.blocksRoute());
  CHECK(r.bus.named("host.revived").size() == 1);
}

TEST_CASE("inventory low notice, full stops, freed resumes") {
  Rig r;
  game::Vitals ok{281, 281, 204, 204, false};
  r.tick(ok, {32, 5});
  r.tick(ok, {32, 2});
  CHECK(r.bus.named("inventory.low").size() == 1);
  r.tick(ok, {32, 0});
  CHECK(r.mon.blocksRoute());
  CHECK(r.bus.named("inventory.full").size() == 1);
  r.tick(ok, {32, 2});
  CHECK(r.mon.blocksRoute());
  r.tick(ok, {32, 8});
  CHECK_FALSE(r.mon.blocksRoute());
  CHECK(r.bus.named("inventory.freed").size() == 1);
}
