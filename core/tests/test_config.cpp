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

TEST_CASE("mode and [farm]") {
  auto g = config::loadAccount(write(kBase), "/r");
  CHECK(g.mode == config::AccountConfig::Mode::Gather);
  std::string level = std::string(kBase);
  level.replace(level.find("role = \"Nick\""), 13, "role = \"Nick\"\nmode = \"farm\"");
  CHECK_THROWS_WITH(config::loadAccount(write(level), "/r"), Catch::Matchers::ContainsSubstring("farm"));
  auto c = config::loadAccount(
      write(level + "[farm]\nground = [2380, -2870.5]\nradius_m = 50\nskills = [1111]\nhp_potions = [8617]\n"), "/r");
  CHECK(c.mode == config::AccountConfig::Mode::Farm);
  CHECK(c.farm.z == -2870.5);
  CHECK(c.farm.radiusM == 50);
  CHECK(c.farm.hpPotions == std::vector<std::uint32_t>{8617});
  CHECK(c.tickMs == 20);
  CHECK(c.farm.skillGapMs == 1500);
  auto fast = config::loadAccount(write(level + "[farm]\nground = [1, 2]\nfast = true\n"), "/r");
  CHECK(fast.tickMs == 10);
  CHECK(fast.farm.skillGapMs == 250);
  CHECK(fast.farm.attackReissueMs == 600);
  CHECK(fast.farm.selectTimeoutMs * fast.farm.selectAttempts == c.farm.selectTimeoutMs * c.farm.selectAttempts);
  CHECK_THROWS(config::loadAccount(write(level + "[farm]\nground = [1, 2]\nskills = [-1]\n"), "/r"));
  std::string badMode = std::string(kBase);
  badMode.replace(badMode.find("role = \"Nick\""), 13, "role = \"Nick\"\nmode = \"pvp\"");
  CHECK_THROWS(config::loadAccount(write(badMode), "/r"));
}

TEST_CASE("[market] sell list") {
  auto c = config::loadAccount(std::filesystem::path(TCG_SOURCE_DIR) / "config/accounts/1.toml", TCG_SOURCE_DIR);
  REQUIRE(c.marketSell.size() == 9);
  CHECK(c.marketSell[0] == 809u);
}

TEST_CASE("mode tk and [tk]") {
  std::string t = kBase;
  t.replace(t.find("role = \"Nick\""), 13, "role = \"Nick\"\nmode = \"tk\"");
  CHECK_THROWS(config::loadAccount(write(t), "/repo"));  // [farm] (combat) is required
  t += "[farm]\nskills = [1111]\n[tk]\ntiers = [\"70-74\"]\nmax_cycles = 3\nshop_index = 3\nfly_min_m = 250\nfly_altitude_m = "
       "80\n";
  auto c = config::loadAccount(write(t), "/repo");
  CHECK(c.mode == config::AccountConfig::Mode::Tk);
  CHECK(c.tk.tiers == std::set<std::string>{"70-74"});
  CHECK(c.tk.maxCycles == 3);
  CHECK(c.tk.shopIndex == 3);
  CHECK(c.tk.flyMinM == 250);
  CHECK(c.tk.flyAltitudeM == 80);
  auto bad = t;
  bad.replace(bad.find("\"70-74\"]"), 8, "\"99-99\"]");
  CHECK_THROWS(config::loadAccount(write(bad), "/repo"));
}

TEST_CASE("repository profile for Account 2: level-60 Route by air, TK kept") {
  auto c = config::loadAccount(std::filesystem::path(TCG_SOURCE_DIR) / "config/accounts/2.toml", TCG_SOURCE_DIR);
  CHECK(c.mode == config::AccountConfig::Mode::Gather);
  CHECK(c.route.mineTids == std::set<std::uint32_t>{3077, 3082, 3087, 3092});
  CHECK(c.route.flyMinM == 30);
  CHECK_FALSE(c.route.useMemory);  // off unless asked for
  CHECK(c.route.flyAltitudeM == 60);
  CHECK(c.tk.tiers.contains("70-74"));
}

TEST_CASE("[tk] variant must be a Por Justiça monster") {
  std::string t = kBase;
  t.replace(t.find("role = \"Nick\""), 13, "role = \"Nick\"\nmode = \"tk\"");
  t += "[farm]\nskills = [1111]\n[tk]\nvariant = 7059\n";
  CHECK(config::loadAccount(write(t), "/repo").tk.variant == 7059);
  t.replace(t.find("7059"), 4, "1234");
  CHECK_THROWS(config::loadAccount(write(t), "/repo"));
}

TEST_CASE("config: Route trails (with optional heights) and avoid zones") {
  auto c = config::loadAccount(
      write(std::string(kBase) + "trails = [[[0, 0], [10, 10, 120]]]\navoid = [[[1, 1], [2, 1], [2, 2]]]\n"), "/r");
  REQUIRE(c.route.air.trails.size() == 1);
  CHECK(c.route.air.trails[0][1].alt == 120);
  CHECK(c.route.air.avoid.size() == 1);
  CHECK_THROWS(config::loadAccount(write(std::string(kBase) + "avoid = [[[1, 1], [2, 1]]]\n"), "/r"));
}

TEST_CASE("config: rush_min_m is off by default and needs a Route that stays in the air") {
  CHECK(config::loadAccount(write(kBase), "/r").route.rushMinM == 0);
  const std::string air = std::string(kBase) + "fly_min_m = 30\nstay_airborne = true\n";
  CHECK(config::loadAccount(write(air + "rush_min_m = 200\n"), "/r").route.rushMinM == 200);
  CHECK_THROWS(config::loadAccount(write(air + "rush_min_m = 20\n"), "/r"));
  CHECK_THROWS(config::loadAccount(write(std::string(kBase) + "rush_min_m = 200\n"), "/r"));
}

TEST_CASE("[mount]: off by default, strict") {
  auto d = config::loadAccount(write(kBase), "/r");
  CHECK_FALSE(d.mount.ride);
  CHECK_FALSE(d.mount.feed);
  auto c = config::loadAccount(write(std::string(kBase) + "[mount]\nride = true\nfeed = true\nmin_m = 120\nspeed = 9.5\n"), "/r");
  CHECK(c.mount.ride);
  CHECK(c.mount.feed);
  CHECK(c.mount.minM == 120);
  CHECK(c.mount.speedMps == 9.5);
  CHECK_THROWS(config::loadAccount(write(std::string(kBase) + "[mount]\nmin_m = 5\n"), "/r"));
  CHECK_THROWS(config::loadAccount(write(std::string(kBase) + "[mount]\nwater = true\n"), "/r"));
}

TEST_CASE("[quest]: off by default, needs mode = \"farm\", strict") {
  auto d = config::loadAccount(write(kBase), "/r");
  CHECK_FALSE(d.questActiveOnly);
  CHECK_FALSE(d.worldObstacles);  // off unless asked for
  CHECK(d.questResumeDelayMs == 20'000);
  CHECK_THROWS_WITH(config::loadAccount(write(std::string(kBase) + "[quest]\nactive_only = true\n"), "/r"),
                    Catch::Matchers::ContainsSubstring("mode"));
  std::string farm = kBase;
  farm.replace(farm.find("role = \"Nick\""), 13, "role = \"Nick\"\nmode = \"farm\"");
  farm += "[farm]\nground = [1, 2]\nskills = [1]\n[quest]\nactive_only = true\n";
  auto c = config::loadAccount(write(farm + "resume_delay_s = 30\n"), "/r");
  CHECK(c.questActiveOnly);
  CHECK(c.questResumeDelayMs == 30'000);
  CHECK_THROWS(config::loadAccount(write(farm + "resume_delay_s = 1\n"), "/r"));
  CHECK(c.questHuntRangeM == 500);
  CHECK_FALSE(c.questHandIn);
  CHECK(config::loadAccount(write(farm + "hand_in = \"auto\"\n"), "/r").questHandIn);
  CHECK_THROWS(config::loadAccount(write(farm + "hand_in = \"yes\"\n"), "/r"));
  CHECK(config::loadAccount(write(farm + "hunt_range_m = 800\n"), "/r").questHuntRangeM == 800);
  CHECK_THROWS(config::loadAccount(write(farm + "hunt_range_m = 10\n"), "/r"));
  CHECK_THROWS_WITH(config::loadAccount(write(farm + "typo = 1\n"), "/r"), Catch::Matchers::ContainsSubstring("unknown key"));
}

TEST_CASE("an Account is found by its name as written, as spoken and as speech recognition hears it") {
  auto root = std::filesystem::temp_directory_path() / ("tcg-names-" + std::to_string(::getpid()));
  std::filesystem::create_directories(root / "config");
  std::ofstream(root / "config/names.toml") << "[names]\n1 = [\"heliowb\", \"LWB\"]\n3 = [\"H\u00e9lio WB God\", \"LWB God\"]\n";
  using tcg::config::accountNamed;
  CHECK(accountNamed("heliowb", root) == "1");
  CHECK(accountNamed("lwb", root) == "1");
  CHECK(accountNamed("LWB-god", root) == "3");
  CHECK(accountNamed("HelioWBGod", root) == "3");
  CHECK(accountNamed("3", root) == "3");
  CHECK(accountNamed("nobody", root) == "nobody");
  std::filesystem::remove_all(root);
}
