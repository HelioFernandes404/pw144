#include "features/teleport_trip.h"

#include "features/npc_service.h"
#include "observability/events.h"  // generated

#include <cmath>

namespace tcg::features {

namespace ev = tcg::events;

namespace {
double d2(const platform::Vec3& a, float x, float z) { return std::hypot(a.x - x, a.z - z); }
}  // namespace

std::optional<game::TeleportRoute> worthTeleport(const TeleportTripConfig& c, const game::TeleportLimits& limits,
                                                 const platform::Vec3& from, const platform::Vec3& goal) {
  if (!c.network || d2(from, goal.x, goal.z) < c.minWalkM) return std::nullopt;
  auto r = c.network->plan(from.x, from.z, goal.x, goal.z, limits, c.plan);
  if (!r || r->walkM - r->costM < c.minSaveM) return std::nullopt;
  return r;
}

void TeleportTrip::reset() {
  checked_ = false;
  hop_ = 0;
  blocked_.clear();
  cancel();
}

void TeleportTrip::cancel() {
  state_ = State::None;
  route_.clear();
}

void TeleportTrip::enter(State s) {
  state_ = s;
  stateMs_ = clock_.monoMs();
}

void TeleportTrip::startHop() {
  enter(State::Walk);
  tries_ = 0;
}

bool TeleportTrip::plan(const platform::Vec3& from, const platform::Vec3& goal, const std::string& purpose) {
  if (checked_) return false;
  if (!c_.network || !allowed_) {
    checked_ = true;
    return false;
  }
  if (!ctx_.valid) return false;
  checked_ = true;
  auto lim = ctx_.limits;
  lim.blocked.insert(blocked_.begin(), blocked_.end());
  auto r = worthTeleport(c_, lim, from, goal);
  if (!r) return false;
  route_ = r->hops;
  hop_ = 0;
  bus_.emit(ev::NavTeleportPlanned{purpose, static_cast<int>(route_.size()), r->fee, r->walkM, r->costM});
  startHop();
  return true;
}

TeleportTrip::Result TeleportTrip::fail(const std::string& reason) {
  const auto& h = hop();
  blocked_.insert({h.tid, h.waypoint});
  bus_.emit(ev::NavTeleportFailed{static_cast<int>(h.tid), static_cast<int>(h.waypoint), reason});
  cancel();
  return Result::Failed;
}

TeleportTrip::Result TeleportTrip::tick(const platform::Vec3& p) {
  switch (state_) {
    case State::None: return Result::Walking;
    case State::Walk:
      if (d2(p, hop().x, hop().z) > c_.reachM) return Result::Walking;
      exec_.stop();
      enter(State::Settle);  // the server ignores a hello from a character still moving
      return Result::Busy;
    case State::Settle: return greet(p);
    case State::Hello:
      if (clock_.monoMs() - stateMs_ < c_.helloHoldMs) return Result::Busy;
      if (!exec_.transmit(hop().index)) return fail("transmit_refused");
      enter(State::Wait);
      from_ = p;
      ++tries_;
      return Result::Busy;
    case State::Wait: return awaitJump(p);
  }
  return Result::Walking;
}

TeleportTrip::Result TeleportTrip::greet(const platform::Vec3& p) {
  auto waited = clock_.monoMs() - stateMs_;
  if (waited < c_.settleMs) return Result::Busy;
  const game::ServiceNpc* npc = nullptr;
  for (const auto& n : ctx_.npcs)
    if (n.tid == hop().tid && d2(p, n.position.x, n.position.z) < 30) npc = &n;
  if (!npc) return waited > c_.npcWaitMs + c_.settleMs ? fail("npc_not_found") : Result::Busy;
  if (!exec_.npcHello(npc->id)) return fail("hello_refused");
  enter(State::Hello);
  return Result::Busy;
}

TeleportTrip::Result TeleportTrip::awaitJump(const platform::Vec3& p) {
  if (d2(p, from_.x, from_.z) > c_.jumpM) {
    bus_.emit(ev::NavTeleported{static_cast<int>(hop().tid), static_cast<int>(hop().waypoint), p.x, p.z});
    // The teleporter's window outlives the jump and holds the character where it lands (529,664, 2026-12-25).
    exec_.dialogCommand(kNpcDialog, "IDCANCEL");
    if (++hop_ < route_.size()) {
      startHop();
      return Result::Jumped;
    }
    cancel();
    return Result::Done;
  }
  if (clock_.monoMs() - stateMs_ <= c_.jumpWaitMs) return Result::Busy;
  if (tries_ >= c_.transmitAttempts) return fail("no_jump");
  enter(State::Walk);  // it may have slid out of reach (6.3 m from 2202, 2026-12-25): close in, greet again, send once more
  return Result::Busy;
}

}  // namespace tcg::features
