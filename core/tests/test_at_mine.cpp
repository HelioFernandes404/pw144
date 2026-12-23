#include "features/at_mine.h"

#include <catch_amalgamated.hpp>

using namespace tcg::features;

// Every situation there is, not a sample: 8 yes/no facts, 3 kinds, 3 homes, the other Mine nearer or not.
TEST_CASE("at a Mine: the order of priority holds in every situation") {
  int seen = 0;
  for (int bits = 0; bits < 256; ++bits)
    for (auto kind : {MobBook::Kind::Unknown, MobBook::Kind::Harmless, MobBook::Kind::Cancels})
      for (auto home : {Guards::Home::Unknown, Guards::Home::Far, Guards::Home::Near})
        for (double next : {20.0, 90.0}) {
          auto on = [&](int bit) { return (bits >> bit & 1) != 0; };
          AtMine s{on(0), on(1), on(2), on(3), on(4), kind, on(5), home, on(6), on(7), next, 46};
          auto a = decideAtMine(s);
          CAPTURE(bits, int(kind), int(home), next, int(a));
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
          if (!s.cancelled && !s.turnedBack && !cancels) REQUIRE(a == MineAction::Gather);
          if (a == MineAction::WaitAbove) {
            REQUIRE_FALSE(s.waitedBefore);
            REQUIRE_FALSE(s.recovering);
            REQUIRE(home != Guards::Home::Near);
            REQUIRE(next == 90);
          }
          REQUIRE(a != MineAction::LeaveHurt);
        }
  CHECK(seen == 256 * 3 * 3 * 2);
}
