#include "features/farm/patrol.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace {
double gap(const Patrol::Stop& a, const Patrol::Stop& b) { return std::hypot(a.x - b.x, a.z - b.z); }
Patrol::Stop stopAt(const platform::Vec3& p) { return {p.x, p.z}; }
constexpr double kStillM = 2;       // moved less: standing still
constexpr std::size_t kSeen = 200;  // places remembered
}  // namespace

void Patrol::set(const std::vector<Stop>& stops, const std::set<std::uint32_t>& tids) {
  stops_ = stops;
  visited_.assign(stops_.size(), false);
  current_.reset();
  fighting();
  if (stops_.empty()) return;
  for (const auto& s : seen_)
    if (tids.contains(s.tid) && gap(stops_[nearest(s.at)], s.at) <= c_.sameM) merge(s.at);
}

std::size_t Patrol::nearest(const Stop& at) const {
  auto it = std::min_element(stops_.begin(), stops_.end(), [&](const Stop& a, const Stop& b) { return gap(a, at) < gap(b, at); });
  return static_cast<std::size_t>(it - stops_.begin());
}

void Patrol::merge(const Stop& at) {
  auto i = nearest(at);
  if (gap(stops_[i], at) <= c_.sameM) {
    stops_[i] = at;
  } else {  // no spawn known here: a stop of its own, visited just now
    stops_.push_back(at);
    visited_.push_back(true);
  }
}

void Patrol::saw(std::uint32_t tid, const Stop& at) {
  auto known = std::find_if(seen_.begin(), seen_.end(), [&](const Seen& s) { return s.tid == tid && gap(s.at, at) <= c_.sameM; });
  if (known != seen_.end()) return;
  if (seen_.size() >= kSeen) seen_.erase(seen_.begin());
  seen_.push_back({tid, at});
  if (on()) merge(at);
}

void Patrol::markNear(const platform::Vec3& here) {
  for (std::size_t i = 0; i < stops_.size(); ++i)
    if (gap(stops_[i], stopAt(here)) <= c_.reachM) visited_[i] = true;
}

bool Patrol::reached(const platform::Vec3& here, const Stop& at, std::int64_t nowMs) {
  markNear(here);
  if (stillMs_ < 0 || gap(stopAt(here), stopAt(still_)) > kStillM) still_ = here, stillMs_ = nowMs;
  double d = gap(stopAt(here), at);
  bool there = d <= c_.reachM || (d <= c_.nearM && nowMs - stillMs_ >= c_.stillMs);
  if (there) stillMs_ = -1;
  return there;
}

bool Patrol::empty(std::int64_t nowMs) {
  if (emptyMs_ < 0) emptyMs_ = nowMs;
  return nowMs - emptyMs_ >= c_.waitMs;
}

std::optional<Patrol::Stop> Patrol::next(const platform::Vec3& here) {
  fighting();
  if (stops_.empty()) return std::nullopt;
  auto leaving = current_.value_or(nearest(stopAt(here)));
  markNear(here);
  visited_[leaving] = true;
  if (std::all_of(visited_.begin(), visited_.end(), [](bool b) { return b; })) {  // a new lap
    visited_.assign(stops_.size(), false);
  }
  std::optional<std::size_t> best;
  for (std::size_t i = 0; i < stops_.size(); ++i)
    if (i != leaving && !visited_[i] && (!best || gap(stops_[i], stopAt(here)) < gap(stops_[*best], stopAt(here)))) best = i;
  if (!best) return std::nullopt;
  current_ = best;
  return stops_[*best];
}

}  // namespace tcg::features
