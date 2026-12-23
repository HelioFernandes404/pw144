#include "fakes.h"
#include "features/rush_flight.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::RushFlight;

namespace {

struct RushRig {
  test::FakeExecutor exec;
  observability::RecordingBus bus;
  platform::FakeClock clock;
  RushFlight rush{200, exec, bus, clock};
  game::RushFly s{true, false, 7.5F, 0, 48'000, 600};
  platform::Vec3 at{0, 250, 0};
  bool moving = true, answers = true;

  // Flies ms with the Mine leftM away; the server answers within a tick, and the charge burns.
  void fly(double leftM, std::int64_t ms, const char* idle = "near") {
    for (std::int64_t t = 0; t < ms; t += 100) {
      clock.advance(100);
      if (moving) at.x += 0.8F;
      if (s.on) s.chargeMs -= 100;
      s.cooldownMs = std::max(0, s.cooldownMs - 100);
      auto sent = exec.log.size();
      rush.tick({s, at, leftM, idle});
      if (!answers || exec.log.size() == sent) continue;
      bool on = exec.last() == "rush on";
      if (on && !s.on) s.cooldownMs = 20'000;
      s.on = on;
    }
  }
  nlohmann::json event(std::size_t i) const { return bus.named("route.rush").at(i).fields; }
};

}  // namespace

TEST_CASE("rush: on for a long leg, off before the Mine, and the charge used is told") {
  RushRig r;
  r.fly(190, 2000);
  CHECK(r.exec.log.empty());  // too short
  r.fly(250, 5000);
  CHECK(r.exec.log == std::vector<std::string>{"rush on"});
  CHECK(r.rush.ours());
  r.fly(60, 1000);
  CHECK(r.s.on);  // the leg gets shorter, not the wish
  r.fly(20, 1000);
  CHECK(r.exec.last() == "rush off");
  CHECK_FALSE(r.s.on);
  CHECK_FALSE(r.rush.ours());
  REQUIRE(r.bus.named("route.rush").size() == 2);
  CHECK(r.event(0)["reason"] == "far");
  CHECK(r.event(1)["reason"] == "near");
  CHECK(r.event(1)["used_s"].get<double>() > 5);
  r.fly(400, 5000);
  CHECK(r.exec.count("rush on") == 1);  // 20 s from the last time
  r.fly(400, 12'000);
  CHECK(r.exec.count("rush on") == 2);
}

TEST_CASE("rush: off when it hovers, gathers, pauses or stops") {
  RushRig r;
  r.fly(300, 1000);
  REQUIRE(r.s.on);
  SECTION("hovering far from the Mine") {
    r.moving = false;
    r.fly(300, 2500);
    CHECK(r.event(1)["reason"] == "still");
    r.fly(300, 30'000);
    CHECK(r.exec.count("rush on") == 1);  // not on again while it stands
  }
  SECTION("the gather began") {
    r.fly(0, 2500, "gathering");
    CHECK(r.event(1)["reason"] == "gathering");
  }
  SECTION("a Challenge") {
    r.fly(0, 2500, "paused");
    CHECK(r.event(1)["reason"] == "paused");
  }
  CHECK_FALSE(r.s.on);
}

TEST_CASE("rush: a tick without a Mine, between two, does not switch it off") {
  RushRig r;
  r.fly(300, 3000);
  r.fly(0, 200);
  r.fly(300, 3000);
  CHECK(r.s.on);
  CHECK(r.exec.log.size() == 1);
}

TEST_CASE("rush: never without charge, on the ground, or when the minimum is 0") {
  RushRig r;
  r.s.chargeMs = 4000;
  r.fly(500, 5000);
  r.s.chargeMs = 48'000;
  r.s.flying = false;
  r.fly(500, 5000);
  CHECK(r.exec.log.empty());
  r.s.flying = true;
  RushFlight never(0, r.exec, r.bus, r.clock);
  never.tick({r.s, r.at, 500, "near"});
  CHECK(r.exec.log.empty());
}

TEST_CASE("rush: refused by the server, it rests a minute; an off not followed is sent again") {
  RushRig r;
  r.answers = false;
  r.fly(500, 20'000);
  CHECK(r.exec.count("rush on") == 2);
  REQUIRE(r.bus.named("route.rush").size() == 1);
  CHECK(r.event(0)["reason"] == "refused");
  r.fly(500, 60'000);
  CHECK(r.exec.count("rush on") > 2);
  r.s.on = true;  // late
  auto before = r.exec.count("rush off");
  r.fly(10, 5000);
  CHECK(r.exec.count("rush off") >= before + 3);
}

TEST_CASE("rush: the end of the charge is told, and the user's own switch is not ours") {
  RushRig r;
  r.fly(500, 1000);
  r.s.on = false;
  r.s.chargeMs = 410;
  r.fly(500, 500);
  CHECK(r.event(1)["reason"] == "no_charge");
  r.s.on = true;
  r.fly(500, 200);
  CHECK(r.event(2)["reason"] == "by_hand");
  CHECK_FALSE(r.rush.ours());
}

TEST_CASE("rush: refused it used no charge; asked for and stopped at once, it is still ours to switch off") {
  RushRig r;
  r.answers = false;
  r.fly(250, 2000);
  CHECK(r.rush.ours());  // no answer yet
  r.s.on = true;         // it comes after the Route stopped
  r.answers = true;
  r.fly(0, 3000, "stopped");
  CHECK(r.exec.last() == "rush off");
  CHECK_FALSE(r.rush.ours());

  RushRig no;
  no.answers = false;
  no.fly(250, 6000);
  REQUIRE(no.bus.named("route.rush").size() == 1);
  CHECK(no.event(0)["reason"] == "refused");
  CHECK(no.event(0)["used_s"] == 0);
}
