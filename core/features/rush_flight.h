#pragma once
// Accelerated flight on the long legs of the Route (the user's wish, 2026-12-23): on in the air with rushMinM or
// more ahead, off before the Mine and whenever the character does not get closer: it burns the flyer's charge
// standing still too. Switching on again takes 20 s (re/notes/flight-accel.md).
#include "features/executor.h"
#include "game/reader.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <optional>

namespace tcg::features {

class RushFlight {
 public:
  struct Look {
    std::optional<game::RushFly> state;
    platform::Vec3 position;
    double leftM = 0;           // to the Mine under way; 0: none, or not flying to it
    const char* idle = "near";  // why leftM is 0: gathering, paused, evading
  };

  // minM: legs from this long on. 0: never switches it on.
  RushFlight(double minM, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
      : minM_(minM), exec_(executor), bus_(bus), clock_(clock) {}

  void tick(const Look& l);
  // On, or asked to be, and switched on here: not by the user's hand.
  bool ours() const { return ours_ || asked_ == true; }

 private:
  bool standsStill(const platform::Vec3& p);
  void confirm(const game::RushFly& s, double leftM);
  void send(bool on, const char* reason);
  void emit(const game::RushFly& s, double leftM, bool on, const char* reason);

  double minM_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  bool wasOn_ = false, ours_ = false;
  std::optional<bool> asked_;  // sent, not seen in memory yet
  const char* reason_ = "";
  int tries_ = 0;
  std::int64_t offSinceMs_ = 0;  // since when it should be off; 0: it should not
  std::int64_t sentMs_ = -1'000'000, restUntilMs_ = 0, movedMs_ = 0;
  platform::Vec3 movedAt_;
  int chargeAtOnMs_ = 0;
};

}  // namespace tcg::features
