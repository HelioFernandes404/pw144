#include "fakes.h"
#include "features/farm.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using M = game::Monster;

namespace {
constexpr std::uint32_t kMe = 0x8d4c0;

game::MonsterTemplate tmpl(std::uint32_t tid, const char* name, int level, int hp, int exp) {
  game::MonsterTemplate t;
  t.tid = tid;
  t.name = name;
  t.level = level;
  t.hp = hp;
  t.exp = exp;
  return t;
}

struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::Navigator nav;
  features::FarmEngine eng;
  features::FarmView v;

  static features::FarmConfig cfg() {
    features::FarmConfig c;
    c.x = 0;
    c.z = 0;
    c.radiusM = 40;
    return c;
  }
  static std::unordered_map<std::uint32_t, game::MonsterTemplate> templates() {
    return {{25091, tmpl(25091, "Raia Filhote", 7, 297, 37)},
            {25092, tmpl(25092, "Sereia Fantasma", 7, 297, 39)},
            {25108, tmpl(25108, "Medusa", 9, 475, 47)},
            {30000, tmpl(30000, "Boss", 15, 5000, 900)}};
  }
  explicit Rig(features::FarmConfig c = cfg(), features::NavConfig nc = {})
      : nav(nc, exec, bus, clock), eng(c, templates(), nav, exec, bus, clock) {
    v.host = game::HostState{1, 2, {0, 0, 0}};
    v.action = game::ActionState{};
    v.character = game::Character{kMe, 8, 1000, 0, 7, 5, 7, 41, 0};
    v.vitals = game::Vitals{281, 281, 204, 204, false, false};
    v.monsters = std::vector<M>{};
    v.skills = std::vector<game::Skill>{{167, 1, 0, 3600000}, {1111, 1, 0, 3000}};
    v.items = std::vector<game::InventoryItem>{{3, 8617, 10}, {4, 8618, 1}};
    eng.start(8);
  }
  void tick(std::int64_t ms = 250) {
    clock.advance(ms);
    eng.tick(v);
  }
  M mob(std::uint32_t id, std::uint32_t tid, int level, float x, float z) {
    return M{id, tid, level, 0, 0, 0, true, {x, 0, z}};  // unselected mobs read target 0
  }
};
}  // namespace

TEST_CASE("picks the best exp/HP mob nearby, skips others' fights, too high and outside the ground") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(1, 25108, 9, 5, 0),    // lower exp/HP
                                r.mob(2, 25092, 7, 10, 0),   // best
                                r.mob(3, 30000, 15, 2, 0),   // > level + 3
                                r.mob(4, 25092, 7, 3, 0),    // fights another player
                                r.mob(5, 25092, 7, 60, 0)};  // outside the ground
  (*r.v.monsters)[3].target = 0x1234;
  r.tick();
  REQUIRE(r.exec.count("select") == 1);
  CHECK(r.exec.log[0] == "select 2");
  CHECK(r.exec.log[1] == "attack");
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Fighting);
}

TEST_CASE("fight: skill on cooldown 0, kill counted with exp gain") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  r.v.character->selectedTarget = 2;
  (*r.v.monsters)[0].hp = 297;
  (*r.v.monsters)[0].maxHp = 297;
  (*r.v.monsters)[0].target = kMe;
  r.tick(2000);
  CHECK(r.exec.last() == "cast 1111");
  (*r.v.skills)[1].cooldownMs = 2500;
  r.tick(2000);
  CHECK(r.exec.count("cast") == 1);
  r.v.monsters->clear();  // died and vanished
  r.v.character->exp = 1039;
  r.v.character->selectedTarget = 0;
  r.tick();
  auto k = r.bus.named("farm.kill");
  REQUIRE(k.size() == 1);
  CHECK(k[0].fields["exp"] == 39);
  CHECK(k[0].fields["name"] == "Sereia Fantasma");
  CHECK(r.eng.kills() == 1);
}

TEST_CASE("select refused three times: the mob is skipped") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  for (int i = 0; i < 4; ++i) r.tick(1600);
  CHECK(r.exec.count("select") == 3);
  REQUIRE(r.bus.named("farm.target_skipped").size() == 1);
  CHECK(r.bus.named("farm.target_skipped")[0].fields["reason"] == "select_refused");
  r.tick();
  CHECK(r.exec.count("select") == 3);  // ignored for a while
}

TEST_CASE("a mob attacking us comes first, even an excluded one") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0), r.mob(3, 30000, 15, 20, 0)};
  (*r.v.monsters)[1].target = kMe;
  r.tick();
  CHECK(r.exec.log[0] == "select 3");
  CHECK(r.bus.named("farm.target_chosen")[0].fields["defending"] == true);
}

TEST_CASE("potion below 50% HP; out of potions goes on and meditates at 30%") {
  Rig r;
  r.v.vitals->hp = 120;  // 43%
  r.tick();
  CHECK(r.exec.log[0] == "useitem 3");
  r.tick(1000);
  CHECK(r.exec.count("useitem") == 1);  // gap
  r.v.items->clear();
  r.tick(10'000);
  r.tick(10'000);
  CHECK(r.bus.named("farm.out_of_potions").size() == 1);  // once
  CHECK(r.eng.phase() != features::FarmEngine::Phase::Stopped);
  r.v.vitals->hp = 80;  // 28%, nobody on us
  r.tick();
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Resting);
}

TEST_CASE("the cheapest HP potion in the bag is used first") {
  Rig r;
  r.v.items = std::vector<game::InventoryItem>{{4, 8618, 1}, {9, 8612, 3}, {3, 8617, 10}};
  r.v.vitals->hp = 120;
  r.tick();
  CHECK(r.exec.log[0] == "useitem 3");
  r.v.items = std::vector<game::InventoryItem>{{4, 8618, 1}, {9, 8612, 3}};
  r.tick(10'001);
  CHECK(r.exec.last() == "useitem 4");
}

TEST_CASE("no meditation in the loop by default: 64% HP keeps fighting") {
  Rig r;
  r.v.vitals->hp = 180;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Fighting);
  CHECK(r.exec.count("sit") == 0);
}

TEST_CASE("rest (when enabled) below 70% HP, retry sitting, stand when recovered") {
  features::FarmConfig c = Rig::cfg();
  c.restHpPct = 70;
  c.restMpPct = 50;
  Rig r(c);
  r.v.vitals->hp = 180;  // 64%
  r.tick();
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Resting);
  r.tick();
  CHECK(r.exec.last() == "sit");
  r.tick(2100);  // the server refused: retry
  CHECK(r.exec.count("sit") == 2);
  r.v.vitals->sitting = true;
  r.v.vitals->hp = 275;
  r.tick(2100);
  CHECK(r.exec.last() == "stand");
  CHECK(r.bus.named("farm.rest_ended")[0].fields["reason"] == "recovered");
}

TEST_CASE("no meditation while an HP amulet is worn; it comes back when the amulet is gone") {
  features::FarmConfig c = Rig::cfg();
  c.restHpPct = 70;
  Rig r(c);
  r.v.vitals->hp = 100;  // 36%
  r.v.hpAmulet = true;
  r.tick();
  r.tick();
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Seeking);
  CHECK(r.exec.count("sit") == 0);
  r.v.hpAmulet = false;
  r.tick();
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Resting);
  r.v.hpAmulet = true;  // worn again half way
  r.tick();
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Seeking);
}

TEST_CASE("outside the ground: walk back to its center") {
  Rig r;
  r.v.host->position = {100, 5, 0};
  r.tick();
  r.tick();
  CHECK(r.exec.last() == "moveto 0 0");
  r.v.host->position = {10, 5, 0};
  r.tick();
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Seeking);
}

TEST_CASE("death: wait for the revive, meditate, walk back; 3 deaths in a row stop it") {
  Rig r;
  r.v.vitals->dead = true;
  r.tick();
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Dead);
  r.tick(5000);
  CHECK(r.exec.log.empty());  // HostMonitor sends the revive
  r.v.vitals = game::Vitals{35, 281, 25, 204, false, false};
  r.v.host->position = {300, 0, 300};  // in town
  r.tick();
  CHECK(r.bus.named("farm.recovered").size() == 1);
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Resting);
  r.tick();
  CHECK(r.exec.last() == "sit");
  r.v.vitals->sitting = true;
  r.v.vitals->hp = 260;
  r.tick(2100);
  r.tick();
  r.tick();
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Returning);
  CHECK(r.exec.last() == "moveto 0 0");

  // lower band for 30 min: a lv 11 mob (8 + 3) is not chosen now
  r.v.host->position = {0, 0, 0};
  r.v.monsters = std::vector<M>{r.mob(9, 25108, 11, 3, 0)};
  r.tick();
  r.tick();
  CHECK(r.exec.count("select") == 0);

  for (int d = 2; d <= 3; ++d) {
    r.v.vitals->dead = true;
    r.tick();
    r.v.vitals->dead = false;
    r.tick();
  }
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Stopped);
  CHECK(r.bus.named("farm.stopped")[0].fields["reason"] == "died_3_in_a_row");
}

TEST_CASE("kill seen as a cleared selection plus an exp gain (HP reads 0/0 again)") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  r.v.character->selectedTarget = 2;
  (*r.v.monsters)[0].hp = 120;
  (*r.v.monsters)[0].maxHp = 297;
  r.tick(1000);
  (*r.v.monsters)[0].hp = 0;  // what the Client shows after the death
  (*r.v.monsters)[0].maxHp = 0;
  (*r.v.monsters)[0].target = 0;
  r.v.character->selectedTarget = 0;
  r.v.character->exp = 1039;
  r.tick();
  CHECK(r.bus.named("farm.kill").size() == 1);
  CHECK(r.bus.named("farm.target_skipped").empty());
}

TEST_CASE("an unselectable target does not spend select attempts") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  (*r.v.monsters)[0].selectable = false;
  for (int i = 0; i < 6; ++i) r.tick(1600);
  CHECK(r.exec.count("select") == 1);
  CHECK(r.bus.named("farm.target_skipped").empty());
  (*r.v.monsters)[0].selectable = true;
  r.tick(1600);
  CHECK(r.exec.count("select") == 2);
}

TEST_CASE("loot: potions near our kill are picked up; far ones and other items are not") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 20, 0)};
  r.tick();
  r.v.character->selectedTarget = 2;
  (*r.v.monsters)[0].hp = 100;
  (*r.v.monsters)[0].maxHp = 297;
  r.tick();
  r.v.monsters->clear();
  r.v.character->selectedTarget = 0;
  r.v.character->exp = 1039;
  r.v.groundItems = std::vector<game::GroundItem>{{0xc1, 8618, {21, 0, 1}},   // potion at the kill spot
                                                  {0xc2, 335, {20, 0, 0}},    // not a potion
                                                  {0xc3, 8648, {60, 0, 0}}};  // potion far from our kill
  r.tick();                                                                   // kill
  r.tick();
  CHECK(r.exec.last() == "pickup 193");
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Looting);
  r.v.groundItems->erase(r.v.groundItems->begin());
  r.tick();
  REQUIRE(r.bus.named("farm.looted").size() == 1);
  CHECK(r.bus.named("farm.looted")[0].fields["tid"] == 8618);
  r.tick();
  CHECK(r.exec.count("pickup") == 1);
}

TEST_CASE("loot: an item that stays (another player's) is given up after the timeout") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 5, 0)};
  r.tick();
  r.v.character->selectedTarget = 2;
  r.tick();
  r.v.monsters->clear();
  r.v.character->selectedTarget = 0;
  r.v.character->exp = 1039;
  r.v.groundItems = std::vector<game::GroundItem>{{0xc1, 8617, {5, 0, 0}}};
  r.tick();
  r.tick();
  for (int i = 0; i < 9; ++i) r.tick(2500);
  CHECK(r.bus.named("farm.loot_skipped").size() == 1);
  CHECK(r.exec.count("pickup") > 1);  // re-issued while idle
  auto picks = r.exec.count("pickup");
  r.tick();
  CHECK(r.exec.count("pickup") == picks);  // ignored now
}

TEST_CASE("mobs near another player are left alone; a player staying in the ground is reported") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0), r.mob(3, 25091, 7, 30, 0)};
  r.v.players = std::vector<game::OtherPlayer>{{0x70fb0, {5, 0, 0}}};
  r.tick();
  CHECK(r.exec.log[0] == "select 3");
  r.eng.stop();
  r.eng.start(8);
  r.v.monsters->clear();
  for (int i = 0; i < 26; ++i) r.tick(5000);
  REQUIRE(r.bus.named("farm.ground_crowded").size() == 1);
  CHECK(r.bus.named("farm.ground_crowded")[0].fields["player_id"] == 0x70fb0);
}

TEST_CASE("stuck on a target (no damage, not closer) for 15 s: unreachable, skipped for 5 min") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 20, 0)};
  r.tick();
  r.v.character->selectedTarget = 2;
  (*r.v.monsters)[0].hp = 297;
  (*r.v.monsters)[0].maxHp = 297;
  r.v.host->position = {5, 0, 0};  // walked closer: progress
  r.tick(5000);
  for (int i = 0; i < 4; ++i) r.tick(4000);  // stays 15 m away, no damage
  auto s = r.bus.named("farm.target_skipped");
  REQUIRE(s.size() == 1);
  CHECK(s[0].fields["reason"] == "unreachable");
  r.tick(120'000);
  CHECK(r.exec.count("select") == 1);  // still ignored after 2 min
}

TEST_CASE("HP <= 20%, mobs on us, no HP potion: flee away from them, then meditate") {
  Rig r;
  r.v.items->clear();
  r.v.vitals->hp = 50;  // 18% of 281
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, -2, 0)};
  (*r.v.monsters)[0].target = kMe;
  r.tick();
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Fleeing);
  CHECK(r.exec.last() == "moveto 60 0");  // away from the mob at x = -2
  REQUIRE(r.bus.named("farm.flee_started").size() == 1);
  r.tick(3100);
  CHECK(r.exec.count("moveto") == 2);
  (*r.v.monsters)[0].target = M::kNoTarget;  // gave up the chase
  r.tick();
  CHECK(r.bus.named("farm.flee_ended")[0].fields["reason"] == "safe");
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Resting);
  r.tick();
  CHECK(r.exec.last() == "sit");
}

TEST_CASE("at 30% HP with mobs on us and potions in the bag: keeps fighting, never picks a new mob") {
  Rig r;
  r.v.vitals->hp = 80;  // 28% of 281
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  CHECK(r.exec.count("select") == 0);  // not attacked: meditate instead of a new fight
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Resting);
}

TEST_CASE("Full DEX points at level up: STR up to the weapon requirement, rest DEX; retried, then reported") {
  features::FarmConfig c = Rig::cfg();
  c.weapons = {{1, 4, 5, 9, 32}, {2, 7, 7, 15, 32}, {3, 10, 9, 22, 32}};
  Rig r(c);
  r.v.character->level = 10;
  r.v.character->str = 7;
  r.v.character->unspentPoints = 5;
  r.tick();
  CHECK(r.exec.log[0] == "points 0 0 2 3");
  auto e = r.bus.named("farm.points_spent");
  REQUIRE(e.size() == 1);
  CHECK(e[0].fields["str_target"] == 9);
  r.tick(1000);
  CHECK(r.exec.count("points") == 1);  // waits for the server
  r.tick(5000);
  r.tick(5000);
  CHECK(r.exec.count("points") == 3);
  r.tick(5000);
  r.tick(5000);
  CHECK(r.exec.count("points") == 3);
  CHECK(r.bus.named("farm.points_failed").size() == 1);
  r.v.character->unspentPoints = 0;
  r.tick(5000);
  r.v.character->unspentPoints = 5;  // next level
  r.tick();
  CHECK(r.exec.count("points") == 4);
}

TEST_CASE("Feiticeira points: STR up to the arcane armor requirement, capped, rest INT; unknown class: none") {
  features::FarmConfig c = Rig::cfg();
  c.classId = 3;
  c.arcaneArmor = {{157, 12, 9, 0, 8}, {1871, 60, 34, 0, 8}, {25946, 100, 54, 0, 8}, {9, 103, 57, 0, 8}};
  Rig r(c);
  r.v.character->level = 12;
  r.v.character->str = 7;
  r.v.character->unspentPoints = 5;
  r.tick();
  CHECK(r.exec.log[0] == "points 0 3 2 0");
  auto e = r.bus.named("farm.points_spent");
  REQUIRE(e.size() == 1);
  CHECK(e[0].fields["str_target"] == 9);
  CHECK(e[0].fields["intel"] == 3);

  features::FarmConfig c2 = Rig::cfg();
  c2.classId = 3;
  c2.arcaneArmor = c.arcaneArmor;
  Rig r2(c2);
  r2.v.character->level = 105;
  r2.v.character->str = 54;
  r2.v.character->unspentPoints = 5;
  r2.tick();
  CHECK(r2.exec.log[0] == "points 0 5 0 0");  // 57 needed at 103, capped at 54

  features::FarmConfig c3 = Rig::cfg();
  c3.classId = -1;
  Rig r3(c3);
  r3.v.character->unspentPoints = 5;
  r3.tick();
  CHECK(r3.exec.count("points") == 0);
}

TEST_CASE("auto Rotation: learned curse first, then longest cooldown; MP and exclusions respected; buffs between fights") {
  features::FarmConfig c = Rig::cfg();
  c.skills = {};
  c.buffs = {1097};
  c.buffEveryMs = 60'000;
  auto add = [&](int id, int type, int cls, int mp, int cd) {
    c.skillTable[id] = game::SkillInfo{id, "", type, cls, 0, mp, cd, 0};
  };
  add(1111, 1, 5, 2, 3000);
  add(1118, 1, 5, 10, 6000);
  add(1121, 1, 5, 500, 8000);  // not enough MP
  add(1180, 3, 5, 40, 15000);  // curse
  add(167, 2, 255, 0, 3'600'000);
  add(1097, 2, 5, 26, 60000);
  add(1, 1, 0, 2, 3000);  // another class
  Rig r(c);
  r.v.skills = std::vector<game::Skill>{{1111, 1, 0, 3000},     {1118, 1, 0, 6000},  {1121, 1, 0, 8000}, {1180, 1, 0, 15000},
                                        {167, 1, 0, 3'600'000}, {1097, 1, 0, 60000}, {1, 1, 0, 3000}};
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  CHECK(r.exec.log[0] == "cast 1097");  // buff before the pull
  r.tick(400);
  CHECK(r.exec.count("select") == 1);
  r.v.character->selectedTarget = 2;
  (*r.v.monsters)[0].maxHp = 297;
  (*r.v.monsters)[0].hp = 297;
  r.tick(100);
  CHECK(r.exec.last() == "cast 1180");
  (*r.v.skills)[3].cooldownMs = 15000;
  r.tick(2000);
  CHECK(r.exec.last() == "cast 1118");
  (*r.v.skills)[1].cooldownMs = 6000;
  r.tick(2000);
  CHECK(r.exec.last() == "cast 1111");
  CHECK(r.exec.count("cast 167") == 0);
  CHECK(r.exec.count("cast 1121") == 0);
  CHECK(r.exec.count("cast 1 ") == 0);
}

TEST_CASE("WB buffs: only the missing one, Presas Venenosas through the tiger form and back, also in a fight") {
  features::FarmConfig c = Rig::cfg();
  c.skills = {}, c.combo = {}, c.buffs = {82, 83, 155};
  for (auto [id, ms] : {std::pair{82, 2000}, {83, 2000}, {155, 2000}, {112, 0}})
    c.skillTable[id] = game::SkillInfo{id, "", 2, 4, 0, 20, 3000, ms};
  Rig r(c);
  r.v.skills = std::vector<game::Skill>{{82, 10, 0, 3000}, {83, 6, 0, 3000}, {112, 3, 0, 3000}, {155, 9, 0, 15000}};
  r.v.effects = std::vector<int>{28, 40};
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  CHECK(r.exec.log == std::vector<std::string>{"cast 83"});
  r.tick(1000);
  CHECK(r.exec.count("select") == 0);  // the cast is not cut short
  r.v.effects = std::vector<int>{28, 40, 66};
  r.tick(2000);
  CHECK(r.exec.count("select") == 1);
  r.v.character->selectedTarget = 2;
  (*r.v.monsters)[0].maxHp = (*r.v.monsters)[0].hp = 297;
  r.v.effects = std::vector<int>{28, 66};
  r.tick(100);
  CHECK(r.exec.last() == "cast 112");
  r.tick(600);
  CHECK(r.exec.count("cast 112") == 1);  // the form takes a moment to show
  r.v.effects = std::vector<int>{28, 47, 66};
  r.tick(1000);
  CHECK(r.exec.last() == "cast 155");
  r.v.effects = std::vector<int>{28, 40, 47, 66};
  r.tick(2600);
  CHECK(r.exec.last() == "cast 112");
  CHECK(r.exec.count("cast 112") == 2);
  r.v.effects = std::vector<int>{28, 40, 66};
  r.tick(1600);
  CHECK(r.exec.count("cast") == 4);
}

TEST_CASE("ground too low for the level: move to the nearest ground +1 (else 0..+2), once per level") {
  features::FarmConfig c = Rig::cfg();
  c.grounds = {{0, 0, 30, 7, 6, "here lv7"},        {300, 0, 40, 10, 6, "lv10 near"},
               {200, 0, 40, 9, 6, "lv9 nearer"},    {250, 0, 20, 10, 2, "lv10 too few points"},
               {900, 0, 40, 10, 6, "lv10 too far"}, {150, 0, 40, 12, 6, "lv12 above band"}};
  Rig r(c);
  r.v.character->level = 9;
  r.tick();
  auto e = r.bus.named("farm.ground_changed");
  REQUIRE(e.size() == 1);
  CHECK(e[0].fields["name"] == "lv10 near");
  CHECK(e[0].fields["radius_m"] == 55.0);
  CHECK(r.eng.phase() == features::FarmEngine::Phase::Returning);
  r.tick();
  CHECK(r.exec.last() == "moveto 300 0");
  r.v.host->position = {300, 0, 0};
  for (int i = 0; i < 3; ++i) r.tick(1000);
  CHECK(r.bus.named("farm.ground_changed").size() == 1);  // lv10 ground at lv9: stays
}

TEST_CASE("ground at the character's level: stays") {
  features::FarmConfig c = Rig::cfg();
  c.grounds = {{0, 0, 30, 7, 6, "here lv7"}, {300, 0, 40, 9, 6, "lv9"}};
  Rig r(c);  // level 8
  r.tick();
  CHECK(r.bus.named("farm.ground_changed").empty());
}

TEST_CASE("three unreachable targets in a row: the character steps out of where it is stuck") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 20, 0), r.mob(3, 25092, 7, 0, 20), r.mob(4, 25092, 7, -20, 0)};
  for (std::uint32_t id : {2u, 3u, 4u}) {
    r.tick();
    r.v.character->selectedTarget = id;
    for (auto& m : *r.v.monsters) m.hp = m.maxHp = 297;
    for (int i = 0; i < 5; ++i) r.tick(4000);  // never closer, no damage
    r.v.character->selectedTarget = 0;
  }
  auto s = r.bus.named("farm.target_skipped");
  REQUIRE(s.size() >= 4);
  int escapes = 0;
  for (auto& e : s) escapes += e.fields["reason"] == "escape";
  CHECK(escapes == 1);
  CHECK(r.exec.count("moveto 15 0") == 1);  // first escape: east, 15 m
}

TEST_CASE("stepping out fails twice: Portal da Cidade, and mobs near the trap are ignored") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 20, 0),  r.mob(3, 25092, 7, 0, 20),  r.mob(4, 25092, 7, -20, 0),
                                r.mob(5, 25092, 7, 0, -20), r.mob(6, 25092, 7, 14, 14), r.mob(7, 25092, 7, -14, -14),
                                r.mob(8, 25092, 7, 5, 5)};
  for (int round = 0; round < 7 && r.exec.count("cast 167") == 0; ++round) {
    r.tick();
    auto sel = r.exec.last().rfind("select ", 0) == 0 ? std::stoul(r.exec.last().substr(7)) : 0;
    if (!sel) {
      for (auto& l : r.exec.log)
        if (l.rfind("select ", 0) == 0) sel = std::stoul(l.substr(7));
    }
    r.v.character->selectedTarget = static_cast<std::uint32_t>(sel);
    for (auto& m : *r.v.monsters) m.hp = m.maxHp = 297;
    for (int i = 0; i < 5; ++i) r.tick(4000);
    r.v.character->selectedTarget = 0;
    r.tick(7000);  // escape window over, never moved
  }
  CHECK(r.exec.count("cast 167") == 1);
  int recalls = 0;
  for (auto& e : r.bus.named("farm.target_skipped")) recalls += e.fields["reason"] == "recall";
  CHECK(recalls == 1);
  // Nothing moves the character while Portal da Cidade casts (12 s of the 15 s hold).
  auto sent = r.exec.log.size();
  for (int i = 0; i < 3; ++i) r.tick(4000);
  CHECK(r.exec.log.size() == sent);
  // The ground (centre 0,0, radius 40, the trap at 0,0) moved 70 m away, so returning does not walk back in.
  r.eng.stop("test");
  r.eng.setGround(0, 0);
  r.eng.start(8);
  r.v.monsters->clear();
  r.v.host->position = {200, 0, 0};
  for (int i = 0; i < 3; ++i) r.tick(4000);
  CHECK(r.exec.last() == "moveto 70 0");
}

TEST_CASE("grounds on another island are never chosen") {
  auto c = Rig::cfg();
  c.grounds = {{0, 0, 30, 8, 6, "home"}, {520, 0, 30, 8, 6, "other island"}, {750, 0, 30, 8, 6, "same island"}};
  c.reachable = [](float, float, float bx, float) { return bx != 520; };
  Rig r(c);
  r.v.monsters->clear();
  r.v.host->position = {500, 0, 0};
  for (int i = 0; i < 60 && r.bus.named("farm.ground_changed").empty(); ++i) r.tick(4000);
  REQUIRE(r.bus.named("farm.ground_changed").size() == 1);
  CHECK(r.bus.named("farm.ground_changed")[0].fields["name"] == "same island");
}

TEST_CASE("with a Navigator the way back to the ground is its trip; a failed trip hunts near, once") {
  auto c = Rig::cfg();
  c.grounds = {{0, 0, 30, 8, 6, "home"}, {700, 0, 30, 8, 6, "near me"}};
  features::NavConfig nc;
  nc.allowRecall = false;
  Rig r(c, nc);
  r.v.monsters->clear();
  r.v.host->position = {500, 0, 0};  // never moves
  for (int i = 0; i < 40 && r.bus.named("farm.ground_changed").empty(); ++i) r.tick(2000);
  CHECK(r.bus.named("nav.started").size() >= 1);
  CHECK(r.bus.named("nav.failed").size() == 1);
  REQUIRE(r.bus.named("farm.ground_changed").size() == 1);
  CHECK(r.bus.named("farm.ground_changed")[0].fields["name"] == "near me");
}

TEST_CASE("with a Navigator, a ground on another island is swapped for a reachable one before walking") {
  auto c = Rig::cfg();
  c.grounds = {{0, 0, 30, 8, 6, "home"}, {700, 0, 30, 8, 6, "same island"}};
  c.reachable = [](float, float, float bx, float) { return bx != 0; };  // home is across the sea
  Rig r(c);
  r.v.monsters->clear();
  r.v.host->position = {500, 0, 0};
  for (int i = 0; i < 6 && r.bus.named("nav.started").empty(); ++i) r.tick(2000);
  REQUIRE(r.bus.named("farm.ground_changed").size() == 1);
  CHECK(r.bus.named("farm.ground_changed")[0].fields["name"] == "same island");
  REQUIRE(r.bus.named("nav.started").size() == 1);
  CHECK(r.bus.named("nav.started")[0].fields["x"] == 700);
}

TEST_CASE("a quest's monster is taken next to another player, but never out of someone's fight") {
  Rig r;
  r.eng.stop();
  r.eng.setTargets({25092});
  r.eng.start(8);
  auto m = r.mob(2, 25092, 7, 3, 0);
  m.target = 0x70fb0;
  r.v.monsters = std::vector<M>{m};
  r.v.players = std::vector<game::OtherPlayer>{{0x70fb0, {5, 0, 0}}};
  r.tick();
  CHECK(r.exec.count("select") == 0);
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  CHECK(r.exec.count("select") == 1);
}

TEST_CASE("a party member's monster is fought together, before and after it is hurt") {
  Rig r;
  r.eng.stop();
  r.eng.setTargets({25092});
  r.eng.start(8);
  auto m = r.mob(2, 25092, 7, 3, 0);
  m.target = 0x70fb0;
  r.v.monsters = std::vector<M>{m};
  r.v.players = std::vector<game::OtherPlayer>{{0x70fb0, {5, 0, 0}}};
  r.v.mates = {0x70fb0};
  r.tick();
  REQUIRE(r.exec.count("select") == 1);
  r.v.character->selectedTarget = 2;
  m.maxHp = 100, m.hp = 40;
  r.v.monsters = std::vector<M>{m};
  r.tick();
  CHECK(r.bus.named("farm.target_skipped").empty());
  r.v.mates.clear();  // the party ended: a stranger's fight again
  r.tick();
  REQUIRE(r.bus.named("farm.target_skipped").size() == 1);
  CHECK(r.bus.named("farm.target_skipped")[0].fields["reason"] == "taken");
}

TEST_CASE("in the air (not on a Navigator flight) the farm lands before it fights") {
  Rig r;
  r.exec.fly = true;
  r.v.motion = game::Motion{1, 2, 0};
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  CHECK(r.exec.last() == "land");
  CHECK(r.exec.count("select") == 0);
  r.tick(1000);
  CHECK(r.exec.count("land") == 1);    // one toggle per retry window
  r.v.motion = game::Motion{0, 0, 0};  // on the ground
  r.tick();
  CHECK(r.exec.count("select") == 1);
}

TEST_CASE("the mob just killed is not a new attacker while its body is still listed") {
  Rig r;
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0), r.mob(3, 25092, 7, 6, 0)};
  for (auto& m : *r.v.monsters) m.target = kMe;
  r.tick();
  r.v.character->selectedTarget = 2;
  r.tick();
  r.v.character->selectedTarget = 0;  // HP reads 0/0 again, its target still us
  r.v.character->exp += 50;
  r.tick();
  REQUIRE(r.bus.named("farm.kill").size() == 1);
  r.tick();
  CHECK(r.bus.named("farm.target_chosen").back().fields["id"] == 3);
}

TEST_CASE("guards: a shield inside the fight, only when hurt or outnumbered, then the combo goes on") {
  auto c = Rig::cfg();
  c.combo = {128, 127, 125};
  c.guards = {19};
  c.guardHpPct = 70;
  c.guardAttackers = 2;
  Rig r(c);
  r.v.skills =
      std::vector<game::Skill>{{19, 1, 0, 30000}, {125, 1, 0, 1000}, {126, 1, 0, 8000}, {127, 1, 0, 3000}, {128, 1, 0, 8000}};
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  r.v.character->selectedTarget = 2;
  (*r.v.monsters)[0].hp = 297;
  (*r.v.monsters)[0].maxHp = 297;
  (*r.v.monsters)[0].target = kMe;
  r.v.vitals->hp = r.v.vitals->maxHp;
  r.tick(2000);
  CHECK(r.exec.last() == "cast 128");  // one attacker, full HP: no shield
  SECTION("hurt") { r.v.vitals->hp = r.v.vitals->maxHp * 6 / 10; }
  SECTION("outnumbered") {
    r.v.monsters->push_back(r.mob(3, 25092, 7, 4, 0));
    r.v.monsters->back().target = kMe;
  }
  r.tick(2000);
  CHECK(r.exec.last() == "cast 19");
  (*r.v.skills)[0].cooldownMs = 30000;
  (*r.v.skills)[4].cooldownMs = 8000;
  r.tick(2000);
  CHECK(r.exec.last() == "cast 127");
  CHECK(r.exec.count("cast 126") == 0);
}

TEST_CASE("combo: the listed skills in order, first one off cooldown; normal attacks fill the gaps") {
  auto c = Rig::cfg();
  c.combo = {104, 102, 195};
  Rig r(c);
  r.v.skills = std::vector<game::Skill>{{102, 1, 0, 3000}, {104, 1, 0, 6000}, {195, 1, 0, 8000}, {1111, 1, 0, 3000}};
  r.v.monsters = std::vector<M>{r.mob(2, 25092, 7, 3, 0)};
  r.tick();
  r.v.character->selectedTarget = 2;
  (*r.v.monsters)[0].hp = 297;
  (*r.v.monsters)[0].maxHp = 297;
  (*r.v.monsters)[0].target = kMe;
  r.tick(2000);
  CHECK(r.exec.last() == "cast 104");
  (*r.v.skills)[1].cooldownMs = 6000;
  r.tick(2000);
  CHECK(r.exec.last() == "cast 102");
  (*r.v.skills)[0].cooldownMs = 3000;
  r.tick(2000);
  CHECK(r.exec.last() == "cast 195");
  (*r.v.skills)[2].cooldownMs = 8000;
  r.v.action->kind = game::ActionKind::Idle;
  r.tick(2000);
  r.tick(4000);
  CHECK(r.exec.count("cast 1111") == 0);  // not in the combo
  CHECK(r.exec.last() == "attack");
}
