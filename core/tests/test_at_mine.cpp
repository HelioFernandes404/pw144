#include "features/at_mine.h"

#include <catch_amalgamated.hpp>

using namespace tcg::features;

// Every situation there is, not a sample: 6 yes/no facts and 3 kinds.
TEST_CASE("at a Mine: the order of priority holds in every situation") {
  int seen = 0;
  for (int bits = 0; bits < 64; ++bits)
    for (auto kind : {MobBook::Kind::Unknown, MobBook::Kind::Harmless, MobBook::Kind::Cancels}) {
      auto on = [&](int bit) { return (bits >> bit & 1) != 0; };
      AtMine s{on(0), on(1), on(2), on(3), on(4), kind, on(5)};
      auto a = decideAtMine(s);
      CAPTURE(bits, int(kind), int(a));
      ++seen;
      if (s.hurtLow) {
        REQUIRE(a == MineAction::LeaveHurt);
        continue;
      }
      if (s.barRunning) {
        REQUIRE(a == MineAction::Gather);
        continue;
      }
      if (s.playerHasIt) {
        REQUIRE(a == MineAction::LeaveToPlayer);
        continue;
      }
      bool cancels = s.attacked && kind == MobBook::Kind::Cancels;
      bool driven = s.cancelled || s.turnedBack || cancels;
      REQUIRE(a == (driven ? MineAction::GiveUp : MineAction::Gather));
    }
  CHECK(seen == 64 * 3);
}
