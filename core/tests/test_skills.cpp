#include "game/skills.h"

#include <catch_amalgamated.hpp>
#include <filesystem>

using namespace tcg;

TEST_CASE("skill table: JSON lines, bad lines ignored") {
  auto t = game::parseSkillTable(
      "{\"id\":1111,\"name\":\"x\",\"type\":1,\"cls\":5,\"req_level\":0,\"mp\":2,\"cooldown_ms\":3000,\"execute_ms\":900}\n"
      "garbage\n\n"
      "{\"id\":1097,\"type\":2,\"cls\":5,\"req_level\":14,\"mp\":26,\"cooldown_ms\":60000,\"execute_ms\":0}\n");
  REQUIRE(t.size() == 2);
  CHECK(t.at(1111).cooldownMs == 3000);
  CHECK(t.at(1097).type == game::skill_type::bless);
  CHECK(t.at(1097).requiredLevel == 14);
}

TEST_CASE("shipped re/data/skills.jsonl: Mercenary skills as dumped from elementskill.dll") {
  auto t = game::loadSkillTable(std::filesystem::path(TCG_SOURCE_DIR) / "re/data/skills.jsonl");
  CHECK(t.size() > 2000);
  CHECK(t.at(1111).type == game::skill_type::attack);
  CHECK(t.at(1111).cls == 5);
  CHECK(t.at(1111).cooldownMs == 3000);
  CHECK(t.at(167).cooldownMs == 3'600'000);  // Portal da Cidade, 1 h (matches the live skill object)
  CHECK(t.at(1114).requiredLevel == 3);
}

TEST_CASE("class of a character: the class most learned skills belong to") {
  auto t = game::parseSkillTable(R"({"id":1,"cls":5}
{"id":2,"cls":5}
{"id":3,"cls":-1}
{"id":4,"cls":1})");
  CHECK(game::classOf({1, 2, 3, 4}, t) == 5);
  CHECK(game::classOf({3}, t) == -1);
  CHECK(game::classOf({}, t) == -1);
}
