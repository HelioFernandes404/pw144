#include "features/rush_flight.h"

#include "observability/events.h"

#include <cmath>

namespace ev = tcg::events;

namespace tcg::features {

namespace {
constexpr double kNearM = 25;            // the end of the leg: braking and the last turn
constexpr int kReserveMs = 5000;         // too little to be worth the 20 s until the next time
constexpr int kEmptyMs = 500;            // the server ends it at about 0.4 s
constexpr std::int64_t kStillMs = 1500;  // not kMovedM in this long: hovering, or stuck
constexpr double kMovedM = 3;
constexpr std::int64_t kOffAfterMs = 300;  // between two Mines there is none for a tick or two
constexpr std::int64_t kAnswerMs = 1500;   // the server's answer; the Client's own limit is 500 ms
constexpr int kTries = 2;
constexpr std::int64_t kRestMs = 60'000;

double round1(double v) { return std::round(v * 10) / 10; }
}  // namespace

bool RushFlight::standsStill(const platform::Vec3& p) {
  auto now = clock_.monoMs();
  if (!movedMs_ || std::hypot(p.x - movedAt_.x, p.y - movedAt_.y, p.z - movedAt_.z) >= kMovedM) {
    movedMs_ = now;
    movedAt_ = p;
  }
  return now - movedMs_ >= kStillMs;
}

void RushFlight::emit(const game::RushFly& s, double leftM, bool on, const char* reason) {
  double charge = s.chargeMs / 1000.0;
  bus_.emit(ev::RouteRush{on, reason, round1(leftM), round1(charge),
                          wasOn_ || !chargeAtOnMs_ ? 0.0 : round1(chargeAtOnMs_ / 1000.0 - charge)});
}

void RushFlight::confirm(const game::RushFly& s, double leftM) {
  bool on = s.on;
  if (on == wasOn_) return;
  wasOn_ = on;
  if (on) chargeAtOnMs_ = s.chargeMs;
  bool ours = asked_ == on;
  emit(s, leftM, on, ours ? reason_ : on ? "by_hand" : s.chargeMs <= kEmptyMs ? "no_charge" : "server");
  ours_ = on && ours;
  asked_.reset();
  tries_ = 0;
  if (!on) chargeAtOnMs_ = 0;
}

void RushFlight::send(bool on, const char* reason) {
  sentMs_ = clock_.monoMs();
  reason_ = reason;
  if (exec_.rushFly(on)) asked_ = on;
}

void RushFlight::tick(const Look& l) {
  if (minM_ <= 0 || !l.state) return;
  auto now = clock_.monoMs();
  bool still = standsStill(l.position);
  const auto& s = *l.state;
  confirm(s, l.leftM);
  bool off = l.leftM < kNearM || still;
  if (!off)
    offSinceMs_ = 0;
  else if (!offSinceMs_)
    offSinceMs_ = now;
  if (now - sentMs_ < kAnswerMs) return;
  if (s.on) {
    // Tried until it is off: every second costs charge. On the ground the server refuses it, and nothing burns.
    if (off && s.flying && now - offSinceMs_ >= kOffAfterMs)
      send(false, l.leftM >= kNearM ? "still" : l.leftM > 0 ? "near" : l.idle);
    return;
  }
  if (asked_ == true && ++tries_ >= kTries) {
    emit(s, l.leftM, false, "refused");
    restUntilMs_ = now + kRestMs;
    tries_ = 0;
  }
  asked_.reset();
  bool can = s.flying && s.cooldownMs <= 0 && s.chargeMs >= kReserveMs && now >= restUntilMs_;
  if (can && !still && l.leftM >= minM_) send(true, "far");
}

}  // namespace tcg::features
