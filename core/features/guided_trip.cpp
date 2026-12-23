#include "features/guided_trip.h"

#include <algorithm>

namespace tcg::features {

void GuidedTrip::start(const platform::Vec3& to, Mode mode, bool canFly) {
  nav_.cancel();
  to_ = to;
  forced_ = mode == Mode::Fly;
  fly_ = forced_ || (mode == Mode::Auto && canFly);
  going_ = false;
  landings_ = 0;
  reason_.clear();
  user_.reset();
  state_ = State::Running;
}

void GuidedTrip::cancel() {
  if (going_) nav_.cancel();
  going_ = false;
  state_ = State::None;
}

void GuidedTrip::leg(const platform::Vec3& here) {
  // A flight lands a few metres off: the rest is walked.
  bool fly = fly_ && landings_ == 0 && (forced_ || game::distance2d(here, to_) > c_.flyMinM);
  nav_.go(to_.x, to_.z, "go", here, fly, 0, fly ? std::max(here.y, to_.y) + c_.flyHeightM : 0);
  fly ? nav_.keepClear(c_.flyClearM) : nav_.walkOnly();
  if (fly && !forced_) nav_.rideIfFaster(to_.y);
  nav_.noAdvice();  // whoever asked for the trip decides at once
  going_ = true;
}

void GuidedTrip::calm(const platform::Vec3& here, bool moving) {
  if (moving || game::distance2d(here, calmAt_) > 1) calmAt_ = here, calmMs_ = clock_.monoMs();
  if (clock_.monoMs() - calmMs_ < c_.calmMs) return;
  reason_.clear();
  user_.reset();
  state_ = State::Running;
}

GuidedTrip::State GuidedTrip::tick(const NavView& v, const std::optional<game::MoveOrder>& move) {
  const auto& here = v.position;
  if (state_ == State::Paused) calm(here, move.has_value());
  if (state_ != State::Running) return state_;
  if (!going_ && game::distance2d(here, to_) <= c_.arriveM) return state_ = State::Arrived;
  if (!going_) leg(here);
  static const std::vector<platform::Vec3> kNone;
  auto sign = user_.tick(clock_.monoMs(), here, move, nav_.active() ? nav_.orders() : kNone, nav_.jumping());
  if (sign != UserWatch::Sign::None) {
    nav_.cancel();
    going_ = false;
    calmAt_ = here;
    calmMs_ = clock_.monoMs();
    reason_ = std::string("user_") + userSignName(sign);
    return state_ = State::Paused;
  }
  switch (nav_.tick(v)) {
    case Navigator::Status::Arrived:
      going_ = false;
      if (game::distance2d(here, to_) <= c_.arriveM || ++landings_ > 2) state_ = State::Arrived;
      break;
    case Navigator::Status::Failed:
      going_ = false;
      reason_ = nav_.failure() == "blocked" ? "blocked" : "unreachable";
      state_ = State::Failed;
      break;
    default: break;
  }
  return state_;
}

}  // namespace tcg::features
