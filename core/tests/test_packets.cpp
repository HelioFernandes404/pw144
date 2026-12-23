#include <catch_amalgamated.hpp>

#include "packets.h"  // payload/src

using tcg::payload::buildBoothBuy;
using tcg::payload::buildBoothSell;
using tcg::payload::buildCancelAction;
using tcg::payload::buildFlyFuel;
using tcg::payload::buildNpcHello;
using tcg::payload::buildRushFly;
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

TEST_CASE("C2S booth sell (service 0x15) layout, as 0x507ef0 builds it") {
  auto b = buildBoothSell(0x6b29967b, {{808, 3, 12, 34}, {803, 4, 13, 1}});
  REQUIRE(b.size() == 10 + 16 + 24);
  const std::vector<unsigned char> head{0x25, 0, 0x15, 0, 0, 0, 40, 0, 0, 0, 0x7b, 0x96, 0x29,
                                        0x6b, 0, 0,    0, 0, 0, 0,  0, 0, 2, 0,    0,    0};
  CHECK(std::vector<unsigned char>(b.begin(), b.begin() + 26) == head);
  const std::vector<unsigned char> first{0x28, 3, 0, 0, 3, 0, 12, 0, 34, 0, 0, 0};
  CHECK(std::vector<unsigned char>(b.begin() + 26, b.begin() + 38) == first);
  CHECK(b[38] == 0x23);  // 803
  CHECK(b[42] == 4);
  CHECK(b[44] == 13);
  CHECK(b[46] == 1);
}

TEST_CASE("C2S 0x5a accelerated flight: on and off") {
  CHECK(buildRushFly(true) == std::array<unsigned char, 6>{0x5a, 0, 1, 0, 0, 0});
  CHECK(buildRushFly(false) == std::array<unsigned char, 6>{0x5a, 0, 0, 0, 0, 0});
}

TEST_CASE("NPC service 0x13: buy from a player booth") {
  const std::vector<unsigned char> want{0x25, 0, 0x13, 0, 0, 0, 28, 0, 0,    0, 0x7b, 0x96, 0x29, 0x6b, 0, 0,  0, 0, 0,
                                        0,    0, 0,    1, 0, 0, 0,  7, 0x16, 0, 0,    2,    0,    0,    0, 10, 0, 0, 0};
  CHECK(buildBoothBuy(0x6b29967b, 5639, 2, 10) == want);
}

TEST_CASE("C2S 0x2b: stones into the flyer worn") {
  CHECK(buildCancelAction() == std::array<unsigned char, 2>{0x2a, 0});
  CHECK(buildFlyFuel(17, 1) == std::array<unsigned char, 7>{0x2b, 0, 17, 1, 0, 0, 0});
}
