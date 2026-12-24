#include "features/hostiles.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::Hostiles;

constexpr std::uint32_t kSelf = 522864;

TEST_CASE("hostiles: the one who has us as target when we are hit, for 15 minutes") {
  Hostiles h;
  const platform::Vec3 self{0, 200, 0};
  h.observe({{1, {5, 200, 0}, 77}, {2, {10, 200, 0}, kSelf}, {3, {90, 200, 0}, kSelf}}, kSelf, 1000);
  CHECK_FALSE(h.inView(self, 1000));  // to be looked at is no attack
  auto by = h.struck(self, 1500);
  REQUIRE(by);
  CHECK(by->id == 2);
  CHECK(h.count(1500) == 1);
  CHECK(h.inView(self, 1500)->id == 2);
  CHECK(h.holds({200, 0}, 60'000));  // last seen 10 m from here
  CHECK_FALSE(h.holds({400, 0}, 60'000));
  CHECK_FALSE(h.inView(self, 60'000));  // out of sight
  h.observe({{2, {500, 200, 0}, 0}}, kSelf, 70'000);
  CHECK_FALSE(h.holds({0, 0}, 70'000));  // it moved on
  CHECK(h.holds({400, 0}, 70'000));
  CHECK_FALSE(h.holds({400, 0}, 70'000 + 900'000));  // met again at 70 s
}

TEST_CASE("hostiles: nobody near with us as target, nobody is blamed") {
  Hostiles h;
  h.observe({{1, {5, 200, 0}, kSelf}}, kSelf, 1000);
  CHECK_FALSE(h.struck({0, 200, 0}, 5000));   // selected us long ago
  h.observe({{1, {5, 200, 0}, 0}}, 0, 6000);  // our id unknown: 0 is no match
  CHECK_FALSE(h.struck({0, 200, 0}, 6000));
}

TEST_CASE("hostiles: one who comes back after 45 s out of sight hunts, and so does one who killed") {
  Hostiles h;
  const platform::Vec3 self{0, 200, 0};
  h.observe({{2, {10, 200, 0}, kSelf}}, kSelf, 1000);
  REQUIRE(h.struck(self, 1000));
  h.observe({{2, {90, 200, 0}, 0}}, kSelf, 40'000);
  CHECK_FALSE(h.hunts(2));  // still the same meeting
  h.observe({{2, {90, 200, 0}, 0}}, kSelf, 90'000);
  CHECK(h.hunts(2));
  CHECK_FALSE(h.killed(self, 200'000));  // not about any more

  Hostiles k;
  k.observe({{3, {10, 200, 0}, kSelf}, {4, {5, 200, 0}, 0}}, kSelf, 1000);
  CHECK_FALSE(k.killed(self, 1000));  // nobody has attacked
  REQUIRE(k.struck(self, 1000));
  CHECK(k.killed(self, 5000) == 3u);
  CHECK(k.hunts(3));
}

TEST_CASE("hideout: the nearest zone, unless they are there first") {
  using features::hideout;
  CHECK(hideout({{100, 0}, {-300, 0}}, {0, 0}, std::nullopt)->x == 100);
  CHECK(hideout({{100, 0}, {-300, 0}}, {0, 0}, features::Point2{120, 0})->x == -300);
  CHECK(hideout({{100, 0}}, {0, 0}, features::Point2{120, 0})->x == 100);
  CHECK_FALSE(hideout({}, {0, 0}, std::nullopt));
}
