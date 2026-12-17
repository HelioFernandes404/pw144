#pragma once
// Event log + snapshots + Incident recorder for one Account (ADR 0007).
//   <dir>/events-YYYY-MM-DD.jsonl     one event per line, kept 30 days
//   <dir>/snapshots-YYYY-MM-DD.jsonl  full state every 10 s, kept 30 days
//   <dir>/incidents/<stamp>-<kind>/   events.jsonl, snapshots.jsonl, meta.json, memory.tcgdump.zst
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace tcg::observability {

struct EventLogOptions {
  std::filesystem::path dir;
  int account = 1;
  int retentionDays = 30;
  std::int64_t ringMs = 120'000;                       // incident context window
  std::uint64_t incidentCapBytes = 100ull << 30;       // 100 GB
  std::int64_t incidentDebounceMs = 10 * 60'000;       // per kind
  bool echoToStdout = true;
};

class EventLog final : public EventBus {
 public:
  EventLog(EventLogOptions options, const platform::Clock& clock);
  ~EventLog() override;

  void publish(std::string_view name, std::string_view component, nlohmann::json fields) override;
  void snapshot(nlohmann::json state);
  // Writes an Incident bundle. `dumpPid` > 0 adds a full memory dump (background thread).
  // Returns the incident id, or empty when debounced.
  std::string recordIncident(const std::string& kind, const std::string& detail, int dumpPid);
  void pruneOldLogs();
  const std::filesystem::path& dir() const { return o_.dir; }
  nlohmann::json lastSnapshot() const;

 private:
  void writeLine(const std::string& prefix, const nlohmann::json& j);
  void enforceIncidentCap();

  EventLogOptions o_;
  const platform::Clock& clock_;
  mutable std::mutex mu_;
  std::deque<std::pair<std::int64_t, std::string>> eventRing_, snapshotRing_;
  std::map<std::string, std::int64_t> lastIncident_;
  std::vector<std::thread> dumpThreads_;
  nlohmann::json last_;
};

}  // namespace tcg::observability
