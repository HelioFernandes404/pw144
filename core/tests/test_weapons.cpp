#include "game/weapons.h"

#include <catch_amalgamated.hpp>
#include <cstring>
#include <filesystem>
#include <vector>

using namespace tcg;
namespace w = game::weapon_essence;

namespace {
void put(std::vector<std::byte>& b, std::size_t off, std::uint32_t v) { std::memcpy(b.data() + off, &v, 4); }
void dagger(std::vector<std::byte>& b, std::size_t at, std::uint32_t id, int level, int str, int agi, std::uint32_t mask) {
  put(b, at + w::id, id);
  put(b, at + w::major, w::dagger_major);
  put(b, at + w::sub, w::dagger_sub);
  put(b, at + w::require_level, static_cast<std::uint32_t>(level));
  put(b, at + w::require_strength, static_cast<std::uint32_t>(str));
  put(b, at + w::require_agility, static_cast<std::uint32_t>(agi));
  put(b, at + w::class_mask, mask);
}
}  // namespace

TEST_CASE("daggers are found by type at any offset; STR target is the highest up to the level") {
  std::vector<std::byte> b(0x2000);
  dagger(b, 0x13, 25767, 4, 5, 9, 32);
  dagger(b, 0x13 + 0x590, 25768, 7, 7, 15, 32);
  dagger(b, 0x13 + 2 * 0x590, 25769, 15, 10, 38, 32);
  auto d = game::parseDaggers(b);
  REQUIRE(d.size() == 3);
  CHECK(d[0].id == 25767);
  CHECK(game::strengthTarget(d, 3, 32) == 0);
  CHECK(game::strengthTarget(d, 9, 32) == 7);
  CHECK(game::strengthTarget(d, 15, 32) == 10);
  CHECK(game::strengthTarget(d, 15, 1) == 0);  // another class
}

TEST_CASE("Full DEX split: STR only up to the target") {
  CHECK(game::fullDexSplit(5, 7, 7).strength == 0);
  CHECK(game::fullDexSplit(5, 7, 7).agility == 5);
  CHECK(game::fullDexSplit(5, 7, 10).strength == 3);
  CHECK(game::fullDexSplit(5, 7, 10).agility == 2);
  CHECK(game::fullDexSplit(2, 5, 14).strength == 2);
  CHECK(game::fullDexSplit(2, 5, 14).agility == 0);
  CHECK(game::fullDexSplit(0, 5, 14).strength == 0);
}

TEST_CASE("real elements.data: Mercenary dagger STR targets match re/notes/weapon-requirements.md") {
  std::filesystem::path install = std::filesystem::path(TCG_SOURCE_DIR) / "The Classic PW 1.4.4";
  if (!std::filesystem::exists(install / "data" / "elements.data")) SKIP("Client install not present");
  auto d = game::loadDaggers(install);
  CHECK(d.size() > 20);
  CHECK(game::strengthTarget(d, 4, 32) == 5);
  CHECK(game::strengthTarget(d, 9, 32) == 7);
  CHECK(game::strengthTarget(d, 15, 32) == 10);
  CHECK(game::strengthTarget(d, 20, 32) == 15);
  CHECK(game::strengthTarget(d, 100, 32) >= 54);
}
