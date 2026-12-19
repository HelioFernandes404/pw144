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
void armor(std::vector<std::byte>& b, std::size_t at, std::uint32_t id, std::uint32_t major, std::uint32_t sub, int level,
           int str, int grade) {
  namespace a = game::armor_essence;
  put(b, at + a::id, id);
  put(b, at + a::major, major);
  put(b, at + a::sub, sub);
  put(b, at + a::grade, static_cast<std::uint32_t>(grade));
  put(b, at + a::require_level, static_cast<std::uint32_t>(level));
  put(b, at + a::require_strength, static_cast<std::uint32_t>(str));
  put(b, at + a::class_mask, game::armor_essence::venomancer_mask);
}
}  // namespace

TEST_CASE("arcane armor: found by slot and arcane subtype; placeholders and other armor skipped") {
  namespace a = game::armor_essence;
  std::vector<std::byte> b(0x2000);
  armor(b, 0x11, 157, a::chest, a::arcane_chest, 12, 9, 1);
  armor(b, 0x11 + 0x300, 1871, a::legs, a::arcane_legs, 60, 34, 5);
  armor(b, 0x11 + 0x600, 9001, a::feet, 217, 10, 30, 1);               // heavy feet: not arcane
  armor(b, 0x11 + 0x900, 9002, a::wrist, a::arcane_wrist, 1, 99, 17);  // grade 17 placeholder
  armor(b, 0x11 + 0xc00, 9003, a::wrist, a::arcane_wrist, 1, 1, 1);    // 1 STR event item
  auto r = game::parseArcaneArmor(b);
  REQUIRE(r.size() == 2);
  CHECK(game::strengthTarget(r, 11, a::venomancer_mask) == 0);
  CHECK(game::strengthTarget(r, 12, a::venomancer_mask) == 9);
  CHECK(game::strengthTarget(r, 60, a::venomancer_mask) == 34);
}

TEST_CASE("mage split: STR only up to the target, the rest INT") {
  CHECK(game::mageSplit(5, 10, 7).strength == 0);
  CHECK(game::mageSplit(5, 10, 7).intelligence == 5);
  CHECK(game::mageSplit(5, 10, 12).strength == 2);
  CHECK(game::mageSplit(5, 10, 12).intelligence == 3);
  CHECK(game::mageSplit(5, 10, 12).agility == 0);
  CHECK(game::mageSplit(0, 10, 12).strength == 0);
}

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

TEST_CASE("real elements.data: Feiticeira arcane armor STR matches re/data/feiticeira-str.json") {
  std::filesystem::path install = std::filesystem::path(TCG_SOURCE_DIR) / "The Classic PW 1.4.4";
  if (!std::filesystem::exists(install / "data" / "elements.data")) SKIP("Client install not present");
  auto a = game::loadArcaneArmor(install);
  constexpr auto m = game::armor_essence::venomancer_mask;
  CHECK(a.size() > 50);
  CHECK(game::strengthTarget(a, 12, m) == 9);
  CHECK(game::strengthTarget(a, 50, m) == 29);
  CHECK(game::strengthTarget(a, 60, m) == 34);
  CHECK(game::strengthTarget(a, 100, m) == 54);
}
