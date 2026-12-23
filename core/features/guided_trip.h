#pragma once
// A trip the user asked for (tcg go): the Navigator carries it out, on wings when it can. It stops
// as soon as the user steers or teleports the character, and goes on after a while of calm.
#include "features/navigator.h"
#include "features/quest/user_watch.h"
#include "platform/clock.h"

#include <cstdint>
#include <optional>
#include <string>

namespace tcg::features {

struct GuidedTripConfig {
  double arriveM = 3;
  double flyMinM = 60, flyHeightM = 45, flyClearM = 22;  // as in QuestConfig
  std::int64_t calmMs = 20'000;
};

class GuidedTrip {
 public:
  enum class State { None, Running, Paused, Arrived, Failed };
  enum class Mode { Auto, Fly, Walk };  // Auto: fly when a flight item is worn and it is far enough

  GuidedTrip(GuidedTripConfig config, Navigator& nav, const platform::Clock& clock) : c_(config), nav_(nav), clock_(clock) {}

  void start(const platform::Vec3& to, Mode mode, bool canFly);
  State tick(const NavView& v, const std::optional<game::MoveOrder>& move);
  void cancel();
  State state() const { return state_; }
  bool active() const { return state_ == State::Running || state_ == State::Paused; }
  const platform::Vec3& destination() const { return to_; }
  const std::string& reason() const { return reason_; }  // Paused, Failed

 private:
  void leg(const platform::Vec3& here);
  void calm(const platform::Vec3& here, bool moving);

  GuidedTripConfig c_;
  Navigator& nav_;
  const platform::Clock& clock_;
  State state_ = State::None;
  platform::Vec3 to_{};
  bool fly_ = false, forced_ = false, going_ = false;
  int landings_ = 0;
  UserWatch user_;
  platform::Vec3 calmAt_{};
  std::int64_t calmMs_ = 0;
  std::string reason_;
};

}  // namespace tcg::features
