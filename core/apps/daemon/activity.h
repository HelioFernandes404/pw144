#pragma once
// An Account's activity (config [account] mode): the Route, Auto Farm/Auto Quest, or TK.
// The Daemon runs exactly one; it owns its engines, its socket commands and its status.
#include "apps/daemon/ai_hub.h"
#include "apps/daemon/daemon_bus.h"
#include "apps/daemon/tick_watch.h"
#include "apps/daemon/world.h"
#include "config/config.h"
#include "features/executor.h"
#include "features/host_monitor.h"
#include "features/navigator.h"
#include "features/questing.h"
#include "platform/clock.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>

namespace tcg::daemon {

// What every activity is built with.
struct Services {
  const config::AccountConfig& acc;
  bool observe;    // read-only Daemon: never starts anything
  bool autoStart;  // start the activity once in world (tcgd without --no-route)
  features::ActionExecutor& exec;
  DaemonBus& bus;
  Incidents& incidents;
  AiHub& ai;
  const platform::Clock& clock;
  TickWatch* watch = nullptr;

  // What the tick does now, for daemon.tick_stalled.
  void phase(const char* name) const {
    if (watch) watch->phase(name);
  }
};

// What the Daemon knows this tick, besides the World.
struct TickState {
  bool ready = false;            // session in world and the executor answering
  bool challengeActive = false;  // a Challenge is open: hands off the character
  const features::HostMonitor* host = nullptr;
};

// A socket request (docs/protocol/socket.md).
struct Command {
  int client = -1;
  std::string type;
  const nlohmann::json& req;
};

class Activity {
 public:
  virtual ~Activity() = default;
  virtual const char* name() const = 0;  // status "activity"
  virtual void tick(const World& world, const TickState& t) = 0;
  // A command this activity owns. nullopt: not ours; a null json: handled, no reply.
  virtual std::optional<nlohmann::json> handle(const Command& c, const World& world) = 0;
  // Its part of the status (engines, Navigator).
  virtual void describe(nlohmann::json& status) const = 0;
  // Extra fields for `quest.list` (Auto Quest's candidates and rejections).
  virtual void describeQuests(const features::QuestView&, nlohmann::json&) const {}
  // An advisor AI went away (its plan is void).
  virtual void onAiGone(const std::string&) {}
  // The character is stuck and only a new login frees it (asked once).
  virtual bool takeRelogRequest() { return false; }
  // Drives the character now: debug commands (move.to, payload.cmd) wait until it stops.
  virtual bool drivesCharacter() const = 0;
  virtual void shutdown() = 0;
};

// The Navigator's part of the status (Route UI, tcg status).
inline nlohmann::json navStatus(const features::Navigator& nav) {
  return {{"status", static_cast<int>(nav.status())},
          {"purpose", nav.purpose()},
          {"flying", nav.flying()},
          {"dest", {nav.destination().x, nav.destination().z}}};
}

}  // namespace tcg::daemon
