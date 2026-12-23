#include "features/hostiles.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::Hostiles;

constexpr std::uint32_t kSelf = 522864;

TEST_CASE("hostiles: the one who has us as target when we are hit, for 15 minutes") {
  Hostiles h;
  const platform::Vec3 self{0, 200, 0};
  h.observe({{1, {5, 200, 0}, 77}, {2, {10, 200, 0}, kSelf}, {3, {90, 200, 0}, kSelf}}, kSelf, 1000);
  CHECK_FALSE(h.closeTo(self, 1000));  // to be looked at is no attack
  auto by = h.struck(self, 1500);
  REQUIRE(by);
  CHECK(by->id == 2);
  CHECK(h.count(1500) == 1);
  CHECK(h.closeTo(self, 1500)->id == 2);
  CHECK(h.holds({200, 0}, 60'000));  // last seen 10 m from here
  CHECK_FALSE(h.holds({400, 0}, 60'000));
  CHECK_FALSE(h.closeTo(self, 60'000));  // out of sight
  h.observe({{2, {500, 200, 0}, 0}}, kSelf, 70'000);
  CHECK_FALSE(h.holds({0, 0}, 70'000));  // it moved on
  CHECK(h.holds({400, 0}, 70'000));
  CHECK_FALSE(h.holds({400, 0}, 1500 + 900'000));
}

TEST_CASE("hostiles: nobody near with us as target, nobody is blamed") {
  Hostiles h;
  h.observe({{1, {5, 200, 0}, kSelf}}, kSelf, 1000);
  CHECK_FALSE(h.struck({0, 200, 0}, 5000));   // selected us long ago
  h.observe({{1, {5, 200, 0}, 0}}, 0, 6000);  // our id unknown: 0 is no match
  CHECK_FALSE(h.struck({0, 200, 0}, 6000));
}
