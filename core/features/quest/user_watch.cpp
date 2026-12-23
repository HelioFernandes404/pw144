#include "features/quest/user_watch.h"

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace {
constexpr double kJumpM = 25, kMaxSpeed = 15;  // metres, m/s: no walk or mount covers more between ticks
constexpr double kSameM = 2;
constexpr std::int64_t kForeignMs = 750;  // our own order takes a moment to reach the move work
}  // namespace

const char* userSignName(UserWatch::Sign s) {
  switch (s) {
    case UserWatch::Sign::None: return "none";
    case UserWatch::Sign::Jumped: return "jumped";
    case UserWatch::Sign::Steering: return "steering";
  }
  return "?";
}

UserWatch::Sign UserWatch::tick(std::int64_t nowMs, const platform::Vec3& at, const std::optional<game::MoveOrder>& move,
                                const std::vector<platform::Vec3>& orders, bool ours) {
  double moved = std::hypot(at.x - at_.x, at.z - at_.z);
  bool jumped = seenMs_ >= 0 && moved > kJumpM + kMaxSpeed * static_cast<double>(nowMs - seenMs_) / 1000;
  at_ = at;
  seenMs_ = nowMs;
  if (jumped && !ours) return Sign::Jumped;
  auto ordered = [&] {
    if (move->kind == game::MoveOrder::Direction || move->kind == game::MoveOrder::Keys) return false;
    return std::any_of(orders.begin(), orders.end(),
                       [&](const auto& o) { return std::hypot(o.x - move->to.x, o.z - move->to.z) <= kSameM; });
  };
  if (ours || orders.empty() || !move || ordered()) {
    foreignMs_ = -1;
    return Sign::None;
  }
  if (foreignMs_ < 0) foreignMs_ = nowMs;
  return nowMs - foreignMs_ >= kForeignMs ? Sign::Steering : Sign::None;
}

}  // namespace tcg::features
