#include "fakes.h"
#include "features/navigator.h"

#include <catch_amalgamated.hpp>

using namespace tcg;

namespace {
struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  std::vector<std::size_t> avoidSizes;
  features::Navigator nav;
  features::NavView v;

  static features::NavConfig cfg(Rig* self) {
    features::NavConfig c;
    c.plan = [self](float, float, float bx, float bz, const std::vector<game::Hazard>& avoid) {
      self->avoidSizes.push_back(avoid.size());
      return std::vector<features::NavLeg>{{bx / 2, 10, false}, {bx, bz, false}};
    };
    return c;
  }
  Rig() : nav(cfg(this), exec, bus, clock) { v.position = {0, 0, 0}; }
  features::Navigator::Status tick(std::int64_t ms = 1000) {
    clock.advance(ms);
    return nav.tick(v);
  }
  std::vector<std::string> named(const char* e, const char* field) const {
    std::vector<std::string> out;
    for (auto& x : bus.named(e)) out.push_back(x.fields[field].get<std::string>());
    return out;
  }
};
}  // namespace

TEST_CASE("navigator: walks the plan leg by leg and arrives") {
  Rig r;
  r.nav.go(100, 0, "test", r.v.position);
  r.tick();
  CHECK(r.exec.last() == "moveto 50 10");
  r.v.position = {49, 0, 9};
  r.tick();
  CHECK(r.exec.last() == "moveto 100 0");
  r.v.position = {99, 0, 0};
  CHECK(r.tick() == features::Navigator::Status::Arrived);
  CHECK(r.bus.named("nav.arrived").size() == 1);
}

TEST_CASE("navigator: stuck climbs the ladder (hazard + replan, step aside, jump, recall) then fails") {
  Rig r;
  r.nav.go(100, 0, "test", r.v.position);
  for (int i = 0; i < 80 && r.nav.status() == features::Navigator::Status::Moving; ++i) r.tick(1000);  // never moves
  CHECK(r.named("nav.stuck", "step") == std::vector<std::string>{"replan", "step_aside", "jump", "recall"});
  CHECK(r.nav.hazards().size() == 1);
  CHECK(r.avoidSizes.back() == 1);  // the re-plan went around it
  CHECK(r.exec.count("jump") == 1);
  CHECK(r.exec.count("cast 167") == 1);
  CHECK(r.named("nav.recall", "result") == std::vector<std::string>{"still_here"});
  CHECK(r.nav.status() == features::Navigator::Status::Failed);
  CHECK_FALSE(r.nav.recallReady());
  auto s = r.nav.situation(r.v);
  CHECK(s.attempts.back() == "exhausted");
  CHECK(s.signal == "no_progress");
}

TEST_CASE("navigator: nothing moves while Portal da Cidade casts; a teleport re-plans from town") {
  Rig r;
  r.nav.go(100, 0, "test", r.v.position);
  for (int i = 0; i < 80 && r.exec.count("cast 167") == 0; ++i) r.tick(1000);
  REQUIRE(r.exec.count("cast 167") == 1);
  auto moves = r.exec.count("moveto");
  for (int i = 0; i < 10; ++i) r.tick(1000);
  CHECK(r.exec.count("moveto") == moves);
  r.v.position = {-40, 0, 0};  // town, which may be close by
  r.tick(6000);
  CHECK(r.named("nav.recall", "result") == std::vector<std::string>{"teleported"});
  r.tick(1000);
  CHECK(r.exec.last() == "moveto 50 10");
  CHECK(r.nav.status() == features::Navigator::Status::Moving);
}

TEST_CASE("navigator: an unplanned swim or a fall re-plans from where the character is") {
  Rig r;
  r.nav.go(100, 0, "test", r.v.position);
  r.tick();
  r.v.motion = game::Motion{0, 1, 0};  // in the water
  r.tick();
  CHECK(r.named("nav.stuck", "signal") == std::vector<std::string>{"swim"});
  r.v.motion = game::Motion{};
  r.v.position = {10, 0, 2};
  r.tick();
  r.v.position = {12, -8, 3};  // dropped 8 m
  r.tick();
  CHECK(r.named("nav.stuck", "signal").back() == "fell");
}

TEST_CASE("navigator: advisor answers are validated before they are executed") {
  Rig r;
  r.nav.go(100, 0, "test", r.v.position);
  for (int i = 0; i < 80 && r.nav.status() == features::Navigator::Status::Moving; ++i) r.tick(1000);
  REQUIRE(r.nav.status() == features::Navigator::Status::Failed);
  std::string why;
  CHECK_FALSE(r.nav.applyAdvice({"walk_to", 900, 0, 0, 0}, r.v, why));
  CHECK(why == "farther than 200 m");
  CHECK_FALSE(r.nav.applyAdvice({"recall", 0, 0, 0, 0}, r.v, why));  // still on cooldown
  CHECK_FALSE(r.nav.applyAdvice({"fly", 0, 0, 0, 0}, r.v, why));
  CHECK(r.nav.applyAdvice({"walk_to", 0, 30, 0, 0}, r.v, why));
  r.tick();
  CHECK(r.exec.last() == "moveto 0 30");
  CHECK(r.nav.status() == features::Navigator::Status::Moving);
  CHECK(r.bus.named("nav.advice_applied").size() == 4);
}

TEST_CASE("navigator: a far goal without teleports flies: takeoff, climb to 64 m, cruise, land") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(2000, 0, "fly", r.v.position);
  r.clock.advance(1000);
  CHECK(nav.tick(r.v) == features::Navigator::Status::Moving);
  CHECK(r.exec.last() == "takeoff");
  CHECK(r.bus.named("nav.fly_started").size() == 1);
  r.v.motion = game::Motion{0, 2, 0};
  r.clock.advance(2000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "hold 8");
  r.v.position = {0, 64, 0};
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "hold -1");
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "moveto 2000 0");
  r.v.position = {1996, 64, 0};
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "land");
  r.v.motion = game::Motion{0, 0, 0};
  r.v.position = {2000, 50, 0};
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(nav.status() == features::Navigator::Status::Moving);  // still falling to the ground
  r.v.position = {2000, 0, 0};
  r.clock.advance(1000);
  CHECK(nav.tick(r.v) == features::Navigator::Status::Arrived);
  CHECK(r.bus.named("nav.fly_landed").size() == 1);
  CHECK(r.bus.named("nav.arrived").size() == 1);
}

TEST_CASE("navigator: a refused takeoff falls back to walking (once it never left the ground)") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  r.exec.fly = false;
  nav.go(2000, 0, "fly", r.v.position);
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.bus.named("nav.fly_failed").empty());  // refused may mean "already flying": wait and see
  r.clock.advance(c.flight.takeoffTimeoutMs + 1);
  nav.tick(r.v);
  CHECK(r.bus.named("nav.fly_failed").size() == 1);
  CHECK(r.bus.named("nav.fly_landed").empty());
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.last().rfind("moveto", 0) == 0);
}

TEST_CASE("navigator: the advisor may start a flight when flight is allowed") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(100, 0, "test", r.v.position);
  for (int i = 0; i < 80 && nav.status() == features::Navigator::Status::Moving; ++i) {
    r.clock.advance(1000);
    nav.tick(r.v);
  }
  REQUIRE(nav.status() == features::Navigator::Status::Failed);
  std::string why;
  CHECK(nav.applyAdvice({"fly", 0, 0, 0, 0}, r.v, why));
  CHECK(r.exec.last() == "takeoff");
  CHECK(r.exec.count("takeoff") == 1);
  CHECK(nav.status() == features::Navigator::Status::Moving);
}

TEST_CASE("navigator: with an advisor connected a failed trip waits for advice, then times out") {
  Rig r;
  r.nav.setAdvisor(true);
  r.nav.go(100, 0, "test", r.v.position);
  for (int i = 0; i < 80 && r.nav.status() == features::Navigator::Status::Moving; ++i) r.tick(1000);
  REQUIRE(r.nav.status() == features::Navigator::Status::Advising);
  CHECK(r.nav.takeAdviceRequest());
  CHECK_FALSE(r.nav.takeAdviceRequest());
  CHECK(r.bus.named("nav.failed").empty());
  r.tick(91'000);
  CHECK(r.nav.status() == features::Navigator::Status::Failed);
  CHECK(r.named("nav.failed", "reason") == std::vector<std::string>{"no_advice"});
}

TEST_CASE("navigator: walking around something without closing in re-plans, without a hazard") {
  Rig r;
  r.nav.go(100, 0, "test", r.v.position);
  r.tick();
  for (int i = 0; i < 12; ++i) {
    r.v.position = {0, 0, static_cast<float>(i % 2 ? 10 : -10)};  // to and fro, never closer to (50, 10)
    r.tick(1000);
  }
  CHECK(r.nav.hazards().empty());
  CHECK(r.bus.named("nav.stuck").empty());
  CHECK(r.avoidSizes.size() >= 2);  // re-planned
}

TEST_CASE("navigator: a short slide is ridden out; a long one climbs the ladder one step at a time") {
  Rig r;
  r.nav.go(100, 0, "test", r.v.position);
  r.tick();
  r.v.motion = game::Motion{4, 0, 0};
  for (int i = 0; i < 3; ++i) r.tick(1000);
  CHECK(r.bus.named("nav.stuck").empty());
  for (int i = 0; i < 3; ++i) r.tick(1000);
  CHECK(r.named("nav.stuck", "signal") == std::vector<std::string>{"slide"});
}

namespace {
// Teleporter 7 at (10, 0) sends to waypoint 20 at (5000, 0).
game::TeleportNetwork teleNet() { return {{{7, 10, 0, {{20, 200, 1, 3}}}}, {{20, 5000, 0, 0}}}; }
features::TeleportContext teleCtx(bool withNpc) {
  features::TeleportContext c;
  c.valid = true;
  c.limits = {{20}, 1000, 10, {}};
  if (withNpc) c.npcs = {{0x80108d8e, 7, {10, 0, 0}}};
  return c;
}
}  // namespace

TEST_CASE("navigator: a far goal walks to the teleporter, greets, transmits, jumps, then walks on") {
  Rig r;
  auto net = teleNet();
  features::NavConfig c = Rig::cfg(&r);
  c.teleport.network = &net;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(5100, 0, "test", r.v.position);
  CHECK(nav.wantsTeleportContext());
  nav.setTeleportContext(teleCtx(true));
  r.clock.advance(1000);
  nav.tick(r.v);
  REQUIRE(r.bus.named("nav.teleport_planned").size() == 1);
  CHECK(r.exec.last() == "moveto 5 10");  // first leg of the plan to the teleporter
  r.v.position = {8, 0, 0};               // 2 m from it
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "stop");  // settles before greeting
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "hello " + std::to_string(0x80108d8eU));
  r.clock.advance(500);
  nav.tick(r.v);
  CHECK(r.exec.count("transmit") == 0);  // holds between hello and transmit
  r.clock.advance(2500);
  nav.tick(r.v);
  CHECK(r.exec.last() == "transmit 3");
  r.v.position = {5000, 0, 0};  // landed
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.bus.named("nav.teleported").size() == 1);
  r.clock.advance(3000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "moveto 2550 10");  // re-planned from the landing to the goal
  r.v.position = {5099, 0, 0};
  r.clock.advance(1000);
  CHECK(nav.tick(r.v) == features::Navigator::Status::Arrived);
}

TEST_CASE("navigator: near goals walk; a transmit without a jump is sent twice, then the far trip stops") {
  Rig r;
  auto net = teleNet();
  features::NavConfig c = Rig::cfg(&r);
  c.teleport.network = &net;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(300, 0, "near", r.v.position);
  nav.setTeleportContext(teleCtx(true));
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.bus.named("nav.teleport_planned").empty());

  nav.go(5100, 0, "far", r.v.position);
  r.v.position = {9, 0, 0};
  for (int i = 0; i < 60; ++i) r.clock.advance(1000), nav.tick(r.v);  // never jumps
  CHECK(r.exec.count("hello") == 2);
  CHECK(r.exec.count("transmit") == 2);
  auto f = r.bus.named("nav.teleport_failed");
  REQUIRE(f.size() == 1);
  CHECK(f[0].fields["reason"] == "no_jump");
  CHECK(nav.status() == features::Navigator::Status::Failed);  // no 5 km walk instead
  CHECK(r.named("nav.failed", "reason") == std::vector<std::string>{"teleport_failed"});
}

TEST_CASE("navigator: the teleporter's NPC never shows up: the far trip stops") {
  Rig r;
  auto net = teleNet();
  features::NavConfig c = Rig::cfg(&r);
  c.teleport.network = &net;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  r.v.position = {9, 0, 0};
  nav.go(5100, 0, "far", r.v.position);
  nav.setTeleportContext(teleCtx(false));
  for (int i = 0; i < 15; ++i) r.clock.advance(1000), nav.tick(r.v);
  auto f = r.bus.named("nav.teleport_failed");
  REQUIRE(f.size() == 1);
  CHECK(f[0].fields["reason"] == "npc_not_found");
  CHECK(r.exec.count("hello") == 0);
  CHECK(nav.status() == features::Navigator::Status::Failed);
}

TEST_CASE("navigator: forceFly takes off for a short hop; a stalled climb clears toward the goal, then climbs again") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(20, 0, "tk", r.v.position, true);  // 20 m: far below flyMinWalkM
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "takeoff");
  r.v.motion = game::Motion{0, 2, 0};
  r.clock.advance(2000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "hold 8");
  r.clock.advance(7000);  // a roof above: no height
  nav.tick(r.v);
  CHECK(r.exec.last() == "moveto 20 0");
  CHECK(r.named("nav.stuck", "step") == std::vector<std::string>{"fly_clear"});
  r.clock.advance(3000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "hold 8");  // climbing again
  CHECK(r.bus.named("nav.fly_failed").empty());
  r.v.position = {5, 64, 0};
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "hold -1");  // cruise
}

TEST_CASE("navigator: the climb fails after the clears run out") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(2000, 0, "fly", r.v.position);
  r.clock.advance(1000);
  nav.tick(r.v);
  r.v.motion = game::Motion{0, 2, 0};
  for (int i = 0; i < 40 && r.bus.named("nav.fly_failed").empty(); ++i) {
    r.clock.advance(1000);
    nav.tick(r.v);
  }
  CHECK(r.named("nav.stuck", "step") == std::vector<std::string>{"fly_clear", "fly_clear"});
  REQUIRE(r.bus.named("nav.fly_failed").size() == 1);
  CHECK(r.bus.named("nav.fly_failed")[0].fields["reason"] == "climb_stalled");
}

TEST_CASE("navigator: cancelling a flight lands instead of leaving the character in the air") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(2000, 0, "fly", r.v.position);
  r.clock.advance(1000);
  nav.tick(r.v);
  r.v.motion = game::Motion{0, 2, 0};
  r.clock.advance(2000);
  nav.tick(r.v);
  CHECK(nav.flying());
  nav.cancel();
  CHECK(r.exec.last() == "land");
  CHECK_FALSE(nav.flying());
  nav.cancel();  // not flying any more: no second toggle
  CHECK(r.exec.last() == "land");
}

TEST_CASE("navigator: a flight with arriveM cruises right over the goal before it lands") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(2000, 0, "fly", r.v.position, true, 1.5);
  r.clock.advance(1000);
  nav.tick(r.v);
  r.v.motion = game::Motion{0, 2, 0};
  r.clock.advance(2000);
  nav.tick(r.v);
  r.v.position = {0, 64, 0};
  r.clock.advance(1000);
  nav.tick(r.v);
  r.v.position = {1994, 64, 0};  // within the default 8 m: still cruising
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.last() != "land");
  r.v.position = {1999, 64, 0};
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "land");
}

TEST_CASE("navigator: a takeoff from under water swims up and retries until airborne") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  r.v.motion = game::Motion{0, 1, 0};  // swimming
  nav.go(2000, 0, "fly", r.v.position, true);
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.count("takeoff") == 1);
  r.clock.advance(1000);
  nav.tick(r.v);
  CHECK(r.exec.last() == "hold 8");  // swim up
  r.clock.advance(1600);
  nav.tick(r.v);
  CHECK(r.exec.count("takeoff") == 2);
  r.v.motion = game::Motion{0, 2, 0};  // at the surface: airborne
  r.clock.advance(2000);
  nav.tick(r.v);
  CHECK(r.bus.named("nav.fly_failed").empty());
  CHECK(r.exec.last() == "hold 8");  // climbing
}

TEST_CASE("navigator: landAtEnd false arrives in the air and stays flying") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  r.exec.fly = true;
  nav.go(100, 0, "route", r.v.position, true, 20, 0, 0, false);
  nav.tick(r.v);
  r.v.motion = game::Motion{3, 2, 0};
  for (int i = 0; i < 5; ++i) {
    r.clock.advance(1000);
    nav.tick(r.v);
  }
  r.v.position.y = 200;  // at cruise height
  nav.tick(r.v);
  r.v.position.x = 90;  // within 20 m
  r.clock.advance(500);
  CHECK(nav.tick(r.v) == features::Navigator::Status::Arrived);
  CHECK(std::find(r.exec.log.begin(), r.exec.log.end(), "land") == r.exec.log.end());
}

TEST_CASE("navigator: already above the cruise height, a flight comes down to it first") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  r.exec.fly = true;
  r.v.position.y = 600;
  r.v.motion = game::Motion{3, 2, 230};
  nav.go(300, 0, "route", r.v.position, true, 20, 290, 0, false);
  for (int i = 0; i < 3; ++i) {
    r.clock.advance(1000);
    nav.tick(r.v);
  }
  CHECK(r.exec.last() == "hold 9");
  r.v.position.y = 290.5f;
  r.clock.advance(500);
  nav.tick(r.v);
  r.clock.advance(500);
  nav.tick(r.v);
  CHECK(r.exec.last().rfind("moveto 300", 0) == 0);
}

TEST_CASE("navigator: blocked in the cruise (a hill ahead) climbs higher before failing") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  r.exec.fly = true;
  nav.go(500, 0, "route", r.v.position, true, 20, 60, 0, false);
  nav.tick(r.v);
  r.v.motion = game::Motion{3, 2, 0};
  r.clock.advance(2000);
  nav.tick(r.v);
  r.v.position.y = 60;
  r.clock.advance(500);
  nav.tick(r.v);  // cruise
  r.clock.advance(c.flight.progressMs + 1000);
  nav.tick(r.v);  // no progress
  CHECK(r.bus.named("nav.fly_failed").empty());
  CHECK(r.exec.last() == "hold 8");
}

TEST_CASE("navigator: already in the air, a flight climbs at once, without the takeoff wait") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  r.exec.fly = true;
  r.v.motion = game::Motion{3, 2, 0};
  nav.go(300, 0, "route", r.v.position, true, 20, 290, 0, false);
  nav.tick(r.v);  // starts the flight
  r.clock.advance(20);
  nav.tick(r.v);
  CHECK(r.exec.last() == "hold 8");
}

namespace {
void rampFlight(Rig& r, features::Navigator& nav) {
  r.exec.fly = true;
  r.v.motion = game::Motion{3, 2, 0};
  nav.go(300, 0, "route", r.v.position, true, 20, 100, 0, false);
  nav.setRamp(platform::Vec3{150, 110, 0});
  nav.tick(r.v);  // starts the flight
  r.clock.advance(20);
  nav.tick(r.v);
}
}  // namespace

TEST_CASE("navigator: climbs along the ramp, then cruises without a stop") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  rampFlight(r, nav);
  CHECK(r.exec.last() == "flyto 150 110 0");
  r.v.position.y = 99.5F;
  r.clock.advance(1000);
  nav.tick(r.v);
  nav.tick(r.v);
  CHECK(r.exec.last() == "moveto 300 0");
  CHECK(r.exec.count("hold") == 0);
}

TEST_CASE("navigator: a ramp that gains no height, or is not supported, climbs straight up") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  rampFlight(r, nav);
  r.clock.advance(c.flight.rampStallMs + 100);
  nav.tick(r.v);
  CHECK(r.exec.last() == "hold 8");
  Rig old;
  old.exec.climbAlong = false;
  features::Navigator nav2(c, old.exec, old.bus, old.clock);
  rampFlight(old, nav2);
  CHECK(old.exec.last() == "hold 8");
}

TEST_CASE("navigator: a flight landed beside a roof walks the last metres") {
  Rig r;
  auto cfg = Rig::cfg(&r);
  cfg.allowFly = true;
  cfg.shapeFlight = [](features::FlightPlan& plan, const platform::Vec3&) {
    plan.goal.x -= 20;
    plan.cruiseY = 90;
  };
  features::Navigator nav(cfg, r.exec, r.bus, r.clock);
  nav.go(2000, 0, "test", r.v.position);
  auto tick = [&](platform::Vec3 at, int env, std::int64_t ms = 1000) {
    r.clock.advance(ms);
    return nav.tick({at, game::Motion{0, env, 0}});
  };
  tick({0, 0, 0}, 0);
  CHECK(nav.flying());
  tick({0, 5, 0}, 2, 2000);
  tick({0, 90, 0}, 2);
  tick({1979, 90, 0}, 2);
  tick({1979, 0, 0}, 0);
  CHECK_FALSE(nav.flying());
  CHECK(nav.status() == features::Navigator::Status::Moving);  // not there yet
  CHECK(tick({1999, 0, 0}, 0) == features::Navigator::Status::Arrived);
}
