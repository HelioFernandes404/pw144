#include "features/farm/escape.h"

#include <numbers>

namespace tcg::features {

void Escape::start(const platform::Vec3& here) {
  double a = (count_++ % 8) * std::numbers::pi / 4;
  exec_.moveTo({here.x + c_.escapeStepM * static_cast<float>(std::cos(a)), here.y,
                here.z + c_.escapeStepM * static_cast<float>(std::sin(a))});
  untilMs_ = clock_.monoMs() + c_.escapeMs;
  from_ = here;
}

Escape::Result Escape::tick(const platform::Vec3& here, bool interrupted) {
  if (untilMs_ <= 0) return Result::None;
  if (clock_.monoMs() < untilMs_ && !interrupted) return Result::Walking;
  untilMs_ = 0;
  if (game::distance2d(here, from_) >= 3) {
    failures_ = 0;
  } else if (++failures_ >= 2) {
    failures_ = 0;
    return Result::Trapped;
  }
  return Result::None;
}

}  // namespace tcg::features
