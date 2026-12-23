#pragma once
// Whether the user took the character over during a trip of ours: it jumped (a teleport we did not
// send, a revive) or walks somewhere we did not order. Pure state over what memory says each tick.
#include "game/reader.h"
#include "platform/memory.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace tcg::features {

class UserWatch {
 public:
  enum class Sign { None, Jumped, Steering };

  void reset() { seenMs_ = -1, foreignMs_ = -1; }
  // `orders`: our walks in effect, newest last (empty: ours is not known, steering is not judged).
  // `ours`: a jump now would be ours.
  Sign tick(std::int64_t nowMs, const platform::Vec3& at, const std::optional<game::MoveOrder>& move,
            const std::vector<platform::Vec3>& orders, bool ours);

 private:
  platform::Vec3 at_{};
  std::int64_t seenMs_ = -1;     // at_ is from
  std::int64_t foreignMs_ = -1;  // walking elsewhere since
};

const char* userSignName(UserWatch::Sign s);

}  // namespace tcg::features
