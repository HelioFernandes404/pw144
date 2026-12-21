#pragma once
// The Daemon's EventBus: every event goes to the log, then to the hooks that react to it
// (Incidents, notifications, an activity's own counters).
#include "observability/event_log.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace tcg::daemon {

class DaemonBus final : public observability::EventBus {
 public:
  using Hook = std::function<void(std::string_view name, const nlohmann::json& fields)>;
  explicit DaemonBus(observability::EventLog& log) : log_(log) {}
  void publish(std::string_view name, std::string_view component, nlohmann::json fields) override {
    nlohmann::json copy = fields;
    log_.publish(name, component, std::move(fields));
    for (auto& h : hooks_) h(name, copy);
  }
  void addHook(Hook h) { hooks_.push_back(std::move(h)); }

 private:
  observability::EventLog& log_;
  std::vector<Hook> hooks_;
};

// Records Incidents (ADR 0007) with a memory dump of the Client when one runs.
class Incidents {
 public:
  explicit Incidents(observability::EventLog& log) : log_(log) {}
  void setClientPid(std::optional<int> pid) { pid_ = pid; }
  int clientPid() const { return pid_.value_or(0); }
  // dumpPid 0: no memory dump (the Client is gone or not readable).
  void record(const std::string& kind, const std::string& detail) { log_.recordIncident(kind, detail, clientPid()); }
  void recordWithoutDump(const std::string& kind, const std::string& detail) { log_.recordIncident(kind, detail, 0); }

 private:
  observability::EventLog& log_;
  std::optional<int> pid_;
};

// The Incidents and notifications every activity shares: death, inventory, session, Challenge.
void installCommonIncidentHooks(DaemonBus& bus, Incidents& incidents);

}  // namespace tcg::daemon
