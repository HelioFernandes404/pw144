#include "features/rivals.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace {
constexpr double kReachM = 5;    // next to the Mine (live: 2.7 m while gathering)
constexpr double kHeightM = 10;  // higher than this over it: passing by
constexpr double kStillM = 0.5;  // moved less than this: standing
constexpr double kMinSpeedMps = 2;
constexpr double kLookM = 60;  // an arriving player farther from the Mine is not judged
constexpr double kLeadS = 2;   // there this much before us
constexpr std::int64_t kStillMs = 1200, kSpeedMs = 600, kStaleMs = 1500;
constexpr double kLossM = 80, kLossS = 8, kMaxLossS = 24;
constexpr std::int64_t kLossMs = 180'000;
}  // namespace

const char* Rivals::kindName(Kind k) { return k == Kind::Standing ? "standing" : "arriving"; }

void Rivals::observe(const std::vector<game::OtherPlayer>& players, std::int64_t nowMs) {
  for (const auto& p : players) {
    auto [it, fresh] = tracks_.try_emplace(p.id);
    auto& t = it->second;
    if (fresh || nowMs - t.seenMs > kStaleMs) t = Track{p.position, p.position, p.position, nowMs, nowMs, nowMs, 0, 0};
    t.at = p.position;
    t.seenMs = nowMs;
    if (game::distance2d(t.rest, t.at) > kStillM) {
      t.rest = t.at;
      t.restMs = nowMs;
    }
    if (nowMs - t.markMs < kSpeedMs) continue;
    double s = static_cast<double>(nowMs - t.markMs) / 1000;
    t.vx = (double(t.at.x) - t.mark.x) / s;
    t.vz = (double(t.at.z) - t.mark.z) / s;
    t.mark = t.at;
    t.markMs = nowMs;
  }
  std::erase_if(tracks_, [&](const auto& t) { return nowMs - t.second.seenMs > kStaleMs; });
}

std::optional<Rivals::Rival> Rivals::at(Point2 mine, std::optional<double> mineY, std::int64_t nowMs,
                                        const std::function<double()>& ourEtaS) const {
  std::optional<Rival> arriving;
  for (const auto& [id, t] : tracks_) {
    if (nowMs - t.seenMs > kStaleMs) continue;
    double dx = mine.x - t.at.x, dz = mine.z - t.at.z, d = std::hypot(dx, dz);
    bool level = !mineY || std::fabs(t.at.y - *mineY) <= kHeightM;
    if (d <= kReachM && level && nowMs - t.restMs >= kStillMs) return Rival{Kind::Standing, id, d, 0};
    double speed = std::hypot(t.vx, t.vz);
    if (!ourEtaS || d > kLookM || speed < kMinSpeedMps) continue;
    double along = (dx * t.vx + dz * t.vz) / speed;  // metres until it is nearest to the Mine
    double miss = std::fabs(dx * t.vz - dz * t.vx) / speed;
    if (along <= 0 || miss > kReachM) continue;
    double eta = along / speed;
    if (!arriving || eta < arriving->etaS) arriving = Rival{Kind::Arriving, id, d, eta};
  }
  if (arriving && arriving->etaS + kLeadS >= ourEtaS()) arriving.reset();
  return arriving;
}

void Rivals::lostAt(Point2 mine, std::int64_t nowMs) {
  std::erase_if(losses_, [&](const Loss& l) { return nowMs - l.ms > kLossMs; });
  losses_.push_back({mine, nowMs});
}

double Rivals::extraSeconds(Point2 mine, std::int64_t nowMs) const {
  double s = 0;
  for (const auto& l : losses_)
    if (nowMs - l.ms <= kLossMs && std::hypot(l.at.x - mine.x, l.at.z - mine.z) <= kLossM) s += kLossS;
  return std::min(s, kMaxLossS);
}

}  // namespace tcg::features
