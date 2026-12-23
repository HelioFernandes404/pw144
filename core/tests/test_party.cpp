#include "features/party.h"
#include "fixture.h"

#include <catch_amalgamated.hpp>

#include <array>

using namespace tcg;

namespace {
constexpr std::uint32_t kOwn = 0x8d4c1, kOther = 0x90281, kStranger = 0x12345;
constexpr std::uint32_t kBase = 0x2a200000, kTeam = kBase, kMembers = kBase + 0x100, kNames = kBase + 0x800;
constexpr std::uint32_t kList = kBase + 0x1000;

void putTeam(test::WorldFixture& w) {
  namespace t = offsets::team;
  w.zero(kBase, 0x2000);
  w.mem.put<std::uint32_t>(test::WorldFixture::kHost + offsets::host::team, kTeam);
  w.mem.put<std::uint32_t>(kTeam, t::vtable);
  w.mem.put<std::uint32_t>(kTeam + t::leader, kOther);
  w.mem.put<std::uint32_t>(kTeam + t::members, kMembers);
  w.mem.put<std::int32_t>(kTeam + t::member_count, 2);
  for (std::uint32_t i = 0; i < 2; ++i) {
    const auto member = kMembers + 0x100 * (i + 1);
    w.mem.put<std::uint32_t>(kMembers + 4 * i, member);
    w.mem.put<std::uint32_t>(member, offsets::team_member::vtable);
    w.mem.put<std::uint32_t>(member + offsets::team_member::id, i ? kOwn : kOther);
  }
}
}  // namespace

TEST_CASE("GameReader reads the party: leader, members and the names the Client knows") {
  test::WorldFixture w;
  game::GameReader r(w.mem);
  auto host = r.host();
  REQUIRE(host);
  w.mem.put<std::uint32_t>(test::WorldFixture::kHost + offsets::host::team, 0);
  REQUIRE(r.party(*host));
  CHECK(r.party(*host)->leader == 0);
  CHECK(r.party(*host)->members.empty());

  putTeam(w);
  auto players = *w.mem.u32(*w.mem.u32(offsets::globals::game) + offsets::game::player_manager);
  w.zero(players + offsets::player_manager::name_buckets, 16);
  w.mem.put<std::uint32_t>(players + offsets::player_manager::name_buckets, kNames);
  w.mem.put<std::uint32_t>(players + offsets::player_manager::name_bucket_count, 1);
  w.mem.put<std::uint32_t>(kNames, kNames + 0x10);
  w.mem.put(kNames + 0x10, std::array<std::uint32_t, 3>{0, kNames + 0x20, kOwn});
  w.mem.put<std::uint32_t>(kNames + 0x20, kNames + 0x3c);
  w.mem.put<std::int32_t>(kNames + 0x34, 3);
  w.mem.put(kNames + 0x3c, std::array<char16_t, 3>{u'w', u'b', u'1'});
  auto p = r.party(*host);
  REQUIRE(p);
  CHECK(p->leader == kOther);
  REQUIRE(p->members.size() == 2);
  CHECK(p->members[0].id == kOther);
  CHECK(p->members[0].name.empty());
  CHECK(p->members[1].id == kOwn);
  CHECK(p->members[1].name == "wb1");

  w.mem.put<std::uint32_t>(kTeam, 0x1234);
  CHECK_FALSE(r.party(*host));  // layout changed
}

TEST_CASE("GameReader reads the party invites waiting, not the other questions") {
  test::WorldFixture w;
  game::GameReader r(w.mem);
  w.zero(offsets::globals::ui_questions, 16);
  REQUIRE(r.partyInvites());
  CHECK(r.partyInvites()->empty());
  w.zero(kList, 0x200);
  w.mem.put(kList + 0x100, std::array<char, 17>{"Game_InviteGroup"});
  w.mem.put(kList + 0x140, std::array<char, 17>{"Game_AskToJoin"});
  w.mem.put<std::uint32_t>(offsets::globals::ui_questions, kList);
  w.mem.put<std::uint32_t>(offsets::globals::ui_question_count, 2);
  w.mem.put<std::uint32_t>(kList, kList + 0x140);
  w.mem.put<std::uint32_t>(kList + 0x1c, kList + 0x100);
  w.mem.put<std::uint32_t>(kList + 0x1c + offsets::ui_question::data, kOther);
  w.mem.put<std::uint32_t>(kList + 0x1c + offsets::ui_question::data2, 77);
  auto list = r.partyInvites();
  REQUIRE(list);
  REQUIRE(list->size() == 1);
  CHECK(list->front().from == kOther);
  CHECK(list->front().sequence == 77);
}

TEST_CASE("only the named player's invite is accepted, the latest one") {
  const game::Party none;
  const std::vector<game::PartyInvite> waiting{{kOther, 1}, {kStranger, 2}, {kOther, 3}, {kStranger, 4}};
  auto c = features::chooseInvite(none, waiting, kOther);
  REQUIRE(c.invite);
  CHECK(c.invite->from == kOther);
  CHECK(c.invite->sequence == 3);
  CHECK_FALSE(features::chooseInvite(none, {{kStranger, 2}}, kOther).invite);  // a stranger's
  CHECK_FALSE(features::chooseInvite(none, waiting, 0).invite);                // nobody named
  CHECK_FALSE(features::chooseInvite(none, {{0, 2}}, 0).invite);
  CHECK_FALSE(features::chooseInvite(none, {}, kOther).invite);
  CHECK_FALSE(features::chooseInvite({kStranger, {}}, waiting, kOther).invite);  // already in a party
}

TEST_CASE("who can be invited") {
  const game::Party none, mine{kOwn, {{kOwn, ""}, {kOther, ""}}}, theirs{kOther, {{kOwn, ""}, {kOther, ""}}};
  CHECK(features::inviteRefusal(none, kOwn, kOther).empty());
  CHECK(features::inviteRefusal(mine, kOwn, kStranger).empty());
  CHECK_FALSE(features::inviteRefusal(mine, kOwn, kOther).empty());
  CHECK_FALSE(features::inviteRefusal(theirs, kOwn, kStranger).empty());
  CHECK_FALSE(features::inviteRefusal(none, kOwn, kOwn).empty());
  CHECK_FALSE(features::inviteRefusal(none, kOwn, 0).empty());
  CHECK_FALSE(features::inviteRefusal(none, kOwn, 0x8010cc6b).empty());  // an NPC
}
