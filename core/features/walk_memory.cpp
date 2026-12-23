#include "features/walk_memory.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace tcg::features {

namespace {

double apart(const TrailPoint& a, double x, double z) { return std::hypot(a.first - x, a.second - z); }

// The smallest circle over both.
game::Hazard enclose(const game::Hazard& a, const game::Hazard& b) {
  float d = std::hypot(b.x - a.x, b.z - a.z);
  if (d + b.r <= a.r) return a;
  if (d + a.r <= b.r) return b;
  float r = (d + a.r + b.r) / 2, k = (r - a.r) / d;
  return {a.x + (b.x - a.x) * k, a.z + (b.z - a.z) * k, r, 0};
}

std::size_t nearest(const Trail& t, const platform::Vec3& p) {
  auto it =
      std::min_element(t.begin(), t.end(), [&](const auto& a, const auto& b) { return apart(a, p.x, p.z) < apart(b, p.x, p.z); });
  return static_cast<std::size_t>(it - t.begin());
}

}  // namespace

const game::Hazard* learnHazard(std::vector<game::Hazard>& known, game::Hazard hit) {
  constexpr float kWidenM = 3;
  hit.seenS = 0;
  for (std::size_t i = 0; i < known.size();) {
    auto& o = known[i];
    float d = std::hypot(o.x - hit.x, o.z - hit.z);
    if (o.r <= 0 || d >= o.r + hit.r) {
      ++i;
      continue;
    }
    auto both = enclose(o, hit);
    if (d + hit.r <= o.r) both.r = std::max(o.r, std::min(kHazardMaxR, o.r + kWidenM));  // it stopped us inside
    if (both.r > std::max({kHazardMaxR, o.r, hit.r})) {
      ++i;  // too big for one circle: they stand side by side
      continue;
    }
    if (both.r == o.r && both.x == o.x && both.z == o.z) return nullptr;
    hit = both;
    hit.seenS = 0;
    known.erase(known.begin() + static_cast<std::ptrdiff_t>(i));
    i = 0;  // the bigger circle may touch others
  }
  known.push_back(hit);
  return &known.back();
}

bool passThroughHazards(std::vector<game::Hazard>& known, const platform::Vec3& p, const platform::Vec3& start) {
  constexpr float kEdgeM = 2, kLeastR = 2;
  bool changed = false;
  for (auto& h : known) {
    float d = std::hypot(h.x - p.x, h.z - p.z);
    if (h.r <= 0 || d >= h.r - kEdgeM) continue;
    if (std::hypot(h.x - start.x, h.z - start.z) < h.r) continue;  // walking out of it proves nothing
    h.r = d - 1 < kLeastR ? 0 : d - 1;
    h.seenS = 0;
    changed = true;
  }
  return changed;
}

std::vector<game::Hazard> hazardsToAvoid(const std::vector<game::Hazard>& known, const platform::Vec3& goal) {
  constexpr float kRoomM = 2;
  std::vector<game::Hazard> out;
  for (auto h : known) {
    h.r = std::min(h.r, std::hypot(h.x - goal.x, h.z - goal.z) - kRoomM);
    if (h.r > 0) out.push_back(h);
  }
  return out;
}

bool troubleBetween(const std::vector<game::Hazard>& known, const platform::Vec3& from, const platform::Vec3& to) {
  constexpr float kBesideM = 5;
  float dx = to.x - from.x, dz = to.z - from.z, len2 = std::max(dx * dx + dz * dz, 1e-3F);
  return std::any_of(known.begin(), known.end(), [&](const game::Hazard& h) {
    float k = std::clamp(((h.x - from.x) * dx + (h.z - from.z) * dz) / len2, 0.0F, 1.0F);
    return h.r > 0 && std::hypot(from.x + dx * k - h.x, from.z + dz * k - h.z) < h.r + kBesideM;
  });
}

bool TrailBook::add(Trail t) {
  double m = 0;
  for (std::size_t i = 1; i < t.size(); ++i) m += apart(t[i], t[i - 1].first, t[i - 1].second);
  if (m < kMinM) return false;
  constexpr double kSameM = 15;
  std::erase_if(trails_, [&](const Trail& o) {
    return apart(o.front(), t.front().first, t.front().second) < kSameM &&
           apart(o.back(), t.back().first, t.back().second) < kSameM;
  });
  trails_.push_back(std::move(t));
  if (trails_.size() > kMost) trails_.erase(trails_.begin());
  return true;
}

Trail TrailBook::follow(const platform::Vec3& from, const platform::Vec3& to) const {
  Trail best;
  double bestM = std::numeric_limits<double>::infinity();
  for (const auto& t : trails_) {
    auto i = nearest(t, from), j = nearest(t, to);
    double m = apart(t[i], from.x, from.z), end = apart(t[j], to.x, to.z);
    if (i == j || m > kNearM || end > kNearM || m + end >= bestM) continue;
    bestM = m + end;
    best.clear();
    for (auto k = i;; i < j ? ++k : --k) {
      best.push_back(t[k]);
      if (k == j) break;
    }
  }
  return best;
}

}  // namespace tcg::features
