#include "features/mob_book.h"

#include <catch_amalgamated.hpp>

using tcg::features::MobBook;
using Kind = MobBook::Kind;

TEST_CASE("mob book: a kind is known after three hits, by what most of them did") {
  MobBook b;
  b.hit(1, {300, true, 5, true, true});
  b.hit(1, {300, true, 5, true, true});
  CHECK(b.kind(1) == Kind::Unknown);
  b.hit(1, {147, false, 5, true, false});
  CHECK(b.kind(1) == Kind::Cancels);  // 2 of 3
  b.hit(1, {147, false, 5, false, false});
  CHECK(b.kind(1) == Kind::Harmless);  // half is not most
  CHECK(b.kind(2) == Kind::Unknown);
}

TEST_CASE("mob book: written and read again, it is the same; anything else is refused") {
  MobBook b;
  b.hit(7069, {339, true, 12.5, true, true});
  b.hit(7069, {801, true, 4, false, false});
  b.reset(7069, true);
  b.reset(7069, false);
  MobBook c;
  REQUIRE(c.parse(b.dump()));
  const auto& r = c.records().at(7069);
  CHECK(r.cancels == 2);
  CHECK(r.lostSum == 1140);
  CHECK(r.lostMax == 801);
  CHECK(r.farthestM == 12.5);
  CHECK(r.homes == 1);
  CHECK(r.livesThere == 1);
  CHECK(r.resets == 2);
  CHECK(r.resetGathered == 1);
  CHECK(c.dump() == b.dump());
  CHECK_FALSE(c.parse("{\"version\": 1, \"mobs\": {\"x\": {}}}"));
  CHECK(c.records().empty());
  CHECK_FALSE(c.parse("half a fi"));
}

TEST_CASE("mob book: the chance of a reset starts at 80% and follows what happened") {
  MobBook b;
  CHECK(b.resetChance() == 0.8);
  for (int i = 0; i < 10; ++i) b.reset(1, false);
  CHECK(b.resetChance() < 0.3);
}

TEST_CASE("mob book: a Mine beside a canceller costs more, by what became of its visits") {
  MobBook b;
  const tcg::features::MapKey guarded{10, 20, 3079}, open{50, 60, 3079};
  b.livesBy(guarded, 7072);
  CHECK(b.guardedSeconds(guarded) == 0);  // the kind is not known yet
  for (int i = 0; i < 3; ++i) b.hit(7072, {900, true, 5, true, true});
  double first = b.guardedSeconds(guarded);
  CHECK(first == 37);
  CHECK(b.guardedSeconds(open) == 0);
  b.visited(open, true);
  CHECK(b.places().size() == 1);
  b.visited(guarded, true);
  CHECK(b.guardedSeconds(guarded) > first);
  for (int i = 0; i < 6; ++i) b.visited(guarded, false);
  CHECK(b.guardedSeconds(guarded) < first / 2);
  for (int i = 0; i < 60; ++i) b.visited(guarded, true);
  CHECK(b.guardedSeconds(guarded) == 150);

  MobBook c;
  REQUIRE(c.parse(b.dump()));
  CHECK(c.dump() == b.dump());
  CHECK(c.guardedSeconds(guarded) == 150);
  CHECK(c.parse("{\"version\": 1, \"mobs\": {}}"));  // a book from before the Mines
  CHECK(c.places().empty());
}
