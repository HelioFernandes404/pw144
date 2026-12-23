#pragma once
// One service at an NPC wherever it is (tcg npc buy, tcg skill learn): go there, stand next to it, hello,
// the service; a number read from memory says whether it worked. Uses the trip and the service every
// other visit uses.
#include "features/guided_trip.h"
#include "features/npc_service.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tcg::features {

struct VisitOrder {
  std::uint32_t npc = 0;  // tid
  platform::Vec3 at;      // its spawn
  NpcRequest request;
};

class NpcVisit {
 public:
  enum class State { None, Going, Paused, Serving, Done, Failed };

  NpcVisit(NpcServiceConfig service, GuidedTrip& trip, ActionExecutor& exec, const platform::Clock& clock)
      : trip_(trip), npc_(service, exec, clock) {}

  // `have`: what the service adds to, now (units in the bag, level of the skill).
  void start(const VisitOrder& order, int have, bool canFly);
  State tick(const NavView& v, const std::optional<game::MoveOrder>& move,
             const std::optional<std::vector<game::ServiceNpc>>& npcs, int have);
  void cancel();
  bool active() const { return state_ == State::Going || state_ == State::Paused || state_ == State::Serving; }
  const std::string& reason() const { return reason_; }

 private:
  State fail(const std::string& why);
  State serve(const platform::Vec3& here, const std::optional<std::vector<game::ServiceNpc>>& npcs, int have);

  GuidedTrip& trip_;
  NpcService npc_;
  VisitOrder order_;
  State state_ = State::None;
  int had_ = 0, closer_ = 0;
  bool greeted_ = false, sent_ = false;
  std::string reason_;
};

}  // namespace tcg::features
