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
  w.mem.put<std::uint32_t>(e0 + k::active_accept_time, 1797650268u);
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
  w.mem.put<std::uint32_t>(kTempl + tt::wait_seconds, 1200);
  w.mem.put<std::uint32_t>(kTempl + tt::level_min, 3);
  w.mem.put<std::uint32_t>(kTempl + tt::level_max, 150);
  w.mem.put<std::uint32_t>(kTempl + tt::monster_count, 1);
  w.mem.put<std::uint32_t>(kTempl + tt::monsters, kMonsters);
  w.mem.put<std::uint8_t>(kTempl + tt::steps_in_order, 1);
  w.mem.put<std::uint32_t>(kTempl + tt::finish_type, 1);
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
  CHECK(a.acceptTime == 1797650268);
  CHECK(a.waitSeconds == 1200);
  CHECK(a.levelMin == 3);
  REQUIRE(a.monsters.size() == 1);
  CHECK(a.monsters[0].tid == 9013);
  CHECK(a.monsters[0].wanted == 10);
  CHECK(a.monsters[0].killed == 3);
  CHECK(a.flow.known);
  CHECK(a.flow.sequential);
  CHECK(a.flow.returned);
  CHECK_FALSE(a.flow.hasNext);
  CHECK_FALSE(a.flow.closesParent);
  CHECK_FALSE((*q)[1].flow.known);  // no template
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
  CHECK(*f == std::set<std::uint32_t>{6940});  // 8433 failed or was abandoned
  auto h = game::readQuestHistory(w.mem, test::WorldFixture::kHost);
  REQUIRE(h);
  CHECK(h->failed == std::set<std::uint32_t>{8433});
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
  put32(f + tt::time_limit - 4, 900);
  put32(f + tt::team_members - 4, 2);
  auto t = game::parseTaskFile(file);
  REQUIRE(t.size() == 1);
  CHECK(t[0].id == 407);
  CHECK(t[0].name == "Cobras");
  CHECK(t[0].giverNpc == 2181);
  CHECK(t[0].deliverNpc == 3166);
  CHECK(t[0].levelMin == 8);
  CHECK(t[0].monsterCount == 1);
  CHECK(t[0].timeLimitS == 900);
  CHECK(t[0].teamMembers == 2);
  file[4] = std::byte{0x7b};
  CHECK(game::parseTaskFile(file).empty());
}

TEST_CASE("task facts: template table lookup by id, award exp/gold and wanted monsters") {
  test::WorldFixture w;
  constexpr std::uint32_t kMan = 0x2320000, kBk = 0x2321000, kNode = 0x2322000, kT = 0x2323000, kAw = 0x2324000, kMw = 0x2325000;
  for (auto b : {kMan, kBk, kNode, kT, kAw, kMw}) w.zero(b, 0x1000);
  w.mem.put<std::uint32_t>(test::WorldFixture::kGame + offsets::game::task_manager, kMan);
  w.mem.put<std::uint32_t>(kMan + offsets::task_manager::buckets, kBk);
  w.mem.put<std::uint32_t>(kMan + offsets::task_manager::bucket_count, 7);
  // 20072 % 7 = 3: a chain of two nodes, the wanted one second.
  w.mem.put<std::uint32_t>(kBk + 4 * (20072 % 7), kNode);
  w.mem.put<std::uint32_t>(kNode + k::node_next, kNode + 0x20);
  w.mem.put<std::uint32_t>(kNode + k::node_id, 20065);
  w.mem.put<std::uint32_t>(kNode + 0x20 + k::node_id, 20072);
  w.mem.put<std::uint32_t>(kNode + 0x20 + k::node_template, kT);
  w.mem.put<std::uint32_t>(kT, tt::vtable);
  w.mem.put<std::uint32_t>(kT + tt::id, 20072);
  w.mem.put<std::uint32_t>(kT + tt::award_success, kAw);
  w.mem.put<std::uint32_t>(kAw + k::award_gold, 170);
  w.mem.put<std::uint32_t>(kAw + k::award_exp, 840);
  w.mem.put<std::uint32_t>(kT + tt::monster_count, 2);
  w.mem.put<std::uint32_t>(kT + tt::monsters, kMw);
  w.mem.put<std::uint32_t>(kMw, 2650);
  w.mem.put<std::uint32_t>(kMw + k::monster_size, 2651);

  CHECK(game::taskTemplate(w.mem, 20072) == kT);
  CHECK_FALSE(game::taskTemplate(w.mem, 20079));  // same bucket, not present
  std::vector<game::TaskInfo> tasks(2);
  tasks[0].id = 20072;
  tasks[1].id = 1;
  CHECK(game::fillTaskFacts(w.mem, tasks) == 1);
  CHECK(tasks[0].exp == 840);
  CHECK(tasks[0].gold == 170);
  CHECK(tasks[0].monsterTids == std::vector<std::uint32_t>{2650, 2651});
  CHECK(tasks[1].exp == 0);

  // Two rewards to pick from: a sword, or 3 potions and a rolled item.
  constexpr std::uint32_t kCands = 0x232b000, kAwItems = 0x232c000;
  for (auto b : {kCands, kAwItems}) w.zero(b, 0x1000);
  auto activeChoices = [&] {
    setupTasks(w);
    w.mem.put<std::uint8_t>(kActive, 1);
    w.mem.put<std::uint16_t>(kActive + k::active_entries + k::active_id, 20072);
    w.mem.put<std::uint8_t>(kActive + k::active_entries + k::active_parent, 0xff);
    w.mem.put<std::uint8_t>(kActive + k::active_entries + k::active_child, 0xff);
    w.mem.put<std::uint32_t>(kActive + k::active_entries + k::active_template, kT);
    auto q = game::readActiveQuests(w.mem, test::WorldFixture::kHost);
    REQUIRE(q);
    REQUIRE(q->size() == 1);
    return q->front().choices;
  };
  w.mem.put<std::uint32_t>(kAw + k::award_choice_count, 1);
  w.mem.put<std::uint32_t>(kAw + k::award_choices, kCands);
  w.mem.put<std::uint32_t>(kCands, 1);
  w.mem.put<std::uint32_t>(kCands + k::choice_items, kAwItems);
  w.mem.put<std::uint32_t>(kAwItems + k::item_tid, 12500);
  w.mem.put<std::uint32_t>(kAwItems + k::item_wanted, 1);
  CHECK(activeChoices().empty());  // a single one is no choice
  w.mem.put<std::uint32_t>(kAw + k::award_choice_count, 2);
  w.mem.put<std::uint32_t>(kCands + k::choice_size, 1);
  w.mem.put<std::uint32_t>(kCands + k::choice_size + k::choice_items, kAwItems + 0x100);
  w.mem.put<std::uint8_t>(kCands + k::choice_size + k::choice_random, 1);
  w.mem.put<std::uint32_t>(kAwItems + 0x100 + k::item_tid, 8);
  w.mem.put<std::uint32_t>(kAwItems + 0x100 + k::item_wanted, 3);
  auto choices = activeChoices();
  REQUIRE(choices.size() == 2);
  REQUIRE(choices[0].items.size() == 1);
  CHECK(choices[0].items[0].tid == 12500);
  CHECK_FALSE(choices[0].random);
  REQUIRE(choices[1].items.size() == 1);
  CHECK(choices[1].items[0].count == 3);
  CHECK(choices[1].random);
  auto awards = game::taskAwards(w.mem, 20072);
  REQUIRE(awards);
  REQUIRE(awards->size() == 1);
  CHECK((*awards)[0].exp == 840);
  CHECK((*awards)[0].choices.size() == 2);
  CHECK_FALSE(game::taskAwards(w.mem, 4));

  // A container task: an item given on accept, a prerequisite and two steps.
  constexpr std::uint32_t kS1 = 0x2328000, kS2 = 0x2329000, kItems = 0x232a000;
  for (auto b : {kS1, kS2, kItems}) w.zero(b, 0x1000);
  auto item = [&](std::uint32_t at, std::uint32_t tid, std::uint32_t n) {
    w.mem.put<std::uint32_t>(at + k::item_tid, tid);
    w.mem.put<std::uint32_t>(at + k::item_wanted, n);
  };
  item(kItems, 25152, 1);
  item(kItems + 0x100, 25152, 1);
  item(kItems + 0x100 + 0x11, 25153, 2);  // second wanted item: stride 0x11 (live 24755)
  w.mem.put<std::uint32_t>(kT + tt::need_count, 1);
  w.mem.put<std::uint32_t>(kT + tt::need_items, kItems);
  w.mem.put<std::uint32_t>(kT + tt::given_count, 1);
  w.mem.put<std::uint32_t>(kT + tt::given_items, kItems);
  w.mem.put<std::uint32_t>(kT + tt::wait_seconds, 1200);
  w.mem.put<std::uint32_t>(kT + tt::premise_count, 1);
  w.mem.put<std::uint32_t>(kT + tt::premises, 20067);
  w.mem.put<std::uint32_t>(kT + tt::first_child, kS1);
  w.mem.put<std::uint32_t>(kS1, tt::vtable);
  w.mem.put<std::uint32_t>(kS1 + tt::id, 20195);
  w.mem.put<std::uint32_t>(kS1 + tt::method, 2);
  w.mem.put<std::uint32_t>(kS1 + tt::deliver_npc, 24966);
  w.mem.put<std::uint32_t>(kS1 + tt::item_count, 2);
  w.mem.put<std::uint32_t>(kS1 + tt::items, kItems + 0x100);
  w.mem.put<std::uint32_t>(kS1 + tt::next_sibling, kS2);
  w.mem.put<std::uint32_t>(kS2, tt::vtable);
  w.mem.put<std::uint32_t>(kS2 + tt::id, 20199);
  w.mem.put<std::uint32_t>(kS2 + tt::method, 4);
  w.mem.put<std::uint32_t>(kS2 + tt::site_count, 1);
  w.mem.put<std::uint32_t>(kS2 + tt::site_map, 1);
  game::fillTaskFacts(w.mem, tasks);
  CHECK(tasks[0].premises == std::vector<std::uint32_t>{20067});
  REQUIRE(tasks[0].needed.size() == 1);
  CHECK(tasks[0].needed[0].tid == 25152);
  CHECK(tasks[0].needed[0].count == 1);
  CHECK(tasks[0].waitSeconds == 1200);
  REQUIRE(tasks[0].given.size() == 1);
  CHECK(tasks[0].given[0].tid == 25152);
  REQUIRE(tasks[0].steps.size() == 2);
  CHECK(tasks[0].steps[0].deliverNpc == 24966);
  REQUIRE(tasks[0].steps[0].items.size() == 2);
  CHECK(tasks[0].steps[0].items[0].count == 1);
  CHECK(tasks[0].steps[0].items[1].tid == 25153);
  CHECK(tasks[0].steps[0].items[1].count == 2);
  CHECK(tasks[0].steps[1].site);
  CHECK(tasks[0].steps[1].siteMap == 1);

  // By time ratio: the best of the listed awards.
  constexpr std::uint32_t kList = 0x2326000, kArr = 0x2327000;
  w.zero(kList, 0x1000);
  w.zero(kArr, 0x1000);
  w.mem.put<std::uint32_t>(kT + tt::award_type, k::award_type_ratio);
  w.mem.put<std::uint32_t>(kT + tt::award_by_ratio, kList);
  w.mem.put<std::uint32_t>(kList, 2);
  w.mem.put<std::uint32_t>(kList + k::award_ratio_list, kArr);
  w.mem.put<std::uint32_t>(kArr + k::award_exp, 1200);
  w.mem.put<std::uint32_t>(kArr + k::award_size + k::award_exp, 600);
  game::fillTaskFacts(w.mem, tasks);
  CHECK(tasks[0].exp == 1200);
}
