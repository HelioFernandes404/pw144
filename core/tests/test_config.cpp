#include "config/config.h"

#include <unistd.h>
#include <catch_amalgamated.hpp>
#include <fstream>

using namespace tcg;

namespace {
std::filesystem::path write(const std::string& text) {
  auto p = std::filesystem::temp_directory_path() / ("tcg-cfg-" + std::to_string(::getpid()) + ".toml");
  std::ofstream(p) << text;
  return p;
}
const char* kBase = R"([account]
id = 2
role = "Nick"
[client]
original = "orig"
[route]
categories = ["wood", "herb"]
waypoints = [[1, 2], [3, 4.5]]
)";
}  // namespace

TEST_CASE("repository profile for Account 1 is valid") {
  auto c = config::loadAccount(std::filesystem::path(TCG_SOURCE_DIR) / "config/accounts/1.toml", TCG_SOURCE_DIR);
  CHECK(c.id == 1);
  CHECK(c.route.waypoints.size() == 8);
  CHECK(c.route.categories.size() == 5);
  CHECK(c.socketPath.filename() == "account-1.sock");
  CHECK_FALSE(c.noTreeCollision);
}

TEST_CASE("defaults are derived from the Account id") {
  auto c = config::loadAccount(write(kBase), "/repo");
  CHECK(c.copy == "/repo/build/clients/account-2");
  CHECK(c.runDir == "/repo/runs/account-2");
  CHECK(c.route.waypoints[1].z == 4.5f);
  CHECK(c.session.backoffS == std::vector<int>{60, 120, 300, 600});
  CHECK_FALSE(c.noTreeCollision);
}

TEST_CASE("strict validation") {
  CHECK_THROWS_WITH(config::loadAccount(write(std::string(kBase) + "typo = 1\n"), "/r"),
                    Catch::Matchers::ContainsSubstring("unknown key"));
  std::string badCat = kBase;
  badCat.replace(badCat.find("\"herb\""), 6, "\"gold\"");
  CHECK_THROWS_WITH(config::loadAccount(write(badCat), "/r"), Catch::Matchers::ContainsSubstring("Mine Category"));
  std::string sameCopy =
      std::string(kBase).replace(std::string(kBase).find("original = \"orig\""), 17, "original = \"x\"\ncopy = \"x\"");
  CHECK_THROWS(config::loadAccount(write(sameCopy), "/r"));
}

TEST_CASE("mode and [leveling]") {
  auto g = config::loadAccount(write(kBase), "/r");
  CHECK(g.mode == config::AccountConfig::Mode::Gather);
  std::string level = std::string(kBase);
  level.replace(level.find("role = \"Nick\""), 13, "role = \"Nick\"\nmode = \"level\"");
  CHECK_THROWS_WITH(config::loadAccount(write(level), "/r"), Catch::Matchers::ContainsSubstring("leveling"));
  auto c = config::loadAccount(
      write(level + "[leveling]\nground = [2380, -2870.5]\nradius_m = 50\nskills = [1111]\nhp_potions = [8617]\n"), "/r");
  CHECK(c.mode == config::AccountConfig::Mode::Level);
  CHECK(c.leveling.z == -2870.5);
  CHECK(c.leveling.radiusM == 50);
  CHECK(c.leveling.hpPotions == std::vector<std::uint32_t>{8617});
  CHECK_THROWS(config::loadAccount(write(level + "[leveling]\nground = [1, 2]\nskills = [-1]\n"), "/r"));
  std::string badMode = std::string(kBase);
  badMode.replace(badMode.find("role = \"Nick\""), 13, "role = \"Nick\"\nmode = \"pvp\"");
  CHECK_THROWS(config::loadAccount(write(badMode), "/r"));
}

TEST_CASE("[market] sell list") {
  auto c = config::loadAccount(std::filesystem::path(TCG_SOURCE_DIR) / "config/accounts/1.toml", TCG_SOURCE_DIR);
  REQUIRE(c.marketSell.size() == 9);
  CHECK(c.marketSell[0] == 809u);
}
