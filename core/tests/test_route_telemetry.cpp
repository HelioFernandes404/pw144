#include "fakes.h"
#include "features/gathering.h"
#include "features/route_telemetry.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::MapCandidate;
using features::RouteTelemetry;
using nlohmann::json;

namespace {

json decision(const char* id, int remainingS = 0) {
  return {
      {"session_id", "R1"},
      {"decision_id", id},
      {"from", {0.0, 50.0, 0.0}},
      {"chosen", {{"tid", 3079}, {"x", 30}, {"z", 40}, {"distance_m", 50.0}, {"expected_s", 20.0}, {"remaining_s", remainingS}}}};
}

struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  RouteTelemetry telemetry{bus, clock};
  std::optional<std::vector<game::Monster>> monsters = std::vector<game::Monster>{};
  int asked = 0;
  void tick(float x, float z, int hp, std::int64_t ms = 1000) {
    clock.advance(ms);
    telemetry.tick(game::HostState{1, 2, {x, 50, z}}, hp, [&] { return ++asked, monsters; });
  }
  json visit() {
    telemetry.flush();
    auto all = bus.named("route.visit");
    REQUIRE_FALSE(all.empty());
    return all.back().fields;
  }
};

MapCandidate mine(int x, int z, std::int64_t remainingMs = 0) { return {x, z, 3079, game::findMine(3079), remainingMs}; }

}  // namespace

TEST_CASE("route telemetry: a visit holds its way, its time and its damage") {
  Rig r;
  r.tick(0, 0, 1000);
  r.telemetry.observe("route.decision", decision("D1"));
  r.tick(30, 0, 1000);
  r.tick(30, 40, 900);
  r.telemetry.observe("gathering.started", json::object());
  r.tick(30, 40, 850, 5000);
  r.telemetry.observe("gathering.gathered", json::object());
  CHECK(r.bus.named("route.visit").empty());  // never emitted inside another event
  auto v = r.visit();
  CHECK(v["decision_id"] == "D1");
  CHECK(v["outcome"] == "gathered");
  CHECK(v["moved_m"] == 70.0);
  CHECK(v["distance_m"] == 50.0);
  CHECK(v["travel_s"] == 2.0);
  CHECK(v["gather_s"] == 5.0);
  CHECK(v["total_s"] == 7.0);
  CHECK(v["hits"] == 2);
  CHECK(v["hp_lost"] == 150);
  CHECK(v["available"] == true);
  r.telemetry.flush();
  CHECK(r.bus.named("route.visit").size() == 1);
}

TEST_CASE("route telemetry: how a visit ends") {
  Rig r;
  r.telemetry.observe("gathering.gathered", json::object());  // patrol: no decision, no visit
  r.telemetry.flush();
  CHECK(r.bus.named("route.visit").empty());
  auto end = [&](const char* event, const json& f) {
    r.telemetry.observe("route.decision", decision("D", 30));
    r.telemetry.observe(event, f);
    auto v = r.visit();
    CHECK(v["available"] == false);
    return v["outcome"].get<std::string>() + ":" + v["reason"].get<std::string>();
  };
  CHECK(end("gathering.failed", {{"reason", "attacked"}}) == "attacked:attacked");
  CHECK(end("gathering.failed", {{"reason", "hit_on_the_way"}}) == "failed:hit_on_the_way");
  CHECK(end("route.mine_gone", {{"reason", "taken"}}) == "gone:taken");
  CHECK(end("host.died", json::object()) == "died:");
  CHECK(end("route.session_ended", {{"reason", "stopped"}}) == "stopped:stopped");
  CHECK(end("route.decision", decision("D2", 30)) == "replaced:");
}

TEST_CASE("route telemetry: an attack names the monsters near, once per burst") {
  Rig r;
  game::Monster far, near, mid;
  far.tid = 1, far.position = {100, 50, 0};
  mid.tid = 2, mid.position = {20, 40, 0};
  near.tid = 3, near.level = 62, near.position = {5, 45, 0};
  r.monsters = {{far, mid, near}};
  r.tick(0, 0, 1000);
  CHECK(r.asked == 0);
  r.tick(0, 0, 900);
  r.tick(0, 0, 750);
  auto hits = r.bus.named("route.attacked");
  REQUIRE(hits.size() == 1);
  CHECK(r.asked == 1);
  auto f = hits[0].fields;
  CHECK(f["lost"] == 100);
  CHECK(f["place"] == "way");
  CHECK(f["monsters_near"] == 2);
  CHECK(f["monsters"][0]["tid"] == 3);
  CHECK(f["monsters"][0]["above_m"] == -5.0);
  r.monsters.reset();
  r.telemetry.observe("route.decision", decision("D1"));
  r.telemetry.observe("gathering.started", json::object());
  r.tick(0, 0, 700, 4000);
  f = r.bus.named("route.attacked").back().fields;
  CHECK(f["monsters_read"] == false);
  CHECK(f["place"] == "mine");
  CHECK(f["decision_id"] == "D1");
}

TEST_CASE("route telemetry: leaving the world is neither a way nor a hit") {
  Rig r;
  r.telemetry.observe("route.decision", decision("D1"));
  r.tick(0, 0, 1000);
  r.telemetry.tick(std::nullopt, std::nullopt, nullptr);
  r.tick(500, 0, 400);
  r.tick(900, 0, 400);  // a teleport
  r.telemetry.observe("gathering.gathered", json::object());
  auto v = r.visit();
  CHECK(v["moved_m"] == 0.0);
  CHECK(v["hits"] == 0);
  CHECK(r.bus.named("route.attacked").empty());
}

TEST_CASE("the survey tells what became of every Mine, nearest first") {
  features::PlannerConfig c;
  c.categories = {game::MineCategory::Metal};
  c.area = {{-500, -500}, {500, -500}, {500, 500}, {-500, 500}};
  c.dangers = {{0, 100, 10}};
  auto held = mine(20, 0);
  std::vector<MapCandidate> list = {mine(300, 0), mine(0, 100), held, mine(50, 0, 9000), mine(900, 0)};
  auto s = features::surveyMines(c, {0, 0}, list, {keyOf(held)}, 3);
  using enum features::MineState;
  CHECK(s.counts[Available] == 1);
  CHECK(s.counts[Respawning] == 1);
  CHECK(s.counts[Held] == 1);
  CHECK(s.counts[Danger] == 1);
  REQUIRE(s.nearest.size() == 3);
  CHECK(s.nearest[0].state == Held);
  CHECK(s.nearest[1].state == Respawning);
  CHECK(s.nearest[2].state == Danger);
}

TEST_CASE("the engine logs one decision per choice, with the nearer Mines it passed") {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::RouteConfig cfg;
  cfg.area = {{-900, -900}, {900, -900}, {900, 900}, {-900, 900}};
  cfg.categories = {game::MineCategory::Metal};
  features::GatheringEngine engine(cfg, exec, bus, clock);
  std::vector<MapCandidate> list = {mine(200, 0), mine(60, 0, 30'000)};
  engine.start();
  for (int i = 0; i < 3; ++i) {
    clock.advance(250);
    engine.tick({game::HostState{1, 2, {0, 0, 0}}, game::ActionState{}, std::vector<game::Mine>{}, list, {}, {}, {}});
  }
  auto all = bus.named("route.decision");
  REQUIRE(all.size() == 1);
  CHECK(bus.named("route.target_chosen").size() == 1);
  auto f = all[0].fields;
  CHECK(f["chosen"]["x"] == 200);
  CHECK(f["chosen"]["expected_s"].get<double>() > 0);
  CHECK(f["counts"]["respawning"] == 1);
  REQUIRE(f["nearest"].size() == 1);
  CHECK(f["nearest"][0]["state"] == "respawning");
  CHECK(f["nearest"][0]["remaining_s"] == 30);
}

TEST_CASE("route telemetry: ticks of a lasting effect are counted, not reported as attacks") {
  Rig r;
  r.tick(0, 0, 5000);
  r.telemetry.observe("route.decision", decision("D1"));
  for (int hp : {4832, 4664, 4497}) r.tick(0, 0, hp, 3000);
  r.telemetry.observe("route.evade", {{"reason", "cancelled"}});
  r.telemetry.observe("gathering.failed", {{"reason", "attacked"}});
  auto v = r.visit();
  CHECK(v["hits"] == 1);  // the first cannot be told from a hit
  CHECK(v["ticks"] == 2);
  CHECK(v["hp_lost"] == 503);
  CHECK(v["outcome"] == "attacked");
  CHECK(v["reason"] == "cancelled");
  CHECK(r.bus.named("route.attacked").size() == 1);
}

TEST_CASE("route telemetry: the hit that kills is in the visit, though the death is told first") {
  Rig r;
  r.tick(0, 0, 1000);
  r.telemetry.observe("route.decision", decision("D1"));
  r.telemetry.observe("host.died", json::object());
  r.tick(0, 0, 0);
  auto v = r.visit();
  CHECK(v["outcome"] == "died");
  CHECK(v["hp_lost"] == 1000);
}

TEST_CASE("route telemetry: what the patrol gathers is not the chosen Mine") {
  Rig r;
  r.tick(0, 0, 1000);
  r.telemetry.observe("route.decision", decision("D1"));
  r.telemetry.observe("route.fallback", {{"patrol", true}});
  r.telemetry.observe("gathering.started", json::object());
  r.telemetry.observe("gathering.gathered", json::object());
  CHECK(r.visit()["outcome"] == "replaced");
}
