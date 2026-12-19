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
