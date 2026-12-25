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
  bool searching = false;  // the plan is not there yet
  std::vector<float> askedFrom;
  features::Navigator nav;
  features::NavView v;

  static features::NavConfig cfg(Rig* self) {
    features::NavConfig c;
    c.plan = [self](float ax, float, float bx, float bz,
                    const std::vector<game::Hazard>& avoid) -> std::optional<std::vector<features::NavLeg>> {
      self->askedFrom.push_back(ax);
      if (self->searching) return std::nullopt;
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

TEST_CASE("navigator: stuck climbs the ladder (back off, aside, jump, wider aside, recall) then fails") {
  Rig r;
  r.nav.go(100, 0, "test", r.v.position);
  int s = 0;
  for (; s < 80 && r.exec.count("cast 167") == 0; ++s) r.tick(1000);  // never moves
  CHECK(s <= 35);
  for (int i = 0; i < 80 && r.nav.status() == features::Navigator::Status::Moving; ++i) r.tick(1000);
  CHECK(r.named("nav.stuck", "step") == std::vector<std::string>{"back_off", "step_aside", "step_aside", "jump", "step_aside",
                                                                 "step_aside", "step_aside", "step_aside", "recall"});
  REQUIRE(r.nav.hazards().size() == 1);  // every hit grew the same one
  CHECK(r.nav.hazards()[0].r > 5);
  CHECK(r.exec.count("jump") == 1);
  CHECK(r.exec.count("cast 167") == 1);
  CHECK(r.named("nav.recall", "result") == std::vector<std::string>{"still_here"});
  CHECK(r.nav.status() == features::Navigator::Status::Failed);
  CHECK(r.nav.failure() == "blocked");
  CHECK_FALSE(r.nav.recallReady());
  auto at = r.nav.situation(r.v);
  CHECK(at.attempts.back() == "exhausted");
  CHECK(at.signal == "no_progress");
}

TEST_CASE("navigator: backs off the way it came, then plans again round the place") {
  Rig r;
  r.nav.go(100, 0, "test", r.v.position);
  for (float x = 0; x <= 30; x += 3) r.v.position = {x, 0, 2}, r.tick(500);
  auto plans = r.avoidSizes.size();
  for (int i = 0; i < 10 && r.bus.named("nav.stuck").empty(); ++i) r.tick(500);
  CHECK(r.named("nav.stuck", "step") == std::vector<std::string>{"back_off"});
  r.tick(100);
  CHECK(r.exec.last() == "moveto 21 2");
  r.v.position = {21, 0, 2};
  r.tick(500);
  CHECK(r.avoidSizes.size() == plans + 1);
  CHECK(r.avoidSizes.back() == 1);
}

TEST_CASE("navigator: jittering at one place for 40 s is blocked; nobody is asked on a trip without advice") {
  Rig r;
  r.nav.setAdvisor(true);
  r.nav.go(100, 0, "go", r.v.position);
  r.nav.noAdvice();
  r.nav.allowTeleports(false);
  int s = 0;
  for (; s < 200 && r.nav.status() == features::Navigator::Status::Moving; ++s) {
    if (s % 6 == 0) r.v.position = {s % 12 ? 5.0F : 0.0F, 0, s % 24 < 12 ? 6.0F : -6.0F};
    r.tick(1000);
  }
  CHECK(r.nav.status() == features::Navigator::Status::Failed);
  CHECK(r.nav.failure() == "blocked");
  CHECK(s <= 50);
}

TEST_CASE("navigator: a trip without a stuck leaves a trail; one that gets stuck follows it") {
  Rig r;
  r.nav.go(100, 0, "test", r.v.position);
  for (float x = 0; x <= 48; x += 4) r.v.position = {x, 0, x / 5}, r.tick(500);
  for (float x = 52; x <= 100; x += 4) r.v.position = {x, 0, (100 - x) / 5}, r.tick(500);
  REQUIRE(r.nav.status() == features::Navigator::Status::Arrived);
  REQUIRE(r.nav.trails().all().size() == 1);
  CHECK(r.nav.takeTrailsChanged());

  r.v.position = {0, 0, 0};
  r.nav.go(100, 0, "test", r.v.position);
  r.tick();
  CHECK(r.exec.last() == "moveto 50 10");
  for (int i = 0; i < 10 && r.bus.named("nav.stuck").empty(); ++i) r.tick(1000);
  r.v.position = {-8, 0, -2};  // backed off
  r.tick(500);
  CHECK(r.bus.named("nav.trail_followed").size() == 1);
  CHECK(r.nav.status() == features::Navigator::Status::Moving);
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

TEST_CASE("navigator: to and fro before a wall is a stuck the second time, though each new plan has a leg reached at once") {
  // 346,241, both WBs on 2026-12-24: 3 m up and down a slope for a minute, every re-plan starting under their feet.
  Rig r;
  r.v.position = {48, 0, 10};
  r.nav.go(100, 0, "test", r.v.position);
  int s = 0;
  for (; s < 60 && r.bus.named("nav.stuck").empty(); ++s) {
    r.v.position = {s % 4 < 2 ? 48.0F : 52.5F, 0, 10};
    r.tick(1000);
  }
  CHECK(s <= 20);
  CHECK(r.nav.hazards().size() == 1);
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
  CHECK(r.exec.count("command Win_NPC IDCANCEL") == 1);  // left open, it holds the character where it landed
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

TEST_CASE("navigator: slid out of the teleporter's reach, it closes in before the second try") {
  Rig r;
  auto net = teleNet();
  features::NavConfig c = Rig::cfg(&r);
  c.teleport.network = &net;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(5100, 0, "far", r.v.position);
  nav.setTeleportContext(teleCtx(true));
  r.v.position = {8, 0, 0};
  auto ticks = [&](int n) {
    for (int i = 0; i < n; ++i) r.clock.advance(1000), nav.tick(r.v);
  };
  for (int i = 0; i < 20 && r.exec.count("transmit") == 0; ++i) ticks(1);
  REQUIRE(r.exec.count("transmit") == 1);
  r.v.position = {17, 0, 0};  // 7 m off, no jump
  ticks(18);
  CHECK(r.exec.count("hello") == 1);
  r.v.position = {8, 0, 0};
  ticks(6);
  CHECK(r.exec.count("hello") == 2);
  CHECK(r.exec.count("transmit") == 2);
}

TEST_CASE("navigator: stuck beside a teleporter, no obstacle it learns covers the NPC") {
  Rig r;
  auto net = teleNet();
  features::NavConfig c = Rig::cfg(&r);
  c.teleport.network = &net;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(5100, 0, "far", r.v.position);
  nav.setTeleportContext(teleCtx(true));
  r.v.position = {17, 0, 0};  // 7 m off, something in the way
  for (int i = 0; i < 40; ++i) r.clock.advance(1000), nav.tick(r.v);
  CHECK_FALSE(r.bus.named("nav.stuck").empty());
  for (const auto& h : nav.hazards()) CHECK(std::hypot(h.x - 10, h.z) > h.r);

  nav.go(5100, 0, "far", {30, 0, 0});
  nav.setTeleportContext(teleCtx(true));
  r.v.position = {30, 0, 0};  // 20 m off: a pillar half way is learned
  for (int i = 0; i < 40; ++i) r.clock.advance(1000), nav.tick(r.v);
  CHECK_FALSE(nav.hazards().empty());
  for (const auto& h : nav.hazards()) CHECK(std::hypot(h.x - 10, h.z) > h.r);
}

TEST_CASE("navigator: held a few metres from its goal, no obstacle it learns covers the goal") {
  Rig r;
  r.nav.go(7, 0, "go", r.v.position);
  for (int i = 0; i < 60; ++i) r.tick(1000);
  CHECK_FALSE(r.bus.named("nav.stuck").empty());
  for (const auto& h : r.nav.hazards()) CHECK(std::hypot(h.x - 7, h.z) > h.r);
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

TEST_CASE("navigator: standing still on an island in the sky is a landing, though the terrain is far below") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(2000, 0, "fly", r.v.position);
  auto at = [&](platform::Vec3 p, int env) {
    r.v.position = p;
    r.v.motion = game::Motion{0, env, 0};
    r.clock.advance(1000);
    return nav.tick(r.v);
  };
  at({0, 0, 0}, 0);
  at({0, 0, 0}, 2);
  at({0, 0, 0}, 2);
  at({0, 64, 0}, 2);
  at({0, 64, 0}, 2);
  at({1996, 64, 0}, 2);
  REQUIRE(r.exec.last() == "land");
  for (float y : {58.F, 52.F, 46.F, 40.F}) CHECK(at({2000, y, 0}, 0) == features::Navigator::Status::Moving);
  for (int i = 0; i < 4; ++i) at({2000, 40, 0}, 0);
  CHECK(nav.status() == features::Navigator::Status::Arrived);
  CHECK(r.bus.named("nav.fly_failed").empty());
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

TEST_CASE("navigator: keepClear climbs when the ground comes close, and soon when it stands still") {
  Rig r;
  features::NavConfig c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(500, 0, "quest", r.v.position, true, 0, 45);
  nav.keepClear(22);
  auto at = [&](float x, float y, float ground, std::int64_t ms) {
    r.v.position = {x, y, 0};
    r.v.motion = game::Motion{3, 2, ground};
    r.clock.advance(ms);
    nav.tick(r.v);
  };
  nav.tick(r.v);
  at(0, 0, 0, 2000);
  at(0, 45, 0, 500);  // cruise
  at(50, 45, 10, 1000);
  CHECK(r.exec.last().starts_with("moveto"));
  at(100, 45, 24, 1000);  // a hill: 21 m left
  CHECK(r.exec.last() == "hold 8");
  at(100, 75, 24, 1000);
  CHECK(r.exec.last() == "hold -1");
  at(100, 75, 24, 1000);
  at(100, 75, 24, 5500);
  CHECK(r.exec.last() == "hold 8");
  CHECK(r.named("nav.stuck", "signal") == std::vector<std::string>{"low", "no_progress"});
}

TEST_CASE("navigator: a trip to be flown plans the ground only when it is walked after all") {
  Rig r;
  auto c = Rig::cfg(&r);
  c.allowFly = true;
  features::Navigator nav(c, r.exec, r.bus, r.clock);
  nav.go(5000, 0, "test", r.v.position);
  CHECK(r.avoidSizes.empty());
  CHECK(r.bus.named("nav.started")[0].fields["planner"] == "later");
  nav.walkOnly();
  r.clock.advance(250);
  nav.tick(r.v);
  CHECK(r.avoidSizes.size() == 1);
  CHECK(r.exec.last() == "moveto 2500 10");
}

TEST_CASE("navigator: stands while the plan is searched, then walks it") {
  Rig r;
  r.searching = true;
  r.nav.go(100, 0, "test", r.v.position);
  for (int i = 0; i < 60; ++i) CHECK(r.tick() == features::Navigator::Status::Moving);  // no stuck, no failure
  CHECK(r.exec.log.empty());
  CHECK(r.bus.named("nav.stuck").empty());
  r.v.position = {5, 0, 0};
  r.tick();
  CHECK(r.askedFrom.back() == 0);  // the same question: the search goes on
  r.v.position = {30, 0, 0};
  r.tick();
  CHECK(r.askedFrom.back() == 30);  // slid away: from here
  r.searching = false;
  r.tick();
  CHECK(r.exec.last() == "moveto 50 10");
  // Stuck on the way: the new plan is searched too, and no order goes out without it.
  r.searching = true;
  for (int i = 0; i < 10 && r.bus.named("nav.stuck").empty(); ++i) r.tick();
  r.tick();
  r.v.position = {23, 0, -4};  // backed off
  auto orders = r.exec.count("moveto");
  for (int i = 0; i < 40; ++i) r.tick();
  CHECK(r.nav.status() == features::Navigator::Status::Moving);
  CHECK(r.exec.count("moveto") == orders);
  r.nav.cancel();
  CHECK(r.tick() == features::Navigator::Status::Idle);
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

TEST_CASE("navigator: a swimmer goes ashore before the takeoff; with no way there it tries from the water") {
  Rig r;
  auto cfg = Rig::cfg(&r);
  cfg.allowFly = true;
  cfg.launchSpot = [](const platform::Vec3&, const platform::Vec3&, bool swimming) {
    return swimming ? std::optional(features::LaunchSpot{{30, 0, 0}, "water"}) : std::nullopt;
  };
  cfg.plan = [](float, float, float bx, float bz, const std::vector<game::Hazard>&) {
    return std::vector<features::NavLeg>{{bx, bz, true}};
  };
  features::Navigator nav(cfg, r.exec, r.bus, r.clock);
  auto tick = [&](platform::Vec3 at, int env) {
    r.clock.advance(1000);
    return nav.tick({at, game::Motion{0, env, 0}});
  };
  nav.go(2000, 0, "test", {0, 0, 0}, true);
  tick({0, 0, 0}, 1);
  tick({10, 0, 0}, 1);
  CHECK(r.exec.last() == "moveto 30 0");
  CHECK(r.exec.count("takeoff") == 0);
  CHECK(r.bus.named("nav.fly_launch").size() == 1);
  CHECK(tick({29, 0, 0}, 0) == features::Navigator::Status::Moving);
  CHECK(nav.flying());
  CHECK(r.exec.count("takeoff") == 1);
  CHECK(nav.destination().x == 2000);

  r.exec.log.clear();
  nav.cancel();
  nav.go(2000, 0, "test", {0, 0, 0}, true);
  for (int i = 0; i < 100 && !nav.flying(); ++i) tick({0, 0, 0}, 1);  // held by something
  CHECK(nav.flying());
  CHECK(r.exec.count("cast") == 0);  // never the Portal da Cidade for this
  CHECK(nav.status() == features::Navigator::Status::Moving);
}

TEST_CASE("navigator: a climb of 400 m is given the time it takes") {
  Rig r;
  auto cfg = Rig::cfg(&r);
  cfg.allowFly = true;
  cfg.shapeFlight = [](features::FlightPlan& plan, const platform::Vec3&) { plan.cruiseY = 400; };
  features::Navigator nav(cfg, r.exec, r.bus, r.clock);
  nav.go(2000, 0, "test", {0, 0, 0});
  float y = 0;
  auto tick = [&](int env) {
    r.clock.advance(1000);
    nav.tick({{0, y, 0}, game::Motion{0, env, 0}});
  };
  tick(0), tick(2), tick(2);
  for (; y < 400; y += 5) tick(2);
  tick(2);
  CHECK(r.bus.named("nav.fly_failed").empty());
  CHECK(nav.flying());
}
