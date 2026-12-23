#include "features/npc_visit.h"

namespace tcg::features {

namespace {
constexpr double kLoadedM = 15, kTalkM = 3;  // the NPC near its spawn; next to it
constexpr int kCloser = 3;                   // walks up to where the NPC really stands
}  // namespace

void NpcVisit::start(const VisitOrder& order, int have, bool canFly) {
  order_ = order;
  had_ = have;
  closer_ = 0;
  greeted_ = sent_ = false;
  reason_.clear();
  npc_.reset();
  trip_.start(order.at, GuidedTrip::Mode::Auto, canFly);
  state_ = State::Going;
}

void NpcVisit::cancel() {
  trip_.cancel();
  npc_.close();
  state_ = State::None;
}

NpcVisit::State NpcVisit::fail(const std::string& why) {
  npc_.close();
  reason_ = why;
  return state_ = State::Failed;
}

NpcVisit::State NpcVisit::tick(const NavView& v, const std::optional<game::MoveOrder>& move,
                               const std::optional<std::vector<game::ServiceNpc>>& npcs, int have) {
  if (state_ == State::Going || state_ == State::Paused) switch (trip_.tick(v, move)) {
      case GuidedTrip::State::Arrived: state_ = State::Serving; break;
      case GuidedTrip::State::Failed: return fail(trip_.reason());
      case GuidedTrip::State::Paused: reason_ = trip_.reason(); return state_ = State::Paused;
      default: return state_ = State::Going;
    }
  return state_ == State::Serving ? serve(v.position, npcs, have) : state_;
}

NpcVisit::State NpcVisit::serve(const platform::Vec3& here, const std::optional<std::vector<game::ServiceNpc>>& npcs, int have) {
  if (sent_) {
    if (have > had_) {
      npc_.close();
      return state_ = State::Done;
    }
    auto reply = npc_.overdue();
    if (reply == NpcService::Reply::Refused) return fail("refused");
    if (reply == NpcService::Reply::Retry) greeted_ = sent_ = false;
    return state_;
  }
  if (greeted_) {
    auto s = npc_.send(order_.request);
    if (s == NpcService::Send::Failed) return fail("send_failed");
    sent_ = s == NpcService::Send::Sent;
    return state_;
  }
  if (!npcs) return state_;
  const auto* n = nearestNpc(npcs, order_.npc, here, kLoadedM);
  if (!n) return fail("npc_not_found");
  if (game::distance2d(n->position, here) > kTalkM) {
    if (++closer_ > kCloser) return fail("npc_out_of_reach");
    trip_.start(n->position, GuidedTrip::Mode::Walk, false);
    return state_ = State::Going;
  }
  auto g = npc_.greet(here, n->id);
  if (g == NpcService::Greet::Failed) return fail("hello_failed");
  greeted_ = g == NpcService::Greet::Greeted;
  return state_;
}

}  // namespace tcg::features
