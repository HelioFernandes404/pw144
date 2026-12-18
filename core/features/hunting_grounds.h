#pragma once
// Hunting Grounds: spawn points of one mob type clustered into areas (phase 0.4).
#include "game/mobs.h"

#include <cstdint>
#include <string>
#include <vector>

namespace tcg::features {

struct HuntingGround {
  std::string id;  // "<tid>-<n>"
  std::uint32_t tid = 0;
  std::string name;
  int level = 0, hp = 0, exp = 0;
  bool aggressive = false;
  bool elite = false;               // leader/boss: HP at least twice the weakest mob of the same level here
  bool single = false;              // one spawn point
  double x = 0, z = 0, radius = 0;  // centroid and farthest point from it
  double xMin = 0, xMax = 0, zMin = 0, zMax = 0;
  std::vector<std::pair<double, double>> points;
};

struct GroundFilter {
  std::string map = "world";
  double xMin = -1e9, xMax = 1e9, zMin = -1e9, zMax = 1e9;
  double linkM = 50;  // points closer than this join one ground
  int minExp = 1;     // drop ambient critters (0 exp)
};

std::vector<HuntingGround> buildHuntingGrounds(const game::MobData& data, const GroundFilter& f);

}  // namespace tcg::features
