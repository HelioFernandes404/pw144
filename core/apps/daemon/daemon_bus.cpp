#include "apps/daemon/daemon_bus.h"

#include "platform/desktop.h"

namespace tcg::daemon {

namespace ev = tcg::events;

void installCommonIncidentHooks(DaemonBus& bus, Incidents& incidents) {
  bus.addHook([&incidents](std::string_view name, const nlohmann::json& f) {
    if (name == ev::HostDied::kName) {
      incidents.record("death", "the character died");
      platform::notify("tcg: character died", "reviving in town, Incident recorded");
    } else if (name == ev::InventoryFull::kName) {
      incidents.record("inventory_full", "no free inventory slot");
      platform::notify("tcg: inventory full", "Route stopped until slots are freed");
    } else if (name == ev::InventoryLow::kName) {
      platform::notify("tcg: inventory almost full", std::to_string(f.value("free", 0)) + " free slot(s)");
    } else if (name == ev::SessionDisconnected::kName) {
      incidents.recordWithoutDump("disconnect", f.value("reason", ""));  // Client already gone or going
      platform::notify("tcg: disconnected", f.value("reason", ""));
    } else if (name == ev::SessionRestored::kName) {
      platform::notify("tcg: back in world", "after " + std::to_string(f.value("attempts", 0)) + " attempt(s)");
    } else if (name == ev::ChallengeClosed::kName && f.value("outcome", "") != "solved") {
      incidents.record("challenge_failed", f.value("outcome", ""));
      platform::notify("tcg: Challenge not solved", f.value("outcome", ""));
    } else if (name == ev::ChallengePunished::kName) {
      incidents.record("challenge_punished", f.value("detail", ""));
      platform::notify("tcg: punished", f.value("detail", ""));
    }
  });
}

}  // namespace tcg::daemon
