#include "features/rivals.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::Rivals;

namespace {
// One player going from x to x + step every 250 ms, along z = 0.
std::int64_t walk(Rivals& r, float x, float step, int n, float y = 0, std::int64_t ms = 0) {
  for (int i = 0; i < n; ++i) r.observe({{9, {x + step * static_cast<float>(i), y, 0}}}, ms += 250);
  return ms;
}
}  // namespace

TEST_CASE("rivals: a player standing at the Mine has it") {
  Rivals r;
  auto now = walk(r, 3, 0, 8);
  auto at = r.at({0, 0}, 0.0, now);
  REQUIRE(at);
  CHECK(at->kind == Rivals::Kind::Standing);
  CHECK(at->id == 9);
  CHECK_FALSE(r.at({20, 0}, 0.0, now));  // the Mine next door is free
}

TEST_CASE("rivals: passing by, high over it or gone from view is not having it") {
  Rivals fresh;
  CHECK_FALSE(fresh.at({0, 0}, 0.0, walk(fresh, 3, 0, 2)));  // only just seen there
  Rivals over;
  CHECK_FALSE(over.at({0, 0}, 0.0, walk(over, 3, 0, 8, 40)));
  Rivals gone;
  CHECK_FALSE(gone.at({0, 0}, 0.0, walk(gone, 3, 0, 8) + 2000));
}

TEST_CASE("rivals: a player on the way counts only when it gets there first") {
  Rivals r;
  auto now = walk(r, -60, 2, 10);  // 8 m/s, 42 m to go: 5 s
  auto at = r.at({0, 0}, 0.0, now, [] { return 12.0; });
  REQUIRE(at);
  CHECK(at->kind == Rivals::Kind::Arriving);
  CHECK(at->etaS > 4);
  CHECK(at->etaS < 7);
  CHECK_FALSE(r.at({0, 0}, 0.0, now, [] { return 5.0; }));
  CHECK_FALSE(r.at({0, 0}, 0.0, now));                          // only who stands there was asked
  CHECK_FALSE(r.at({-10, 25}, 0.0, now, [] { return 12.0; }));  // off its line
  CHECK_FALSE(r.at({-70, 0}, 0.0, now, [] { return 12.0; }));   // behind it
}

TEST_CASE("rivals: losses make the Mines around cost more, for a while and up to a cap") {
  Rivals r;
  CHECK(r.extraSeconds({0, 0}, 0) == 0);
  for (int i = 0; i < 5; ++i) r.lostAt({0, 0}, 1000);
  CHECK(r.extraSeconds({50, 0}, 2000) == 24);
  CHECK(r.extraSeconds({200, 0}, 2000) == 0);
  CHECK(r.extraSeconds({50, 0}, 400'000) == 0);
}
