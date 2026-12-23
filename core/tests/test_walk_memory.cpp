#include "apps/daemon/hazard_store.h"
#include "apps/daemon/trip_planner.h"
#include "fakes.h"
#include "features/walk_memory.h"
#include "game/obstacles.h"

#include <catch_amalgamated.hpp>
#include <filesystem>
#include <thread>

using namespace tcg;
using features::Trail;
using features::TrailBook;

TEST_CASE("walk memory: hits near each other grow into one circle, far ones stand alone") {
  std::vector<game::Hazard> known;
  REQUIRE(features::learnHazard(known, {0, 0, 5}));
  REQUIRE(features::learnHazard(known, {8, 0, 5}));
  REQUIRE(known.size() == 1);
  CHECK(known[0].x == Catch::Approx(4));
  CHECK(known[0].r == Catch::Approx(9));
  features::learnHazard(known, {4, 0, 5});  // stopped inside what was known: too small
  CHECK(known[0].r == Catch::Approx(12));
  features::learnHazard(known, {60, 0, 5});
  CHECK(known.size() == 2);
  for (float x = 0; x < 200; x += 6) features::learnHazard(known, {x, 0, 5});
  for (const auto& h : known) CHECK(h.r <= features::kHazardMaxR);
}

TEST_CASE("walk memory: walking through a circle shrinks it, walking out of it does not") {
  std::vector<game::Hazard> known{{0, 0, 20}};
  CHECK_FALSE(features::passThroughHazards(known, {10, 0, 0}, {5, 0, 0}));
  CHECK_FALSE(features::passThroughHazards(known, {19, 0, 0}, {50, 0, 0}));  // along its edge
  CHECK(features::passThroughHazards(known, {10, 0, 0}, {50, 0, 0}));
  CHECK(known[0].r == Catch::Approx(9));
  CHECK(features::passThroughHazards(known, {1, 0, 0}, {50, 0, 0}));
  CHECK(known[0].r == 0);
}

TEST_CASE("walk memory: a goal inside a circle stays reachable") {
  auto avoid = features::hazardsToAvoid({{0, 0, 20}, {100, 0, 5}, {50, 0, 0}}, {12, 0, 0});
  REQUIRE(avoid.size() == 2);
  CHECK(avoid[0].r == Catch::Approx(10));
  CHECK(avoid[1].r == Catch::Approx(5));
}

TEST_CASE("walk memory: a trail is followed from where it passes near, either way") {
  TrailBook book;
  CHECK_FALSE(book.add({{0, 0}, {10, 0}}));  // too short
  Trail t;
  for (int i = 0; i <= 10; ++i) t.emplace_back(static_cast<float>(i) * 10, 0.0F);
  CHECK(book.add(t));
  CHECK(book.add(t));
  CHECK(book.all().size() == 1);
  auto on = book.follow({32, 0, 8}, {100, 0, 5});
  REQUIRE(on.size() == 8);
  CHECK(on.front() == features::TrailPoint{30, 0});
  auto back = book.follow({100, 0, 0}, {0, 0, 0});
  CHECK(back.front() == features::TrailPoint{100, 0});
  CHECK(back.size() == 11);
  CHECK(book.follow({0, 0, 60}, {100, 0, 0}).empty());
}

TEST_CASE("walk store: a grown circle replaces what it grew over, one that is gone leaves the file") {
  auto dir = std::filesystem::temp_directory_path() / "tcg_walk_store_test";
  std::filesystem::remove_all(dir);
  auto path = dir / "hazards.json";
  daemon::saveHazards(path, {{0, 0, 5}, {100, 0, 5}});
  daemon::saveHazards(path, {{4, 0, 9}});
  auto now = daemon::loadHazards(path);
  REQUIRE(now.size() == 2);
  daemon::saveHazards(path, {{4, 0, 0}});
  now = daemon::loadHazards(path);
  REQUIRE(now.size() == 1);
  CHECK(now[0].x == 100);
  TrailBook book;
  book.add({{0, 0}, {40, 0}});
  daemon::saveTrails(dir / "trails.json", book);
  CHECK(daemon::loadTrails(dir / "trails.json").all() == book.all());
  std::filesystem::remove_all(dir);
}

namespace {
struct RealWorld {
  std::filesystem::path root{TCG_SOURCE_DIR};
  std::filesystem::path world = root / "The Classic PW 1.4.4" / "maps" / "world";
  std::optional<game::ObstacleMap> tops = game::ObstacleMap::load(root / "runs" / "shared" / "obstacles-world.bin");
  bool present() const { return tops && std::filesystem::exists(world / "movemap"); }
  bool solid(float x, float z, float ground) const {
    auto t = tops->top(x, z);
    return t && *t > ground + 1.5F;
  }
  daemon::Legs plan(const daemon::TripRequest& r) {
    daemon::TripPlanner p(world, std::make_shared<game::MoveMap>(world / "movemap"), {},
                          [this](float x, float z, float g) { return solid(x, z, g); });
    std::optional<daemon::Legs> legs;
    for (int i = 0; i < 600 && !(legs = p.plan(r)); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    return legs.value_or(daemon::Legs{});
  }
  // Metres of the straight walk along the legs that lie inside something solid, within r of (x, z).
  int solidMetres(const daemon::TripRequest& r, const daemon::Legs& legs, float x, float z, float radius) {
    game::Terrain terrain(world);
    int n = 0;
    float px = r.ax, pz = r.az;
    for (const auto& l : legs) {
      auto len = std::hypot(l.x - px, l.z - pz);
      for (float m = 0; m < len; m += 1) {
        float qx = px + (l.x - px) * m / len, qz = pz + (l.z - pz) * m / len;
        if (std::hypot(qx - x, qz - z) < radius && solid(qx, qz, terrain.height(qx, qz).value_or(0))) ++n;
      }
      px = l.x, pz = l.z;
    }
    return n;
  }
};
}  // namespace

// Live 2026-12-23: the plan went through the ribs of a carcass at (-1500, 841) and heliowb stood there for 3 minutes.
TEST_CASE("real terrain: the way to Cidade das Feras goes round the carcass") {
  RealWorld w;
  if (!w.present()) SKIP("Client install or obstacle map not present");
  daemon::TripRequest r{-1536, 833, -1482, 976.5F, {}};
  auto legs = w.plan(r);
  REQUIRE(legs.size() > 3);
  CHECK(w.solidMetres(r, legs, -1500, 841, 25) == 0);
  // From where it stood, inside the circle learned there: a way out, not a straight guess.
  r = {-1503, 841, -1482, 976.5F, {{-1499, 840, 12}}};
  legs = w.plan(r);
  REQUIRE(legs.size() > 3);
  CHECK(w.solidMetres(r, legs, -1500, 841, 25) <= 4);
}

// Live 2026-12-23: wedged between the pillars at (-1486, 981), out only with a teleport stone.
TEST_CASE("real terrain: from the teleport of Cidade das Feras to NPC 2202 not between the pillars") {
  platform::Vec3 from{-1480, 0, 988}, npc{-1482, 0, 976};
  std::vector<game::Hazard> known{{-1486.5F, 981.5F, 4}};
  CHECK(features::troubleBetween(known, from, npc));  // so the known way is taken at once
  TrailBook book;
  CHECK(book.add({{-1480, 988}, {-1471, 994}, {-1463, 986}, {-1464, 970}, {-1477, 969}, {-1481, 976}}));
  CHECK(book.follow(from, npc).size() == 6);
  RealWorld w;
  if (!w.present()) SKIP("Client install or obstacle map not present");
  auto legs = w.plan({from.x, from.z, npc.x, npc.z, features::hazardsToAvoid(known, npc)});
  REQUIRE_FALSE(legs.empty());
  float px = from.x, pz = from.z;
  for (const auto& l : legs) {
    for (int i = 0; i <= 20; ++i) {
      float k = static_cast<float>(i) / 20;
      CHECK(std::hypot(px + (l.x - px) * k + 1486.5F, pz + (l.z - pz) * k - 981.5F) > 2.5F);
    }
    px = l.x, pz = l.z;
  }
}
