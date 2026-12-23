// The mount: getting on and off, its water, and the Navigator's trips on it.
#include "fakes.h"
#include "features/navigator.h"
#include "features/rider.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::NavLeg;
using Status = features::Navigator::Status;

namespace {

constexpr std::uint32_t kWater = 8796;

struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::RiderConfig config{.ride = true, .feed = true};
  std::unique_ptr<features::Rider> rider;
  std::unique_ptr<features::Navigator> nav;
  std::optional<std::vector<NavLeg>> route;  // nullopt: still searching
  bool allowFly = true, deck = false;
  bool answers = true;  // the server does what is asked
  features::RiderView view;
  features::NavView v{{0, 0, 0}, game::Motion{}};

  Rig() {
    view.mount = game::Mount{.slot = 0, .species = 66212, .name = "Cavalo Inicial", .loyalty = 8};
    view.items = {{4, kWater, 99, 0}};
    view.flyMps = 5.2;
    build();
  }
  void build() {
    rider = std::make_unique<features::Rider>(config, exec, bus, clock);
    features::NavConfig c;
    c.allowFly = allowFly;
    c.rider = rider.get();
    c.plan = [this](float, float, float, float, const auto&) { return route; };
    c.groundGoal = [this](const platform::Vec3&) { return !deck; };
    nav = std::make_unique<features::Navigator>(c, exec, bus, clock);
  }
  void serve() {
    if (!answers) return;
    if (exec.last().rfind("mount", 0) == 0) view.mount->ridden = true;
    if (exec.last() == "dismount") view.mount->ridden = false;
  }
  Status tick(std::int64_t ms = 500) {
    clock.advance(ms);
    serve();
    rider->see(view);
    auto s = nav->tick(v);
    rider->tick(false);
    return s;
  }
  void idle(std::int64_t ms = 500) {
    clock.advance(ms);
    rider->see(view);
    rider->tick(false);
  }
  void ticks(int n) {
    for (int i = 0; i < n; ++i) tick();
  }
  std::string choice() const {
    auto e = bus.named("nav.ride_choice");
    return e.empty() ? "" : e.back().fields["by"].get<std::string>();
  }
};

}  // namespace

TEST_CASE("mount: water when hungry, one at a time, then none until it reads 0") {
  Rig r;
  r.idle();
  CHECK(r.exec.count("useitem") == 0);  // fed
  r.view.mount->hunger = 1;
  r.idle();
  CHECK(r.exec.count("useitem") == 0);  // in the corral: the Client would refuse
  r.view.mount->ridden = true;
  r.idle();
  CHECK(r.exec.last() == "useitem 4");
  for (int i = 0; i < 20; ++i) r.idle();
  CHECK(r.exec.count("useitem") == 1);
  r.view.mount->hunger = 0;  // live, account 4: 1 -> 0, loyalty 7 -> 15, 99 -> 98
  r.view.mount->loyalty = 15;
  r.view.items->front().count = 98;
  r.idle();
  REQUIRE(r.bus.named("mount.fed").size() == 1);
  CHECK(r.bus.named("mount.fed")[0].fields["left"] == 98);
  CHECK(r.bus.named("mount.fed")[0].fields["loyalty"] == 15);
  r.view.mount->hunger = 1;
  r.idle();
  CHECK(r.exec.count("useitem") == 2);
}

TEST_CASE("mount: the fed state is seen without the bag, so every hunger gets its water") {
  Rig r;  // live: the bag is read only while hungry; the tries never went back to 0 and it starved after 3
  r.view.mount->ridden = true;
  auto items = r.view.items;
  for (int i = 1; i <= 6; ++i) {
    r.view.mount->hunger = 1;
    r.view.items = items;
    r.idle(300'000);
    CHECK(r.exec.count("useitem") == i);
    r.view.mount->hunger = 0;
    r.view.items.reset();
    r.idle();
  }
  CHECK(r.bus.named("mount.fed").size() == 6);
  CHECK(r.bus.named("mount.feed_failed").empty());
}

TEST_CASE("mount: water that does nothing is given 3 times at most") {
  Rig r;
  r.view.mount->hunger = 1;
  r.view.mount->ridden = true;
  for (int i = 0; i < 1000; ++i) r.idle(1000);
  CHECK(r.exec.count("useitem") == 3);
  CHECK(r.bus.named("mount.feed_failed").size() == 1);
}

TEST_CASE("mount: no water left is said once; its cooldown is waited for; off = never") {
  Rig r;
  r.view.mount->hunger = 2;
  r.view.mount->ridden = true;
  r.view.items->clear();
  for (int i = 0; i < 5; ++i) r.idle();
  CHECK(r.bus.named("mount.food_out").size() == 1);
  r.view.items = {{7, kWater, 1, 0}};
  r.view.mount->foodCooldownMs = 900;
  r.idle();
  CHECK(r.exec.count("useitem") == 0);
  r.view.mount->foodCooldownMs = 0;
  r.idle();
  CHECK(r.exec.last() == "useitem 7");
  r.config.feed = false;
  r.build();
  r.exec.log.clear();
  for (int i = 0; i < 200; ++i) r.idle(1000);
  CHECK(r.exec.log.empty());
}

TEST_CASE("mount: a fight takes the character off it") {
  Rig r;
  r.view.mount->ridden = true;
  r.rider->see(r.view);
  r.rider->tick(true);
  CHECK(r.exec.last() == "dismount");
}

TEST_CASE("ride: a trip that would fly goes by ground when that is faster, and gets off at the end") {
  Rig r;
  r.route = std::vector<NavLeg>{{150, 0, false}, {300, 0, false}};
  r.nav->go(300, 0, "quest", r.v.position, true, 0, 45);
  r.nav->keepClear(22);
  r.nav->rideIfFaster(0);
  r.tick();
  CHECK(r.choice() == "mount");  // 300 / 8 + 6 s against 3 + (300 + 90) / 5.2
  CHECK(r.exec.last() == "mount 0");
  CHECK(r.exec.count("moveto") == 0);  // it stands while it gets on
  r.tick();
  CHECK(r.exec.last() == "moveto 150 0");
  CHECK(r.bus.named("mount.riding").size() == 1);
  r.v.position = {299, 0, 0};
  CHECK(r.tick() == Status::Moving);
  CHECK(r.exec.last() == "dismount");
  CHECK(r.tick() == Status::Arrived);
  CHECK(r.exec.count("takeoff") == 0);
}

TEST_CASE("ride: flies when the way round is long, wet, unknown, never found, or the goal is a deck") {
  Rig r;
  std::vector<std::optional<std::vector<NavLeg>>> routes{std::vector<NavLeg>{{0, 900, false}, {300, 0, false}},
                                                         std::vector<NavLeg>{{150, 0, true}, {300, 0, false}},
                                                         std::vector<NavLeg>{}, std::nullopt};
  for (const auto& route : routes) {
    r.route = route;
    r.exec.log.clear();
    r.build();
    r.nav->go(300, 0, "quest", r.v.position, true, 0, 45);
    r.nav->rideIfFaster(0);
    for (int i = 0; i < 40 && r.exec.count("takeoff") == 0; ++i) r.tick();
    CHECK(r.choice() == "air");
    CHECK(r.exec.count("takeoff") == 1);
    CHECK(r.exec.count("mount") == 0);
  }
  r.route = std::vector<NavLeg>{{300, 0, false}};
  r.deck = true;
  r.exec.log.clear();
  r.build();
  r.nav->go(300, 0, "quest", r.v.position, true, 0, 45);
  r.nav->rideIfFaster(60);
  r.ticks(2);
  CHECK(r.exec.count("takeoff") == 1);
}

TEST_CASE("ride: a flight asked for as such is not replaced, and leaves the mount first") {
  Rig r;
  r.route = std::vector<NavLeg>{{300, 0, false}};
  r.view.mount->ridden = true;
  r.nav->go(300, 0, "tk", r.v.position, true, 0, 45);
  r.tick();
  CHECK(r.exec.log == std::vector<std::string>{"dismount"});
  r.tick();
  CHECK(r.exec.last() == "takeoff");
}

TEST_CASE("ride: an unanswered mount is dropped and the trip flies after all") {
  Rig r;
  r.answers = false;
  r.route = std::vector<NavLeg>{{300, 0, false}};
  r.nav->go(300, 0, "quest", r.v.position, true, 0, 45);
  r.nav->rideIfFaster(0);
  for (int i = 0; i < 400 && r.exec.count("takeoff") == 0; ++i) {
    if (r.exec.last().rfind("moveto", 0) == 0) r.v.position.x += 0.1F;
    r.tick();
  }
  CHECK(r.bus.named("mount.refused").size() >= 1);
  CHECK(r.exec.count("takeoff") == 1);
}

TEST_CASE("ride: ground trips; not short ones, not in a fight, off before a swim") {
  Rig r;
  r.allowFly = false;
  r.build();
  r.route = std::vector<NavLeg>{{60, 0, false}};
  r.nav->go(60, 0, "farm", r.v.position);
  r.ticks(3);
  CHECK(r.exec.count("mount") == 0);

  r.route = std::vector<NavLeg>{{200, 0, false}, {300, 0, true}, {500, 0, false}};
  r.view.attacked = true;
  r.nav->go(500, 0, "farm", r.v.position);
  r.ticks(3);
  CHECK(r.exec.count("mount") == 0);
  CHECK(r.exec.last() == "moveto 200 0");  // it goes on, on foot
  r.view.attacked = false;
  r.ticks(2);
  CHECK(r.exec.count("mount") == 1);
  r.v.position = {199, 0, 0};
  r.ticks(2);  // the swim leg is next
  CHECK(r.exec.count("dismount") == 1);
  r.ticks(1);
  CHECK(r.exec.last() == "moveto 300 0");
}

TEST_CASE("ride: mounts on the ground whatever mode the last move left, but not in a jump") {
  for (int mode : {0, 1, 3}) {
    Rig r;
    r.allowFly = false;
    r.build();
    r.route = std::vector<NavLeg>{{200, 0, false}};
    r.v.motion->mode = mode;
    r.nav->go(200, 0, "farm", r.v.position);
    r.ticks(3);
    CHECK(r.exec.count("mount") == (mode == 3 ? 0 : 1));
  }
}

TEST_CASE("ride: stopped just short of the goal, the move is repeated now and then, not every tick") {
  Rig r;
  r.allowFly = false;
  r.build();
  r.route = std::vector<NavLeg>{{200, 0, false}};
  r.nav->go(200, 0, "farm", r.v.position);
  r.ticks(4);
  r.v.position = {196.5, 0, 0};  // inside legReachM, outside arriveM (live: 3.5 m short, for minutes)
  r.ticks(2);
  auto moves = r.exec.count("moveto");
  r.ticks(12);  // 6 s
  CHECK(r.exec.count("moveto") - moves <= 3);
  r.ticks(12);
  CHECK(!r.bus.named("nav.stuck").empty());
}

TEST_CASE("ride: off by default") {
  Rig r;
  r.config = {};
  r.build();
  r.route = std::vector<NavLeg>{{300, 0, false}};
  r.nav->go(300, 0, "quest", r.v.position, true, 0, 45);
  r.nav->rideIfFaster(0);
  r.ticks(2);
  CHECK(r.exec.last() == "takeoff");
  CHECK(r.exec.count("mount") == 0);
  CHECK(r.choice().empty());
}
