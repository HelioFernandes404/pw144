#include "features/itinerary.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <numeric>

namespace tcg::features {

namespace {
using platform::Vec3;

constexpr double kOverGroundM = 15, kStepM = 10;  // of the cruise height
constexpr float kSideM = 4, kHeadM = 3;           // room asked round the character
constexpr double kDeckM = 12;                     // a goal higher over the terrain: a deck, no way by ground
constexpr std::size_t kStones = 3;                // waypoints priced: the nearest to the goal

double flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.z - b.z); }

bool cruiseClear(const TravelWorld& w, const Vec3& a, const Vec3& b, float y) {
  double len = flat(a, b);
  float sx = len > 0 ? static_cast<float>((a.z - b.z) / len) * kSideM : 0;
  float sz = len > 0 ? static_cast<float>((b.x - a.x) / len) * kSideM : 0;
  for (auto [side, up] : {std::pair{0.F, 0.F}, {1.F, 0.F}, {-1.F, 0.F}, {0.F, kHeadM}, {0.F, -kHeadM}})
    if (!w.clear({a.x + sx * side, y + up, a.z + sz * side}, {b.x + sx * side, y + up, b.z + sz * side})) return false;
  return true;
}

// Every way from one start, without a stone.
void price(const TravelWorld& w, const TravelCost& c, const TravelMeans& means, const Vec3& from, const Vec3& goal, int stone,
           std::vector<TravelWay>& out) {
  double d = flat(from, goal), before = stone >= 0 ? c.stoneS : 0;
  double best = std::numeric_limits<double>::infinity();
  if (means.wings && d > c.feetMaxM / 2)
    if (auto y = lowestCruise(w, from, goal)) {
      best = c.wingsS + d / c.wingsMps + std::max(0.0, *y - from.y) * c.upSPerM + std::max(0.0, *y - goal.y) * c.downSPerM;
      out.push_back({"wings", stone, before + best, *y, 0});
    }
  auto ground = w.ground(goal.x, goal.z);
  if (!ground || goal.y - *ground > kDeckM) return;
  bool feet = d <= c.feetMaxM || !means.horse;
  double fixed = feet ? 0 : c.horseS, mps = feet ? c.feetMps : c.horseMps;
  if (!feet && fixed + d / mps >= best) return;  // even a straight way loses: no search
  if (auto m = w.path(from, goal)) out.push_back({feet ? "feet" : "horse", stone, before + fixed + *m / mps, 0, *m});
}
}  // namespace

std::optional<double> lowestCruise(const TravelWorld& w, const Vec3& a, const Vec3& b, double maxY) {
  auto top = highestGround(w.ground, {a.x, a.z}, {b.x, b.z});
  if (!top) return std::nullopt;
  double y = std::max(*top + kOverGroundM, static_cast<double>(std::max(a.y, b.y)) + kOverGroundM / 2);
  while (y <= maxY) {
    if (cruiseClear(w, a, b, static_cast<float>(y))) return y;
    y += kStepM;
  }
  return std::nullopt;
}

std::vector<TravelWay> itinerary(const TravelWorld& w, const TravelCost& c, const TravelMeans& means, const Vec3& from,
                                 const Vec3& goal, const std::vector<Vec3>& waypoints) {
  std::vector<TravelWay> plain, stones;
  price(w, c, means, from, goal, -1, plain);
  std::vector<int> order(waypoints.size());
  std::iota(order.begin(), order.end(), 0);
  auto left = [&](int i) { return flat(waypoints[static_cast<std::size_t>(i)], goal); };
  auto n = std::min(kStones, order.size());
  std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(n), order.end(),
                    [&](int i, int j) { return left(i) < left(j); });
  for (std::size_t k = 0; k < n && left(order[k]) < flat(from, goal); ++k)
    price(w, c, means, waypoints[static_cast<std::size_t>(order[k])], goal, order[k], stones);
  auto quicker = [](const TravelWay& a, const TravelWay& b) { return a.seconds < b.seconds; };
  std::sort(plain.begin(), plain.end(), quicker);
  std::sort(stones.begin(), stones.end(), quicker);
  bool worth = !stones.empty() && (plain.empty() || stones.front().seconds + c.stoneSavesS <= plain.front().seconds);
  auto& first = worth ? stones : plain;
  auto& then = worth ? plain : stones;
  std::move(then.begin(), then.end(), std::back_inserter(first));
  return first;
}

}  // namespace tcg::features
