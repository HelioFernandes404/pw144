#include "game/terrain.h"

#include <zlib.h>
#include <catch_amalgamated.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

using namespace tcg;

namespace {
// A .t2bk with 256 blocks; vertex heights from fn(block, row, col), row 0 north.
template <class Fn>
std::vector<std::byte> makeT2bk(Fn fn) {
  std::vector<std::byte> f(16 + 4 * 256);
  auto put = [&](std::size_t o, std::uint32_t v) { std::memcpy(f.data() + o, &v, 4); };
  put(0, 0x54424b42);
  put(4, 6);
  put(8, 256);
  for (int b = 0; b < 256; ++b) {
    std::vector<float> h(33 * 33);
    for (int r = 0; r < 33; ++r)
      for (int c = 0; c < 33; ++c) h[static_cast<std::size_t>(r * 33 + c)] = fn(b, r, c);
    uLongf n = compressBound(h.size() * 4);
    std::vector<Bytef> z(n);
    compress(z.data(), &n, reinterpret_cast<const Bytef*>(h.data()), h.size() * 4);
    put(16 + 4 * static_cast<std::size_t>(b), static_cast<std::uint32_t>(f.size()));
    std::vector<std::byte> hdr(36);
    auto len = static_cast<std::uint32_t>(n);
    std::memcpy(hdr.data() + 16, &len, 4);
    f.insert(f.end(), hdr.begin(), hdr.end());
    f.insert(f.end(), reinterpret_cast<std::byte*>(z.data()), reinterpret_cast<std::byte*>(z.data()) + n);
  }
  return f;
}
std::vector<std::byte> makeT2bk() {
  return makeT2bk([](int b, int r, int) { return static_cast<float>(b) + static_cast<float>(r) * 0.5F; });
}
// Sub-terrain 2 (x -3072..-2048, z 4608..5632) written to a temp dir; block (row, col) of 64 m.
struct TempTerrain {
  std::filesystem::path dir = std::filesystem::temp_directory_path() / "tcg-terrain-route";
  template <class Fn>
  explicit TempTerrain(Fn blockHeight) {
    std::filesystem::create_directories(dir);
    auto f = makeT2bk([&](int b, int, int) { return blockHeight(b / 16, b % 16); });
    std::ofstream(dir / "world_2.t2bk", std::ios::binary)
        .write(reinterpret_cast<const char*>(f.data()), static_cast<std::streamsize>(f.size()));
  }
  ~TempTerrain() { std::filesystem::remove_all(dir); }
  static float x(int col) { return -3072.0F + 64.0F * static_cast<float>(col) + 32; }
  static float z(int row) { return 5632.0F - 64.0F * static_cast<float>(row) - 32; }
};
}  // namespace

TEST_CASE("terrain: t2bk blocks, sub-terrain numbering from the north-west, bilinear heights") {
  auto file = makeT2bk();
  auto b = game::parseTerrainBlock(file, 17);
  REQUIRE(b);
  CHECK((*b)[0] == 17.0F);
  CHECK((*b)[33 * 2] == 18.0F);  // row 2 = 4 m south
  auto dir = std::filesystem::temp_directory_path() / "tcg-terrain-test";
  std::filesystem::create_directories(dir);
  std::ofstream(dir / "world_2.t2bk", std::ios::binary)
      .write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
  game::Terrain t(dir);
  // Sub-terrain 2 = row 0, col 1: x in [-3072, -2048), z in (4608, 5632]. Block 17 = row 1, col 1.
  auto h = t.height(-3072 + 64 + 1, 5632 - 64 - 3);  // 1 m east, 3 m south of block 17's corner
  REQUIRE(h);
  CHECK(*h == Catch::Approx(17 + 0.75));  // 1.5 rows of 0.5
  CHECK_FALSE(t.height(-4000, 5000));     // world_1 missing
  CHECK_FALSE(t.height(-5000, 5000));     // outside the map
  std::filesystem::remove_all(dir);
}

TEST_CASE("real terrain: heights match the live ground probe (re/notes/movement.md)") {
  auto dir = std::filesystem::path(TCG_SOURCE_DIR) / "The Classic PW 1.4.4" / "maps" / "world";
  if (!std::filesystem::exists(dir / "world_1.t2bk")) SKIP("Client install not present");
  game::Terrain t(dir);
  auto h = t.height(2450, -3950);
  REQUIRE(h);
  CHECK(*h == Catch::Approx(215.8).margin(0.05));  // VertRayTrace hit 215.800 there
}

TEST_CASE("terrain route: walks around a cliff wall") {
  TempTerrain tt([](int row, int col) { return col == 2 && row <= 2 ? 240.0F : 220.0F; });
  game::Terrain t(tt.dir);
  auto legs = t.route(TempTerrain::x(1), TempTerrain::z(1), TempTerrain::x(3), TempTerrain::z(1));
  REQUIRE_FALSE(legs.empty());
  bool south = false;
  for (const auto& l : legs) south |= l.z < 5632.0F - 3 * 64;  // through block row 3
  CHECK(south);
  CHECK(std::abs(legs.back().x - TempTerrain::x(3)) < 4);
  for (const auto& l : legs) CHECK_FALSE(l.swim);
}

TEST_CASE("terrain route: a swim always comes out on a beach, never at a cliff") {
  // Sea at 210 (surface 216); home island (1,1) at 217; across the water a cliff (1,4) at 230
  // with a beach (2,4) at 217 next to it.
  TempTerrain tt([](int row, int col) {
    if (row == 1 && col == 1) return 217.0F;
    if (row == 1 && col == 4) return 230.0F;
    if (row == 2 && col == 4) return 217.0F;
    return 210.0F;
  });
  game::Terrain t(tt.dir);
  auto legs = t.route(TempTerrain::x(1), TempTerrain::z(1), TempTerrain::x(4) + 20, TempTerrain::z(2) + 20);
  REQUIRE_FALSE(legs.empty());
  bool swam = false;
  for (std::size_t i = 0; i < legs.size(); ++i) {
    swam |= legs[i].swim;
    if (i && legs[i - 1].swim && !legs[i].swim) CHECK(*t.height(legs[i].x, legs[i].z) <= 218.0F);  // out onto the beach
  }
  CHECK(swam);
  CHECK_FALSE(legs.back().swim);
  // The cliff top itself cannot be reached from the water.
  CHECK(t.route(TempTerrain::x(1), TempTerrain::z(1), TempTerrain::x(4), TempTerrain::z(1) + 20).empty());
}

TEST_CASE("real terrain: from the town to the beach south-west, on land") {
  auto dir = std::filesystem::path(TCG_SOURCE_DIR) / "The Classic PW 1.4.4" / "maps" / "world";
  if (!std::filesystem::exists(dir / "world_1.t2bk")) SKIP("Client install not present");
  game::Terrain t(dir);
  auto legs = t.route(2639, -4173, 2450, -3950);
  REQUIRE_FALSE(legs.empty());
  CHECK(std::hypot(legs.back().x - 2450, legs.back().z + 3950) < 4);
}

TEST_CASE("terrain route: the movemap's walls win on land") {
  TempTerrain tt([](int, int) { return 220.0F; });  // flat
  game::Terrain t(tt.dir);
  game::TerrainRouteOptions o;
  float wallX = TempTerrain::x(2);
  o.walkable = [&](float x, float z) -> std::optional<bool> {
    if (std::abs(x - wallX) < 3 && z > 5632.0F - 3 * 64) return false;  // a wall across rows 0..2
    return true;
  };
  auto legs = t.route(TempTerrain::x(1), TempTerrain::z(1), TempTerrain::x(3), TempTerrain::z(1), o);
  REQUIRE_FALSE(legs.empty());
  bool south = false;
  for (const auto& l : legs) south |= l.z < 5632.0F - 3 * 64;
  CHECK(south);
}

TEST_CASE("terrain route: a bridge the movemap knows is walked, whatever lies under it") {
  TempTerrain tt([](int, int c) { return c == 2 ? 190.0F : 240.0F; });  // a deep channel between two plateaus
  game::Terrain t(tt.dir);
  game::TerrainRouteOptions o;
  auto go = [&] { return t.route(TempTerrain::x(1), TempTerrain::z(1), TempTerrain::x(3), TempTerrain::z(1), o); };
  CHECK(go().empty());
  o.walkable = [](float, float z) -> std::optional<bool> { return std::abs(z - TempTerrain::z(1)) < 4; };
  auto legs = go();
  REQUIRE_FALSE(legs.empty());
  for (const auto& l : legs) CHECK(std::abs(l.z - TempTerrain::z(1)) < 6);
}

TEST_CASE("terrain route: from a slope off the walkable ground, downhill gets out but never back up") {
  TempTerrain tt([](int, int c) { return c <= 1 ? 250.0F : 220.0F; });
  game::Terrain t(tt.dir);
  game::TerrainRouteOptions o;
  float edge = TempTerrain::x(2);
  o.walkable = [&](float x, float) -> std::optional<bool> { return x > edge; };
  CHECK_FALSE(t.route(TempTerrain::x(1), TempTerrain::z(1), TempTerrain::x(3), TempTerrain::z(1), o).empty());
  CHECK(t.route(TempTerrain::x(3), TempTerrain::z(1), TempTerrain::x(1), TempTerrain::z(1), o).empty());
}

TEST_CASE("terrain route: goes round a slope the character slides on") {
  // A ridge (rows 0..2) between two flats; the movemap calls everything walkable.
  TempTerrain tt([](int r, int c) { return c == 2 && r < 3 ? 420.0F : 220.0F; });
  game::Terrain t(tt.dir);
  game::TerrainRouteOptions o;
  o.walkable = [](float, float) -> std::optional<bool> { return true; };
  auto legs = t.route(TempTerrain::x(1), TempTerrain::z(2), TempTerrain::x(3), TempTerrain::z(2), o);
  REQUIRE_FALSE(legs.empty());
  bool south = false;
  for (const auto& l : legs) south |= l.z < 5632.0F - 3 * 64;
  CHECK(south);
}
