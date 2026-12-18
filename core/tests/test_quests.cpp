#include "fixture.h"
#include "game/quests.h"

#include <catch_amalgamated.hpp>

#include <cstring>

using namespace tcg;

namespace {
namespace k = offsets::constants::task;
namespace tt = offsets::task_template;
constexpr std::uint32_t kTi = 0x2300000, kActive = 0x2301000, kFinished = 0x2303000, kTempl = 0x2310000, kMonsters = 0x2312000;

void setupTasks(test::WorldFixture& w) {
  for (auto b : {kTi, kActive, kActive + 0x1000, kFinished, kTempl, kMonsters}) w.zero(b, 0x1000);
  w.mem.put<std::uint32_t>(test::WorldFixture::kHost + offsets::host::task_interface, kTi);
  w.mem.put<std::uint32_t>(kTi, offsets::task_interface::vtable);
  w.mem.put<std::uint32_t>(kTi + offsets::task_interface::active_list, kActive);
  w.mem.put<std::uint32_t>(kTi + offsets::task_interface::finished_list, kFinished);
}
}  // namespace

TEST_CASE("active quests: 0x20-byte entries with template, parent link and kill counters") {
  test::WorldFixture w;
  setupTasks(w);
  // entry 0: kill task 404 with a template; entry 1: child 405 without one.
  w.mem.put<std::uint8_t>(kActive, 2);
  std::uint32_t e0 = kActive + k::active_entries, e1 = e0 + k::active_size;
  w.mem.put<std::uint16_t>(e0 + k::active_id, 404);
  w.mem.put<std::uint8_t>(e0 + k::active_parent, 0xff);
  w.mem.put<std::uint8_t>(e0 + k::active_child, 1);
  w.mem.put<std::uint32_t>(e0 + k::active_template, kTempl);  // unaligned
  w.mem.put<std::uint16_t>(e0 + k::active_kills, 3);
  w.mem.put<std::uint16_t>(e1 + k::active_id, 405);
  w.mem.put<std::uint8_t>(e1 + k::active_parent, 0);
  w.mem.put<std::uint8_t>(e1 + k::active_child, 0xff);

  w.mem.put<std::uint32_t>(kTempl, tt::vtable);
  w.mem.put<std::uint32_t>(kTempl + tt::id, 404);
  const char16_t name[] = u"Matar Lobos";
  for (std::size_t i = 0; i < 11; ++i) w.mem.put<char16_t>(kTempl + tt::name + 2 * i, name[i]);
  w.mem.put<std::uint32_t>(kTempl + tt::giver_npc, 3123);
  w.mem.put<std::uint32_t>(kTempl + tt::deliver_npc, 3124);
  w.mem.put<std::uint32_t>(kTempl + tt::method, k::method_kill);
  w.mem.put<std::uint32_t>(kTempl + tt::level_min, 3);
  w.mem.put<std::uint32_t>(kTempl + tt::level_max, 150);
  w.mem.put<std::uint32_t>(kTempl + tt::monster_count, 1);
  w.mem.put<std::uint32_t>(kTempl + tt::monsters, kMonsters);
  w.mem.put<std::uint32_t>(kMonsters, 9013);
  w.mem.put<std::uint32_t>(kMonsters + 4, 10);

  auto q = game::readActiveQuests(w.mem, test::WorldFixture::kHost);
  REQUIRE(q);
  REQUIRE(q->size() == 2);
  auto& a = (*q)[0];
  CHECK(a.id == 404);
  CHECK(a.parent == -1);
  CHECK(a.child == 1);
  CHECK(a.name == "Matar Lobos");
  CHECK(a.giverNpc == 3123);
  CHECK(a.deliverNpc == 3124);
  CHECK(a.method == 1);
  CHECK(a.levelMin == 3);
  REQUIRE(a.monsters.size() == 1);
  CHECK(a.monsters[0].tid == 9013);
  CHECK(a.monsters[0].wanted == 10);
  CHECK(a.monsters[0].killed == 3);
  CHECK((*q)[1].id == 405);
  CHECK((*q)[1].parent == 0);
  CHECK((*q)[1].name.empty());
}

TEST_CASE("finished quests: u16 count then {u16 id, u16 flag}") {
  test::WorldFixture w;
  setupTasks(w);
  w.mem.put<std::uint16_t>(kFinished, 2);
  w.mem.put<std::uint32_t>(kFinished + k::finished_entries, 6940);
  w.mem.put<std::uint32_t>(kFinished + k::finished_entries + 4, 0x10000u | 8433);
  auto f = game::readFinishedQuests(w.mem, test::WorldFixture::kHost);
  REQUIRE(f);
  CHECK(*f == std::set<std::uint32_t>{6940, 8433});
}

TEST_CASE("task file: fixed blocks at the offset table, names XOR'ed with the id") {
  std::vector<std::byte> file(16 + 0x436);
  auto put32 = [&](std::size_t o, std::uint32_t v) { std::memcpy(file.data() + o, &v, 4); };
  put32(0, 0x93858361);
  put32(4, 0x7c);
  put32(8, 1);
  put32(12, 16);
  std::size_t f = 16;
  put32(f + tt::id - 4, 407);
  const char16_t name[] = u"Cobras";
  for (std::size_t i = 0; i < 6; ++i) {
    auto c = static_cast<std::uint16_t>(name[i] ^ 407);
    std::memcpy(file.data() + f + tt::name - 4 + 2 * i, &c, 2);
  }
  for (std::size_t i = 6; i < 30; ++i) {  // the terminator is XOR'ed too
    auto c = static_cast<std::uint16_t>(407);
    std::memcpy(file.data() + f + tt::name - 4 + 2 * i, &c, 2);
  }
  put32(f + tt::giver_npc - 4, 2181);
  put32(f + tt::deliver_npc - 4, 3166);
  put32(f + tt::method - 4, 1);
  put32(f + tt::level_min - 4, 8);
  put32(f + tt::level_max - 4, 150);
  put32(f + tt::monster_count - 4, 1);
  auto t = game::parseTaskFile(file);
  REQUIRE(t.size() == 1);
  CHECK(t[0].id == 407);
  CHECK(t[0].name == "Cobras");
  CHECK(t[0].giverNpc == 2181);
  CHECK(t[0].deliverNpc == 3166);
  CHECK(t[0].levelMin == 8);
  CHECK(t[0].monsterCount == 1);
  file[4] = std::byte{0x7b};
  CHECK(game::parseTaskFile(file).empty());
}
