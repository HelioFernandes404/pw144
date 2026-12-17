#include <catch_amalgamated.hpp>

#include "packets.h"  // payload/src

using tcg::payload::buildStatusPoints;

TEST_CASE("C2S 0x16 status points: layout and guards") {
  std::array<unsigned char, 18> b{};
  REQUIRE(buildStatusPoints(0, 0, 0, 1, 24, b));
  const std::array<unsigned char, 18> want{0x16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0};
  CHECK(b == want);
  REQUIRE(buildStatusPoints(1, 0, 2, 3, 6, b));
  CHECK(b[2] == 1);
  CHECK(b[10] == 2);
  CHECK(b[14] == 3);

  std::array<unsigned char, 18> untouched{};
  untouched.fill(0xee);
  auto copy = untouched;
  CHECK_FALSE(buildStatusPoints(0, 0, 0, 0, 24, copy));                    // nothing to send
  CHECK_FALSE(buildStatusPoints(-1, 0, 0, 2, 24, copy));                   // negative
  CHECK_FALSE(buildStatusPoints(0, 0, 0, 25, 24, copy));                   // over budget
  CHECK_FALSE(buildStatusPoints(0, 0, 0, 1, 0, copy));                     // no points left
  CHECK_FALSE(buildStatusPoints(0x7fffffff, 0, 0, 0x7fffffff, 24, copy));  // overflow
  CHECK(copy == untouched);
}
