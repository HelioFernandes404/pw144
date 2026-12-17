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
  CHECK(c.noTreeCollision);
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
