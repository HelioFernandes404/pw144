#include "features/rider.h"

#include "observability/events.h"  // generated

#include <algorithm>

namespace tcg::features {

namespace ev = tcg::events;

void Rider::see(RiderView v) {
  v_ = std::move(v);
  if (asked_ != Ask::None && riding() == (asked_ == Ask::On)) answered();
}

bool Rider::available() const {
  return c_.ride && v_.mount && v_.mount->alive && (unanswered_ < c_.tries || clock_.monoMs() >= pauseUntilMs_);
}

void Rider::answered() {
  auto ms = static_cast<int>(clock_.monoMs() - askedMs_);
  if (asked_ == Ask::On)
    bus_.emit(ev::MountRiding{v_.mount ? v_.mount->name : "", ms});
  else
    bus_.emit(ev::MountLeft{ms});
  asked_ = Ask::None;
  unanswered_ = 0;
}

bool Rider::ask(Ask what) {
  auto now = clock_.monoMs();
  if (asked_ != what || now - sentMs_ > 2 * c_.resendMs) {  // the second: a trip dropped halfway
    if (now < pauseUntilMs_) return false;
    asked_ = what;
    askedMs_ = now;
    sentMs_ = now - c_.resendMs;
  }
  if (now - askedMs_ >= c_.askMs) {
    asked_ = Ask::None;
    ++unanswered_;
    pauseUntilMs_ = now + (unanswered_ >= c_.tries ? c_.restMs : c_.pauseMs);
    bus_.emit(ev::MountRefused{what == Ask::On ? "mount" : "dismount", unanswered_});
    return false;
  }
  if (now - sentMs_ >= c_.resendMs) {
    sentMs_ = now;
    what == Ask::On ? exec_.mount(v_.mount ? v_.mount->slot : 0) : exec_.dismount();
  }
  return true;
}

bool Rider::mount(const std::optional<game::Motion>& motion) {
  if (riding()) return false;
  // The mode stays 1 on the ground after a flight or a walk (live): only a jump (3) is off the ground.
  bool grounded = motion && motion->env == 0 && motion->mode != 3;
  if (!available() || v_.attacked || !grounded) {
    asked_ = Ask::None;
    return false;
  }
  return ask(Ask::On);
}

bool Rider::dismount() { return riding() && ask(Ask::Off); }

void Rider::tick(bool fighting) {
  if (c_.ride && fighting) dismount();
  if (c_.feed) feed();
}

const game::InventoryItem* Rider::food() const {
  if (!v_.items) return nullptr;
  auto it = std::find_if(v_.items->begin(), v_.items->end(), [&](const auto& i) { return i.tid == c_.food; });
  return it == v_.items->end() ? nullptr : &*it;
}

int Rider::foodCount() const {
  int n = 0;
  if (!v_.items) return n;
  for (const auto& i : *v_.items)
    if (i.tid == c_.food) n += i.count;
  return n;
}

void Rider::feed() {
  if (!v_.mount) return;
  const auto& m = *v_.mount;
  auto now = clock_.monoMs();
  if (fedMs_ && m.hunger < fedHunger_) {
    bus_.emit(ev::MountFed{c_.food, foodCount(), m.hunger, m.loyalty});
    fedMs_.reset();
    fedTimes_ = 0;
  }
  if (m.hunger == 0) {
    fedMs_.reset();
    fedTimes_ = 0;
    return;
  }
  if (!v_.items) return;  // read only while hungry or feeding: the fed state above must not need it
  // Only while it is out: the Client refuses the food of a pet in the corral.
  if (!m.ridden || (fedMs_ && now - *fedMs_ < c_.foodMs)) return;
  if (fedTimes_ >= c_.feedTries) {
    if (fedTimes_ == c_.feedTries) ++fedTimes_, bus_.emit(ev::MountFeedFailed{c_.food, m.hunger});
    return;
  }
  const auto* water = food();
  if (!water) {
    if (!outOfFood_) bus_.emit(ev::MountFoodOut{c_.food, m.hunger});
    outOfFood_ = true;
    return;
  }
  outOfFood_ = false;
  if (m.foodCooldownMs > 0 || !exec_.useItem(water->slot)) return;
  fedMs_ = now;
  fedHunger_ = m.hunger;
  ++fedTimes_;
}

double flightSeconds(double distanceM, double climbM, double mps) {
  constexpr double kTakeoffS = 3;
  return kTakeoffS + (distanceM + 2 * std::max(0.0, climbM)) / mps;
}

}  // namespace tcg::features
