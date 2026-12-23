// Route searches never hold a tick (the freeze of 2026-12-22), and a stalled tick is reported.
#include "apps/daemon/tick_watch.h"
#include "apps/daemon/trip_planner.h"
#include "features/quest/active_tasks.h"
#include "tests/fakes.h"

#include <catch_amalgamated.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <thread>

using namespace tcg;
using daemon::BackgroundSearch;
using daemon::Legs;
using daemon::TripPlanner;
using daemon::TripRequest;

namespace {

double msOf(const std::function<void()>& f) {
  auto t = std::chrono::steady_clock::now();
  f();
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

std::filesystem::path world() { return std::filesystem::path(TCG_SOURCE_DIR) / "The Classic PW 1.4.4" / "maps" / "world"; }

constexpr double kTickMs = 200;  // what one question may cost a tick

// Asks as the Daemon does, tick after tick; the slowest single question.
double slowest(const std::function<bool()>& answered, double maxS) {
  double worst = 0;
  bool done = false;
  auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(maxS);
  while (!done && std::chrono::steady_clock::now() < end) {
    worst = std::max(worst, msOf([&] { done = answered(); }));
    if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  CHECK(done);
  return worst;
}

class LockedBus final : public observability::EventBus {
 public:
  void publish(std::string_view name, std::string_view component, nlohmann::json fields) override {
    std::lock_guard lock(mu_);
    bus_.publish(name, component, std::move(fields));
  }
  std::vector<observability::RecordingBus::Entry> named(const std::string& name) {
    std::lock_guard lock(mu_);
    return bus_.named(name);
  }

 private:
  std::mutex mu_;
  observability::RecordingBus bus_;
};

}  // namespace

TEST_CASE("background search: a tick waits a moment, then asks again; a new question drops the old one") {
  std::atomic<int> started{0};
  BackgroundSearch s(
      [&](const TripRequest& r, const std::function<bool()>& stop) -> Legs {
        ++started;
        while (r.bx > 100 && !stop()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return {{r.bx, r.bz, false}};
      },
      60'000);
  CHECK(s.ask({0, 0, 5, 0, {}}, 1000));  // a short one is answered at once
  CHECK(msOf([&] { CHECK_FALSE(s.ask({0, 0, 500, 0, {}}, 30)); }) < kTickMs);
  CHECK(msOf([&] { CHECK_FALSE(s.ask({0, 0, 500, 0, {}}, 30)); }) < 20);
  auto next = s.ask({0, 0, 7, 0, {}}, 1000);
  REQUIRE(next);
  CHECK(next->front().x == 7);
  CHECK(started == 3);
  s.ask({0, 0, 500, 0, {}}, 0);  // the destructor gives this one up
}

TEST_CASE("background search: one that takes too long has found nothing") {
  BackgroundSearch s(
      [](const TripRequest&, const std::function<bool()>& stop) -> Legs {
        while (!stop()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return {};
      },
      50);
  auto r = s.ask({0, 0, 1, 1, {}}, 3000);
  REQUIRE(r);
  CHECK(r->empty());
}

TEST_CASE("real terrain: no search holds a tick where the Daemon froze") {
  if (!std::filesystem::exists(world() / "movemap")) SKIP("Client install not present");
  auto moves = std::make_shared<game::MoveMap>(world() / "movemap");
  TripPlanner p(world(), moves);
  moves->loadAll();  // at the start, as the Daemon does: no question reads a file
  // Spawns of tid 1379 (runs/account-4/coord_data.txt), behind the cliff and next to the character.
  for (auto [x, z] : {std::pair{-1218.9F, -909.87F}, {-1128.61F, -862.15F}, {-1097.44F, -764.44F}}) {
    std::optional<Legs> legs;
    double worst = slowest([&] { return (legs = p.plan({-1187, -1206, x, z, {}})).has_value(); }, 30);
    INFO(x << " " << z << ": " << worst << " ms");
    CHECK(worst < kTickMs);
    CHECK(legs->size() > 1);
  }
  // The centre of the site of step 1856: what the tick searched for 14 minutes.
  features::QuestPoint here{-1187, 0, -1206}, centre{0, 0, 0};
  bool ok = false;
  double worst = slowest(
      [&] {
        ok = p.crossable(here, centre);
        return ok || !p.deciding();
      },
      40);
  INFO("crossing: " << ok << ", " << worst << " ms");
  CHECK(worst < kTickMs);
  double again = msOf([&] { CHECK(p.crossable({-1190, 0, -1200}, centre) == ok); });
  CHECK(again < 20);  // known now, from anywhere on the island
}

TEST_CASE("real terrain: the planner ends at once in the middle of a search") {
  if (!std::filesystem::exists(world() / "movemap")) SKIP("Client install not present");
  auto p = std::make_unique<TripPlanner>(world(), std::make_shared<game::MoveMap>(world() / "movemap"));
  CHECK_FALSE(p->crossable({-1187, 0, -1206}, {0, 0, 0}));
  p->plan({-1187, -1206, -1097, -764, {}});
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  CHECK(msOf([&] { p.reset(); }) < 500);
}

TEST_CASE("active tasks: a way still being searched is no verdict, and a site around the world no place") {
  features::QuestConfig c;
  c.activeOnly = true;
  bool deciding = true;
  c.reachable = [](const auto&, const auto&) { return false; };
  c.crossable = [](const auto&, const auto&) { return false; };
  c.deciding = [&] { return deciding; };
  features::QuestView v;
  v.host = game::HostState{1, 2, {0, 0, 0}};
  v.character = game::Character{};
  game::ActiveQuest q;
  q.id = 1856;
  q.parent = q.child = -1;
  q.method = 4;
  q.siteMap = 1;
  q.sites = {{90, 0, 90, 110, 0, 110}};
  v.active = {q};
  CHECK(features::activeWork(c, v, 0, true, 0).reason == "searching");
  deciding = false;
  CHECK(features::activeWork(c, v, 0, true, 0).reason == "unreachable");
  v.active->front().sites = {{-9999, -9999, -9999, 9999, 9999, 9999}};
  CHECK(features::activeWork(c, v, 0, true, 0).reason == "no_site");
}

TEST_CASE("tick watch: a stalled tick is reported once with its phase, and stopping gets out of it") {
  LockedBus bus;
  std::atomic<bool> stop{false}, gone{false};
  daemon::TickWatch w(bus, stop, [&] { gone = true; }, {60, 120, 10});
  auto wait = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
  for (int i = 0; i < 5; ++i) w.tick(), wait(20);
  CHECK(bus.named("daemon.tick_stalled").empty());
  w.tick();
  w.phase("quest");
  wait(200);
  auto told = bus.named("daemon.tick_stalled");
  REQUIRE(told.size() == 1);
  CHECK(told[0].fields["phase"] == "quest");
  CHECK_FALSE(gone);  // nobody asked it to stop
  stop = true;
  wait(300);
  CHECK(gone);
}
