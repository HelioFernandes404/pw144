#include "features/guards.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::Guards;

namespace {
constexpr std::uint32_t kSelf = 522864;
void see(Guards& g, float x, std::uint32_t target, std::int64_t ms) {
  game::Monster m;
  m.id = 5;
  m.position = {x, 0, 0};
  m.target = target;
  g.observe({m}, kSelf, ms);
}
}  // namespace

TEST_CASE("guards: a monster is coming only when the character is its target and it is near the Mine") {
  Guards g;
  see(g, 12, 0, 0);
  CHECK(g.attackers({0, 0}, 0).empty());
  see(g, 12, 77, 100);  // someone else's
  CHECK(g.attackers({0, 0}, 100).empty());
  see(g, 12, kSelf, 200);
  CHECK(g.attackers({0, 0}, 200).size() == 1);
  CHECK(g.attackers({100, 0}, 200).empty());           // chasing from the last place
  CHECK(g.attackers({0, 0}, 3000).empty());            // not seen any more
  CHECK(g.attackers({0, 0}, 3000, 5000).size() == 1);  // but it was, a moment ago
}

TEST_CASE("guards: home is where it stood before it attacked, not where it hits from") {
  Guards near, far, unknown;
  see(near, 10, 0, 0);
  see(near, 3, kSelf, 1000);
  CHECK(near.home({0, 0}, 1000) == Guards::Home::Near);
  see(far, 30, 0, 0);
  see(far, 3, kSelf, 1000);
  CHECK(far.home({0, 0}, 1000) == Guards::Home::Far);
  see(unknown, 3, kSelf, 1000);
  CHECK(unknown.home({0, 0}, 1000) == Guards::Home::Unknown);
  CHECK(near.home({0, 0}, 9000) == Guards::Home::Unknown);  // long ago
}

TEST_CASE("guards: the way back is not a home, and who still stands there is known") {
  Guards g;
  see(g, 30, 0, 0);
  see(g, 3, kSelf, 1000);
  see(g, 5, game::Monster::kNoTarget, 10'000);  // gave up
  CHECK(g.standing({0, 0}, 10'000));
  see(g, 5, kSelf, 11'000);
  CHECK(g.home({0, 0}, 11'000) == Guards::Home::Far);
  see(g, 29, game::Monster::kNoTarget, 20'000);
  CHECK_FALSE(g.standing({0, 0}, 20'000));
}
