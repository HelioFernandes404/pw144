#include "fixture.h"
#include "game/map_mines.h"
#include "game/reader.h"

#include <catch_amalgamated.hpp>

#include <array>

using namespace tcg;

TEST_CASE("GameReader reads host, action and Mines from the object graph") {
  test::WorldFixture w;
  w.setPosition(2335, 120, -3060);
  w.setMines({{0xc0101801, 3079, 2340, 121, -3062}, {0xc0101802, 3074, 2400, 118, -3048}, {0xc0101803, 999999, 0, 0, 0}});
  game::GameReader r(w.mem);
  auto host = r.host();
  REQUIRE(host);
  CHECK(host->position.x == 2335.0f);
  auto mines = r.mines(*host);
  REQUIRE(mines);
  REQUIRE(mines->size() == 2);  // unknown tid ignored
  for (auto& m : *mines) CHECK(m.info != nullptr);

  w.setAction(offsets::constants::action_id::gather, true, 3079);
  auto a = r.action(*host);
  REQUIRE(a);
  CHECK(a->kind == game::ActionKind::Gathering);
  CHECK(a->gatherTid == 3079u);
  w.setAction(offsets::constants::action_id::move, false);
  CHECK(r.action(*host)->kind == game::ActionKind::Moving);
}

TEST_CASE("GameReader refuses a wrong vtable and cyclic tables") {
  test::WorldFixture w;
  w.mem.put<std::uint32_t>(test::WorldFixture::kHost, 0x12345678);
  CHECK_FALSE(game::GameReader(w.mem).host());

  test::WorldFixture c;
  c.setMines({{1, 3079, 0, 0, 0}});
  // node points to itself
  std::uint32_t node = *c.mem.u32(test::WorldFixture::kBuckets + 4 * 1);
  c.mem.put<std::uint32_t>(node, node);
  game::GameReader r(c.mem);
  CHECK_FALSE(r.mines(*r.host()));
}

TEST_CASE("move order: kind and destination of the walk in progress") {
  test::WorldFixture w;
  w.setAction(offsets::constants::action_id::move, false);
  game::GameReader r(w.mem);
  auto host = r.host();
  REQUIRE(host);
  CHECK_FALSE(r.moveOrder(*host));  // another action
  constexpr std::uint32_t kWork = 0x2a000000;
  w.zero(kWork, 0x100);
  w.mem.put<std::uint32_t>(kWork, offsets::move_work::vtable);
  w.mem.put<std::uint32_t>(kWork + offsets::move_work::kind, 5);
  w.mem.put(kWork + offsets::move_work::destination, platform::Vec3{-306.9F, 222.8F, -1983.1F});  // live 2026-12-22
  w.mem.put<std::uint32_t>(test::WorldFixture::kActions, kWork);
  auto o = r.moveOrder(*host);
  REQUIRE(o);
  CHECK(o->kind == game::MoveOrder::AutoPath);
  CHECK(o->to.x == -306.9F);
  CHECK(o->to.z == -1983.1F);
}

TEST_CASE("Mine catalog maps groups to categories") {
  REQUIRE(game::findMine(3074));
  CHECK(game::findMine(3074)->category == game::MineCategory::Wood);
  CHECK(game::findMine(3079)->category == game::MineCategory::Metal);
  CHECK(game::parseCategory("herb") == game::MineCategory::Herb);
  CHECK_FALSE(game::parseCategory("chest"));
}

TEST_CASE("GameReader reads vitals and inventory space") {
  using test::WorldFixture;
  WorldFixture w;
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::cur_hp, 250);
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::max_hp, 281);
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::cur_mp, 204);
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::max_mp, 204);
  game::GameReader r(w.mem);
  auto v = r.vitals(*r.host());
  REQUIRE(v);
  CHECK(v->hp == 250);
  CHECK(v->maxHp == 281);
  CHECK_FALSE(v->dead);
  w.mem.put<std::uint32_t>(WorldFixture::kHost + 0x764, 0x80);
  CHECK(r.vitals(*r.host())->dead);
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::cur_hp, 999);  // > max: layout changed
  CHECK_FALSE(r.vitals(*r.host()));

  constexpr std::uint32_t kPack = 0x2300000, kItems = 0x2301000;
  w.zero(kPack, 0x100);
  w.zero(kItems, 0x100);
  w.mem.put<std::uint32_t>(WorldFixture::kHost + 0xf98, kPack);
  w.mem.put<std::uint32_t>(kPack, 0xdf0444);
  w.mem.put<std::uint32_t>(kPack + 0x0c, kItems);
  w.mem.put<std::int32_t>(kPack + 0x10, 4);
  w.mem.put<std::uint32_t>(kItems + 4, 0x2400000);
  w.zero(0x2400000, 0x100);
  w.mem.put<std::uint32_t>(0x2400000 + offsets::item::tid, 8617);
  w.mem.put<std::int32_t>(0x2400000 + offsets::item::count, 10);
  auto inv = r.inventory(*r.host());
  REQUIRE(inv);
  CHECK(inv->capacity == 4);
  CHECK(inv->free == 3);
  auto items = r.items(*r.host());
  REQUIRE(items);
  REQUIRE(items->size() == 1);
  CHECK((*items)[0].slot == 1);
  CHECK((*items)[0].tid == 8617);
  CHECK((*items)[0].count == 10);
  CHECK_FALSE(r.taskItems(*r.host()));                                              // no task pack yet
  w.mem.put<std::uint32_t>(WorldFixture::kHost + offsets::host::task_pack, kPack);  // same layout
  auto quest = r.taskItems(*r.host());
  REQUIRE(quest);
  CHECK(quest->size() == 1);
  CHECK_FALSE(r.equipment(*r.host()));
  w.mem.put<std::uint32_t>(0x2400000 + offsets::item::equip_mask, 0x1000);
  w.mem.put<std::uint32_t>(WorldFixture::kHost + offsets::host::equip_pack, kPack);
  auto worn = r.equipment(*r.host());
  REQUIRE(worn);
  CHECK((*worn)[0].equipMask == 0x1000);
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::cur_hp, 250);
  w.mem.put<std::uint32_t>(WorldFixture::kHost + 0x764, 0x20);
  auto sat = r.vitals(*r.host());
  REQUIRE(sat);
  CHECK(sat->sitting);
  CHECK_FALSE(sat->dead);
}

TEST_CASE("readMapMines decodes the server's map Mine list") {
  using test::WorldFixture;
  WorldFixture w;
  namespace g = offsets::globals;
  w.zero(g::map_mine_types & ~0xfffu, 0x1000);
  w.zero(g::map_mines_valid & ~0xfffu, 0x1000);
  w.zero(g::map_mine_type_count & ~0xfffu, 0x1000);
  w.zero(g::map_mines_last_request_ms & ~0xfffu, 0x1000);
  w.mem.put<std::uint8_t>(g::map_mines_valid, 1);
  w.mem.put<std::uint32_t>(g::map_mines_world_id, 7);
  w.mem.put<std::int32_t>(g::map_mines_count, 2);
  w.mem.put<std::int32_t>(g::map_mine_type_count, 2);
  w.mem.put<std::uint32_t>(g::map_mine_types + 0x18, 3079);
  w.mem.put<std::int16_t>(g::map_mines_entries, 2336);
  w.mem.put<std::int16_t>(g::map_mines_entries + 2, -3130);
  w.mem.put<std::int16_t>(g::map_mines_entries + 4, 1);
  w.mem.put<std::int32_t>(g::map_mines_entries + 0xc + 8, 123456);
  w.mem.put<std::uint32_t>(WorldFixture::kWorld + offsets::world::world_id, 7);
  auto mm = game::readMapMines(w.mem, WorldFixture::kWorld);
  REQUIRE(mm);
  CHECK(mm->valid);
  CHECK(mm->worldId == mm->currentWorld);
  REQUIRE(mm->mines.size() == 2);
  CHECK(mm->mines[0].x == 2336);
  CHECK(mm->mines[0].tid == 3079u);
  CHECK(mm->mines[1].deadlineMs == 123456);
}

TEST_CASE("GameReader reads character, skills and monsters") {
  using test::WorldFixture;
  namespace h = offsets::host;
  WorldFixture w;
  game::GameReader r(w.mem);
  auto host = *r.host();
  w.mem.put<std::uint32_t>(WorldFixture::kHost + h::id, 0x8d4c0);
  w.mem.put<std::int32_t>(WorldFixture::kHost + h::level, 8);
  w.mem.put<std::int32_t>(WorldFixture::kHost + h::exp, 1985);
  w.mem.put<std::int32_t>(WorldFixture::kHost + h::unspent_points, 25);
  w.mem.put<std::int32_t>(WorldFixture::kHost + h::agi, 16);
  w.mem.put<std::uint32_t>(WorldFixture::kHost + h::selected_target, 0x8010cc89);
  auto c = r.character(host);
  REQUIRE(c);
  CHECK(c->level == 8);
  CHECK(c->unspentPoints == 25);
  CHECK(c->agi == 16);
  CHECK(c->selectedTarget == 0x8010cc89);
  w.mem.put<std::int32_t>(WorldFixture::kHost + h::level, 0);  // layout changed
  CHECK_FALSE(r.character(host));

  w.mem.put<std::int32_t>(WorldFixture::kHost + h::money, 12352);
  CHECK(r.money(host) == 12352);
  constexpr std::uint32_t kWaypoints = 0x2400000;
  w.zero(kWaypoints, 0x100);
  w.mem.put<std::uint32_t>(WorldFixture::kHost + h::waypoints, kWaypoints);
  w.mem.put<std::int32_t>(WorldFixture::kHost + h::waypoint_count, 2);
  w.mem.put<std::uint16_t>(kWaypoints, 3501);
  w.mem.put<std::uint16_t>(kWaypoints + 2, 4301);
  auto wps = r.waypoints(host);
  REQUIRE(wps);
  CHECK(*wps == std::vector<std::uint16_t>{3501, 4301});
  w.mem.put<std::int32_t>(WorldFixture::kHost + h::waypoint_count, 5000);  // implausible
  CHECK_FALSE(r.waypoints(host));

  constexpr std::uint32_t kSkillArr = 0x2300000, kSkill = 0x2300100;
  w.zero(kSkillArr, 0x1000);
  w.mem.put<std::uint32_t>(WorldFixture::kHost + h::skills, kSkillArr);
  w.mem.put<std::int32_t>(WorldFixture::kHost + h::skill_count, 1);
  w.mem.put<std::uint32_t>(kSkillArr, kSkill);
  w.mem.put<std::uint32_t>(kSkill, offsets::skill::vtable);
  w.mem.put<std::int32_t>(kSkill + offsets::skill::id, 1111);
  w.mem.put<std::int32_t>(kSkill + offsets::skill::level, 1);
  w.mem.put<std::int32_t>(kSkill + offsets::skill::cooldown, 2850);
  w.mem.put<std::int32_t>(kSkill + offsets::skill::cooldown_max, 3000);
  auto sk = r.skills(host);
  REQUIRE(sk);
  REQUIRE(sk->size() == 1);
  CHECK((*sk)[0].id == 1111);
  CHECK((*sk)[0].cooldownMs == 2850);

  constexpr std::uint32_t kMan = 0x2310000, kBuckets = 0x2311000, kNode = 0x2312000, kMob = 0x2313000, kNpc = 0x2314000,
                          kNode2 = 0x2312100;
  w.zero(kMan, 0x5000);
  w.mem.put<std::uint32_t>(WorldFixture::kWorld + offsets::world::npc_manager, kMan);
  w.mem.put<std::uint32_t>(kMan, offsets::npc_manager::vtable);
  w.mem.put<std::uint32_t>(kMan + offsets::npc_manager::buckets, kBuckets);
  w.mem.put<std::uint32_t>(kMan + offsets::npc_manager::bucket_count, 2);
  w.mem.put<std::uint32_t>(kBuckets, kNode);
  w.mem.put<std::uint32_t>(kNode + offsets::hash_node::next, kNode2);
  w.mem.put<std::uint32_t>(kNode + offsets::hash_node::object, kMob);
  w.mem.put<std::uint32_t>(kNode + offsets::hash_node::key, 0x8010cc82);
  w.mem.put<std::uint32_t>(kNode2 + offsets::hash_node::object, kNpc);  // service NPC: skipped
  w.mem.put<std::uint32_t>(kNode2 + offsets::hash_node::key, 0x8010cd6b);
  w.mem.put<std::uint32_t>(kNpc, 0xdefa58);
  w.mem.put<std::uint32_t>(kMob, offsets::npc::vtable);
  w.mem.put<std::uint32_t>(kMob + offsets::npc::id, 0x8010cc82);
  w.mem.put<std::uint32_t>(kMob + offsets::npc::tid, 25092);
  w.mem.put<std::int32_t>(kMob + offsets::npc::level, 7);
  w.mem.put<std::int32_t>(kMob + offsets::npc::cur_hp, 122);
  w.mem.put<std::int32_t>(kMob + offsets::npc::max_hp, 297);
  w.mem.put<std::uint32_t>(kMob + offsets::npc::target, 0x8d4c0);
  w.mem.put<std::uint32_t>(kMob + offsets::npc::unselectable, 0x80);
  auto ms = r.monsters(host);
  REQUIRE(ms);
  REQUIRE(ms->size() == 1);
  CHECK((*ms)[0].tid == 25092);
  CHECK((*ms)[0].hp == 122);
  CHECK((*ms)[0].target == 0x8d4c0);
  CHECK_FALSE((*ms)[0].selectable);
}

TEST_CASE("GameReader lists items on the ground apart from Mines") {
  using test::WorldFixture;
  WorldFixture w;
  w.setMines({{0xc0120001, 3044, 1, 0, 2}, {0xc011d1a9, 8648, 5, 0, 6}});
  w.mem.put<std::uint8_t>(WorldFixture::kObjects + 0x400 + offsets::matter::mine_flag,
                          offsets::constants::matter_flag::ground_item);
  game::GameReader r(w.mem);
  auto g = r.groundItems(*r.host());
  REQUIRE(g);
  REQUIRE(g->size() == 1);
  CHECK((*g)[0].tid == 8648);
  CHECK((*g)[0].position.z == 6);
}

TEST_CASE("GameReader lists other players") {
  using test::WorldFixture;
  WorldFixture w;
  constexpr std::uint32_t kPm = 0x2320000, kB = 0x2321000, kN = 0x2322000, kP = 0x2323000;
  w.zero(kPm, 0x4000);
  w.mem.put<std::uint32_t>(WorldFixture::kWorld + offsets::world::player_manager, kPm);
  w.mem.put<std::uint32_t>(kPm, offsets::else_player_manager::vtable);
  w.mem.put<std::uint32_t>(kPm + offsets::else_player_manager::buckets, kB);
  w.mem.put<std::uint32_t>(kPm + offsets::else_player_manager::bucket_count, 1);
  w.mem.put<std::uint32_t>(kB, kN);
  w.mem.put<std::uint32_t>(kN + offsets::hash_node::object, kP);
  w.mem.put<std::uint32_t>(kN + offsets::hash_node::key, 0x70fb0);
  w.mem.put<std::uint32_t>(kP, offsets::else_player::vtable);
  w.mem.put<std::uint32_t>(kP + offsets::else_player::id, 0x70fb0);
  w.mem.put<float>(kP + offsets::world_object::position, 2600.f);
  w.mem.put<std::uint32_t>(kP + offsets::else_player::selected_target, 522864);
  game::GameReader r(w.mem);
  auto ps = r.players(*r.host());
  REQUIRE(ps);
  REQUIRE(ps->size() == 1);
  CHECK((*ps)[0].id == 0x70fb0);
  CHECK((*ps)[0].position.x == 2600.f);
  CHECK((*ps)[0].target == 522864);
}

TEST_CASE("mapRequestRect keeps a small rect and windows a wide one around the character") {
  using tcg::game::mapRequestRect;
  CHECK(mapRequestRect({-3200, 3500, -1500, 4750}, -2500, 4000) == std::array<int, 4>{-3200, 3500, -1500, 4750});
  // 2300 m wide: a 2000 m window centered on the character, inside the rect.
  CHECK(mapRequestRect({-3200, 3500, -900, 4750}, -2000, 4000) == std::array<int, 4>{-3000, 3500, -1000, 4750});
  CHECK(mapRequestRect({-3200, 3500, -900, 4750}, -3150, 4000) == std::array<int, 4>{-3200, 3500, -1200, 4750});
  CHECK(mapRequestRect({-3200, 3500, -900, 4750}, -950, 4000) == std::array<int, 4>{-2900, 3500, -900, 4750});
}

TEST_CASE("otherBooth reads the open booth's sale and wanted lists (re/notes/booth.md)") {
  using test::WorldFixture;
  WorldFixture w;
  game::GameReader r(w.mem);
  CHECK_FALSE(r.otherBooth(*r.host()));  // no packs
  // Two CECDealInventory: items[size], info[size] {origin, amount, used, 0}; item tid/count/price.
  auto pack = [&](std::uint32_t base, std::uint32_t hostOff, std::vector<std::array<int, 4>> rows) {
    w.zero(base, 0x1000);
    w.mem.put<std::uint32_t>(WorldFixture::kHost + hostOff, base);
    w.mem.put<std::uint32_t>(base, 0xdf03ac);
    w.mem.put<std::uint32_t>(base + 0x0c, base + 0x100);
    w.mem.put<std::int32_t>(base + 0x10, 20);
    w.mem.put<std::uint32_t>(base + 0x24, base + 0x200);
    for (std::uint32_t i = 0; i < rows.size(); ++i) {
      auto [origin, tid, count, price] = rows[i];
      std::uint32_t item = base + 0x800 + 0x40 * i;
      w.mem.put<std::uint32_t>(base + 0x100 + 4 * i, item);
      w.mem.put<std::uint32_t>(item + 0x0c, static_cast<std::uint32_t>(tid));
      w.mem.put<std::int32_t>(item + 0x14, count);
      w.mem.put<std::int32_t>(item + 0x1c, price);
      w.mem.put<std::int32_t>(base + 0x200 + 16 * i, origin);
    }
  };
  pack(0x2600000, offsets::host::other_booth_sell_pack, {{0, 11314, 5, 25000}, {1, 808, 41, 7900}});
  pack(0x2601000, offsets::host::other_booth_buy_pack, {{3, 808, 100, 7075}, {4, 803, 100, 7075}});
  auto b = r.otherBooth(*r.host());
  REQUIRE(b);
  REQUIRE(b->selling.size() == 2);
  CHECK(b->selling[1].tid == 808);
  CHECK(b->selling[1].price == 7900);
  REQUIRE(b->buying.size() == 2);
  CHECK(b->buying[1].slot == 4);
  CHECK(b->buying[1].tid == 803);
  CHECK(b->buying[1].count == 100);
  CHECK(b->buying[1].price == 7075);
}

TEST_CASE("GameReader reads the accelerated flight and the flyer's charge") {
  using test::WorldFixture;
  WorldFixture w;
  constexpr std::uint32_t kPack = 0x2300000, kItems = 0x2301000, kFlyer = 0x2400000;
  w.zero(kPack, 0x100);
  w.zero(kItems, 0x100);
  w.zero(kFlyer, 0x100);
  w.mem.put<std::uint32_t>(WorldFixture::kHost + offsets::host::state, 0x10);
  w.mem.put<std::uint8_t>(WorldFixture::kHost + offsets::host::rush_fly, 1);
  w.mem.put<float>(WorldFixture::kHost + offsets::host::fly_speed, 9.5F);
  w.mem.put<std::int32_t>(WorldFixture::kHost + offsets::host::rush_cooldown, 19850);
  w.mem.put<std::uint32_t>(WorldFixture::kHost + offsets::host::equip_pack, kPack);
  w.mem.put<std::uint32_t>(kPack, 0xdf0444);
  w.mem.put<std::uint32_t>(kPack + 0x0c, kItems);
  w.mem.put<std::int32_t>(kPack + 0x10, 30);
  game::GameReader r(w.mem);
  CHECK_FALSE(r.rushFly(*r.host()));  // no flyer worn
  w.mem.put<std::uint32_t>(kItems + 4 * 12, kFlyer);
  w.mem.put<std::int32_t>(kFlyer + offsets::item::fly_charge_ms, 47833);
  w.mem.put<std::int32_t>(kFlyer + offsets::item::fly_charge_max, 600);
  auto s = r.rushFly(*r.host());
  REQUIRE(s);
  CHECK((s->flying && s->on));
  CHECK(s->speedMps == 9.5F);
  CHECK(s->cooldownMs == 19850);
  CHECK(s->chargeMs == 47833);
  CHECK(s->chargeMaxS == 600);
}

TEST_CASE("GameReader reads the mount: slot, name, loyalty, hunger, ridden") {
  test::WorldFixture w;
  game::GameReader r(w.mem);
  auto host = r.host();
  REQUIRE(host);
  CHECK_FALSE(r.mount(*host));  // no corral
  namespace pd = offsets::pet_data;
  constexpr std::uint32_t kCorral = 0x2a100000, kFighter = kCorral + 0x400, kHorse = kCorral + 0x800, kName = kCorral + 0xc00;
  w.zero(kCorral, 0x1000);
  w.mem.put<std::uint32_t>(test::WorldFixture::kHost + offsets::host::pet_corral, kCorral);
  w.mem.put<std::uint32_t>(kCorral, offsets::pet_corral::vtable);
  for (auto pet : {kFighter, kHorse}) w.mem.put<std::uint32_t>(pet, pd::vtable);
  w.mem.put<std::uint32_t>(kCorral + offsets::pet_corral::slots, kFighter);
  w.mem.put<std::int32_t>(kFighter + pd::kind, 1);
  CHECK_FALSE(r.mount(*host));  // a fighting pet is no mount
  w.mem.put<std::uint32_t>(kCorral + offsets::pet_corral::slots + 8, kHorse);
  w.mem.put<std::uint32_t>(kHorse + pd::species, 66212);
  w.mem.put<std::int32_t>(kHorse + pd::loyalty, 7);
  w.mem.put<std::int32_t>(kHorse + pd::hunger, 1);
  w.mem.put<float>(kHorse + pd::hp_ratio, 1.0F);
  w.mem.put<std::uint32_t>(kHorse + pd::name, kName + 12);
  w.mem.put<std::int32_t>(kName + 4, 3);
  w.mem.put(kName + 12, std::array<char16_t, 3>{u'C', u'\u00e1', u'v'});
  auto m = r.mount(*host);
  REQUIRE(m);
  CHECK(m->slot == 2);
  CHECK(m->species == 66212);
  CHECK(m->name == "Cáv");
  CHECK(m->loyalty == 7);
  CHECK(m->hunger == 1);
  CHECK(m->alive);
  CHECK_FALSE(m->ridden);
  w.mem.put<std::uint32_t>(test::WorldFixture::kHost + offsets::host::riding, 66212);
  w.mem.put<float>(kHorse + pd::hp_ratio, 0);
  CHECK(r.mount(*host)->ridden);
  CHECK_FALSE(r.mount(*host)->alive);
}
