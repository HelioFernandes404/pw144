#include <catch_amalgamated.hpp>

#include "packets.h"  // payload/src

using tcg::payload::buildNpcHello;
using tcg::payload::buildStatusPoints;
using tcg::payload::buildTaskAccept;
using tcg::payload::buildTaskReturn;
using tcg::payload::buildTransmit;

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

TEST_CASE("C2S NPC hello / task accept / task return layouts") {
  const std::array<unsigned char, 6> hello{0x23, 0, 0x9b, 0x18, 0x11, 0xa0};
  CHECK(buildNpcHello(0xa011189b) == hello);
  const std::array<unsigned char, 22> accept{0x25, 0, 7, 0, 0, 0, 12, 0, 0, 0, 0x94, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  CHECK(buildTaskAccept(404) == accept);
  const std::array<unsigned char, 18> ret{0x25, 0, 6, 0, 0, 0, 8, 0, 0, 0, 0x09, 0x50, 0, 0, 2, 0, 0, 0};
  CHECK(buildTaskReturn(20489, 2) == ret);
  const std::array<unsigned char, 14> tp{0x25, 0, 5, 0, 0, 0, 4, 0, 0, 0, 1, 0, 0, 0};
  CHECK(buildTransmit(1) == tp);
}
