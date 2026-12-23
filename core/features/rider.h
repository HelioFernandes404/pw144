#pragma once
// The character's mount (re/notes/pet.md): gets on and off, for the Navigator, and gives it water.
// Every step is asked of the Client and read back from memory; an unanswered one is given up for a while
// and the trip goes on without the mount.
#include "features/executor.h"
#include "game/reader.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace tcg::features {

struct RiderConfig {
  bool ride = false;     // [mount] ride: long ground trips on the mount
  bool feed = false;     // [mount] feed: water as soon as it is hungry
  double minM = 80;      // [mount] min_m: shorter ground trips stay on foot
  double speedMps = 8;   // [mount] speed: Cavalo Inicial (elements.data, live)
  double getOnOffS = 6;  // for the comparison with a flight; an estimate, not measured
  std::int64_t askMs = 8000, resendMs = 2500;
  std::int64_t pauseMs = 10'000;  // after an unanswered step
  int tries = 3;                  // unanswered in a row: no mount for restMs
  std::int64_t restMs = 5 * 60'000;
  std::uint32_t food = 8796;  // Água Fresca
  std::int64_t foodMs = 60'000;
  int feedTries = 3;  // given without the mount being fed: stop until its state changes
};

struct RiderView {
  std::optional<game::Mount> mount;
  std::optional<std::vector<game::InventoryItem>> items;
  bool attacked = false;  // a monster is on the character
  double flyMps = 0;      // 0: unknown
};

class Rider {
 public:
  Rider(RiderConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
      : c_(config), exec_(executor), bus_(bus), clock_(clock) {}

  const RiderConfig& config() const { return c_; }
  // Each tick, before the engines.
  void see(RiderView v);
  // Each tick, after them. fighting: the character fights or rests, which it cannot do in the saddle.
  void tick(bool fighting);

  bool riding() const { return v_.mount && v_.mount->ridden; }
  bool feeding() const { return fedMs_.has_value(); }  // a food item was used and its effect is not seen yet
  // There is a mount to go by, now or in a moment.
  bool available() const;
  double flyMps() const { return v_.flyMps; }
  // One step of getting on or off; true: in progress, the character must stand still.
  // On: never in a fight, in the water or in the air.
  bool mount(const std::optional<game::Motion>& motion);
  bool dismount();

 private:
  enum class Ask { None, On, Off };
  bool ask(Ask what);
  void answered();
  void feed();
  const game::InventoryItem* food() const;
  int foodCount() const;

  RiderConfig c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  RiderView v_;
  Ask asked_ = Ask::None;
  std::int64_t askedMs_ = 0, sentMs_ = 0, pauseUntilMs_ = 0;
  int unanswered_ = 0;
  // Water given and not yet seen to work.
  std::optional<std::int64_t> fedMs_;
  int fedHunger_ = 0, fedTimes_ = 0;
  bool outOfFood_ = false;
};

// Seconds of a flight: up to the cruise height, along, and down again.
double flightSeconds(double distanceM, double climbM, double mps);

}  // namespace tcg::features
