#include "game/safe_zones.h"

#include <catch_amalgamated.hpp>

#include <cmath>
#include <string>

using namespace tcg;

static std::string utf16(const std::string& s) {
  std::string out = "\xff\xfe";
  for (char c : s) (out += c) += '\0';
  return out;
}

TEST_CASE("safe zones: the middle of each region of type 1") {
  auto z = game::parseSafeZones(utf16(
      "version 5\r\n[trans]\r\n1 1 0\r\n1.0, 2.0, 3.0\r\n[region]\r\n\"safe\"\r\n1  4\r\n0 9 0\r\n10 9 0\r\n10 9 20\r\n0 9 20\r\n"
      "[region]\r\n\"not safe\"\r\n0 3\r\n0 9 0\r\n10 9 0\r\n10 9 20\r\n[region]\r\n\"cut short\"\r\n1 4\r\n0 9 0\r\n"));
  REQUIRE(z.size() == 1);
  CHECK(z[0].x == 5);
  CHECK(z[0].z == 10);
  CHECK(game::parseSafeZones("").empty());
}

TEST_CASE("safe zones: the real map has the one in the middle of account 2's Area") {
  auto dir = std::filesystem::path(TCG_SOURCE_DIR) / "The Classic PW 1.4.4" / "maps" / "world";
  if (!std::filesystem::exists(dir / "region.clt")) SKIP("no Client here");
  auto zones = game::loadSafeZones(dir);
  CHECK(zones.size() > 50);
  CHECK(std::any_of(zones.begin(), zones.end(), [](const auto& z) { return std::hypot(z.x + 1511, z.z - 4231) < 5; }));
}
