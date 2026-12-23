#include "fakes.h"
#include "features/gathering.h"
#include "features/route_memory.h"

#include <catch_amalgamated.hpp>

#include <filesystem>
#include <fstream>

#include <unistd.h>

using namespace tcg;
using features::RouteMemory;
using nlohmann::json;

namespace {

constexpr std::int64_t kT0 = 1'797'900'000'000, kHour = 3'600'000;

json chosen(double x, double z, int remainingS = 0) { return {{"tid", 3077}, {"x", x}, {"z", z}, {"remaining_s", remainingS}}; }
// One visit of `seconds` ending in `event`.
void visit(RouteMemory& m, double x, double z, bool attacked, std::int64_t at, int seconds = 30) {
  m.observe("route.target_chosen", chosen(x, z), at);
  m.observe("gathering.started", json::object(), at + 1000);
  if (attacked) {
    m.observe("route.evade", json::object(), at + seconds * 1000);
    m.observe("gathering.failed", {{"reason", "attacked"}}, at + seconds * 1000);
  } else {
    m.observe("gathering.gathered", json::object(), at + seconds * 1000);
  }
}

struct TempDir {
  std::filesystem::path path = std::filesystem::temp_directory_path() / ("tcg-route-memory-" + std::to_string(::getpid()));
  TempDir() { std::filesystem::create_directories(path); }
  ~TempDir() { std::filesystem::remove_all(path); }
};

}  // namespace

TEST_CASE("route memory: attacks make a place dearer, few visits stay near the average") {
  RouteMemory m;
  auto start = m.at(0, 0, kT0);
  CHECK(start.risk == Catch::Approx(0.3));
  for (int i = 0; i < 8; ++i) visit(m, 10, 10, true, kT0 + i * 60'000);
  for (int i = 0; i < 8; ++i) visit(m, 1000, 10, false, kT0 + (i + 8) * 60'000);
  visit(m, 2000, 10, true, kT0 + 16 * 60'000);
  auto now = kT0 + 17 * 60'000;
  auto bad = m.at(10, 10, now), good = m.at(1000, 10, now), once = m.at(2000, 10, now), unknown = m.at(5000, 10, now);
  CHECK(bad.risk > 0.75);
  CHECK(good.risk < 0.25);
  CHECK(once.risk > unknown.risk);
  CHECK(once.risk < bad.risk);
  CHECK(bad.extraS > 60);  // finite: a close enough Mine there is still taken
  CHECK(bad.extraS <= 0.9 / 0.1 * bad.lossS + 1e-9);
  CHECK(good.extraS < unknown.extraS);
  CHECK(bad.visits == Catch::Approx(8).epsilon(0.02));
}

TEST_CASE("route memory: a place not tried for long is judged as average again, and old data fades") {
  RouteMemory m;
  for (int i = 0; i < 8; ++i) visit(m, 10, 10, true, kT0 + i * 1000, 1);
  for (int i = 0; i < 20; ++i) visit(m, 1000, 10, false, kT0 + 10'000 + i * 1000, 1);
  CHECK_FALSE(m.at(10, 10, kT0 + kHour).recheck);
  auto later = m.at(10, 10, kT0 + 13 * kHour);
  CHECK(later.recheck);
  CHECK(later.risk == Catch::Approx(m.at(5000, 0, kT0 + 13 * kHour).risk));
  CHECK_FALSE(m.at(1000, 10, kT0 + 13 * kHour).recheck);  // a good place needs no second chance
  visit(m, 10, 10, true, kT0 + 13 * kHour, 1);            // attacked again: avoided again
  CHECK_FALSE(m.at(10, 10, kT0 + 14 * kHour).recheck);
  CHECK(m.at(10, 10, kT0 + 14 * kHour).risk > later.risk);
  CHECK(m.totals(kT0 + 1000 * kHour).attacks < 0.01);
}

TEST_CASE("route memory: what counts as an attack") {
  RouteMemory m;
  auto attacks = [&] { return m.totals(kT0).attacks; };
  SECTION("a hit on the way belongs to the place left behind") {
    m.observe("route.target_chosen", chosen(0, 0), kT0);
    CHECK_FALSE(m.observe("gathering.failed", {{"reason", "hit_on_the_way"}}, kT0));
    m.observe("host.died", json::object(), kT0);  // still flying there
    CHECK(attacks() == 0);
  }
  SECTION("dying at the Mine is one") {
    m.observe("route.target_chosen", chosen(0, 0), kT0);
    m.observe("gathering.started", json::object(), kT0);
    m.observe("host.died", json::object(), kT0);
    CHECK(attacks() == 1);
  }
  SECTION("evaded, came back, gathered: one of each") {
    m.observe("route.target_chosen", chosen(0, 0), kT0);
    m.observe("route.evade", json::object(), kT0);
    m.observe("route.evade", json::object(), kT0);
    m.observe("gathering.gathered", json::object(), kT0);
    CHECK(attacks() == 1);
    CHECK(m.totals(kT0).gathers == 1);
  }
  SECTION("a Mine taken by someone says nothing about risk") {
    m.observe("route.target_chosen", chosen(0, 0), kT0);
    CHECK(m.observe("route.mine_gone", {{"reason", "taken"}}, kT0));
    CHECK(m.at(0, 0, kT0).visits == 0);
  }
  SECTION("a patrol names no place") {
    m.observe("route.target_chosen", chosen(0, 0), kT0);
    m.observe("route.fallback", {{"patrol", true}}, kT0);
    m.observe("route.evade", json::object(), kT0);
    CHECK(attacks() == 0);
  }
  SECTION("the time of a Challenge is not the price of the place") {
    m.observe("route.target_chosen", chosen(0, 0), kT0);
    m.observe("challenge.opened", json::object(), kT0);
    m.observe("route.evade", json::object(), kT0 + 170'000);
    CHECK(m.at(0, 0, kT0).lossS == Catch::Approx(30));
  }
}

TEST_CASE("route memory: file round trip, missing and corrupt files") {
  TempDir dir;
  auto path = dir.path / "sub" / "route-memory.json";
  RouteMemory m;
  CHECK(m.load(path) == RouteMemory::LoadResult::Missing);
  for (int i = 0; i < 5; ++i) visit(m, -2500, 4100, i % 2 == 0, kT0 + i * 60'000);
  REQUIRE(m.save(path));
  RouteMemory back;
  REQUIRE(back.load(path) == RouteMemory::LoadResult::Loaded);
  auto now = kT0 + 5 * kHour;
  CHECK(back.at(-2500, 4100, now).extraS == Catch::Approx(m.at(-2500, 4100, now).extraS));
  CHECK(back.at(0, 0, now).extraS == Catch::Approx(m.at(0, 0, now).extraS));

  for (const char* text : {"", "{", "[]", R"({"version":1,"cell_m":60})", R"({"version":2,"cell_m":60,"cells":[]})",
                           R"({"version":1,"cell_m":60,"cells":[[1,2,"x",0,0,0,0,0,0]]})",
                           R"({"version":1,"cell_m":60,"cells":[[1,2,-5,0,0,0,0,0,0]]})"}) {
    std::ofstream(path) << text;
    CHECK(back.load(path) == RouteMemory::LoadResult::Corrupt);
    CHECK(back.totals(now).cells == 0);
  }
  CHECK_FALSE(m.save("/proc/none/route-memory.json"));
}

TEST_CASE("route memory: learns from old event logs, oldest first") {
  TempDir dir;
  std::ofstream(dir.path / "events-2026-12-22.jsonl")
      << R"({"event":"route.evade","ts":"2026-12-22T00:00:20.000Z"})" << "\n"
      << "not json\n"
      << R"({"event":"gathering.failed","reason":"attacked","ts":"2026-12-22T00:00:20.000Z"})" << "\n";
  std::ofstream(dir.path / "events-2026-12-21.jsonl")
      << R"({"event":"route.target_chosen","tid":3077,"x":-2662.0,"z":4018.0,"remaining_s":0,"ts":"2026-12-21T23:59:50.000Z"})"
      << "\n";
  std::ofstream(dir.path / "snapshots-2026-12-22.jsonl") << R"({"event":"route.evade","ts":"2026-12-22T00:00:21.000Z"})" << "\n";
  RouteMemory m;
  CHECK(m.replay(dir.path) == 3);
  CHECK(m.totals(0).attacks == 1);
  auto r = m.at(-2662, 4018, 0);
  CHECK(r.risk > 0.3);
  CHECK(r.lossS == Catch::Approx(30));  // 30 s across midnight
  RouteMemory none;
  CHECK(none.replay(dir.path / "nothing") == 0);
}

TEST_CASE("the Route passes a risky Mine for one a little farther, and says so") {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::RouteConfig cfg;
  cfg.area = {{-900, -900}, {900, -900}, {900, 900}, {-900, 900}};
  cfg.categories = {game::MineCategory::Metal};
  RouteMemory memory;
  for (int i = 0; i < 8; ++i) visit(memory, 70, 0, true, clock.epochMs() - 600'000 + i * 60'000);
  std::vector<features::MapCandidate> list = {{70, 0, 3079, game::findMine(3079), 0}, {-150, 0, 3079, game::findMine(3079), 0}};
  auto choose = [&](const RouteMemory* m) {
    features::GatheringEngine engine(cfg, exec, bus, clock);
    engine.setMemory(m);
    engine.start();
    clock.advance(250);
    engine.tick({game::HostState{1, 2, {0, 0, 0}}, game::ActionState{}, std::vector<game::Mine>{}, list, {}, {}, {}});
    return bus.named("route.target_chosen").back().fields["x"].get<double>();
  };
  CHECK(choose(nullptr) == 70);  // off: the nearest, as ever
  CHECK(bus.named("route.risk_avoided").empty());
  CHECK(choose(&memory) == -150);
  auto avoided = bus.named("route.risk_avoided");
  REQUIRE(avoided.size() == 1);
  CHECK(avoided[0].fields["passed_x"] == 70.0);
  CHECK(avoided[0].fields["passed_risk_pct"].get<double>() > avoided[0].fields["risk_pct"].get<double>());
  list[1].x = -890;  // clearly closer: taken, risk and all
  CHECK(choose(&memory) == 70);
  CHECK(bus.named("route.risk_avoided").size() == 1);
}
