#include "observability/event_log.h"

#include "platform/dump.h"

#include <algorithm>
#include <fstream>
#include <iostream>

namespace tcg::observability {

namespace fs = std::filesystem;

bool isKnownEvent(std::string_view name) {
  for (auto n : tcg::events::kAllEvents)
    if (n == name) return true;
  return false;
}

EventLog::EventLog(EventLogOptions options, const platform::Clock& clock) : o_(std::move(options)), clock_(clock) {
  fs::create_directories(o_.dir / "incidents");
  pruneOldLogs();
}

EventLog::~EventLog() {
  for (auto& t : dumpThreads_)
    if (t.joinable()) t.join();
}

void EventLog::writeLine(const std::string& prefix, const nlohmann::json& j) {
  auto path = o_.dir / (prefix + "-" + platform::dateUtc(clock_.epochMs()) + ".jsonl");
  std::ofstream out(path, std::ios::app | std::ios::binary);
  out << j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
}

void EventLog::publish(std::string_view name, std::string_view component, nlohmann::json fields) {
  nlohmann::json line = {
      {"ts", platform::isoUtc(clock_.epochMs())}, {"account", o_.account}, {"component", component}, {"event", name}};
  for (auto& [k, v] : fields.items()) line[k] = v;
  std::lock_guard lock(mu_);
  writeLine("events", line);
  auto text = line.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
  if (o_.echoToStdout) std::cout << text << "\n" << std::flush;
  auto now = clock_.monoMs();
  eventRing_.emplace_back(now, std::move(text));
  while (!eventRing_.empty() && now - eventRing_.front().first > o_.ringMs) eventRing_.pop_front();
}

void EventLog::snapshot(nlohmann::json state) {
  state["ts"] = platform::isoUtc(clock_.epochMs());
  state["account"] = o_.account;
  std::lock_guard lock(mu_);
  writeLine("snapshots", state);
  auto now = clock_.monoMs();
  snapshotRing_.emplace_back(now, state.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
  while (!snapshotRing_.empty() && now - snapshotRing_.front().first > o_.ringMs) snapshotRing_.pop_front();
  last_ = std::move(state);
}

nlohmann::json EventLog::lastSnapshot() const {
  std::lock_guard lock(mu_);
  return last_;
}

std::string EventLog::recordIncident(const std::string& kind, const std::string& detail, int dumpPid) {
  auto now = clock_.monoMs();
  std::vector<std::string> events, snaps;
  std::string id;
  fs::path dir;
  {
    std::lock_guard lock(mu_);
    auto it = lastIncident_.find(kind);
    if (it != lastIncident_.end() && now - it->second < o_.incidentDebounceMs) return {};
    lastIncident_[kind] = now;
    id = platform::stampUtc(clock_.epochMs()) + "-" + kind;
    dir = o_.dir / "incidents" / id;
    for (auto& e : eventRing_) events.push_back(e.second);
    for (auto& s : snapshotRing_) snaps.push_back(s.second);
  }
  fs::create_directories(dir);
  {
    std::ofstream e(dir / "events.jsonl");
    for (auto& l : events) e << l << '\n';
    std::ofstream s(dir / "snapshots.jsonl");
    for (auto& l : snaps) s << l << '\n';
    std::ofstream m(dir / "meta.json");
    m << nlohmann::json{{"id", id},
                        {"kind", kind},
                        {"detail", detail},
                        {"account", o_.account},
                        {"ts", platform::isoUtc(clock_.epochMs())},
                        {"dump_pid", dumpPid}}
             .dump(2)
      << '\n';
  }
  auto finish = [this, id, kind, dir, dumpPid] {
    std::uint64_t bytes = 0;
    std::string error;
    if (dumpPid > 0) {
      try {
        bytes = platform::writeProcessDump(dumpPid, dir / "memory.tcgdump.zst").fileBytes;
      } catch (const std::exception& ex) {
        error = ex.what();
        std::ofstream(dir / "dump-error.txt") << error << '\n';
      }
    }
    emit(tcg::events::IncidentRecorded{id, kind, dir.string(), bytes});
    enforceIncidentCap();
  };
  if (dumpPid > 0)
    dumpThreads_.emplace_back(finish);
  else
    finish();
  return id;
}

void EventLog::enforceIncidentCap() {
  std::lock_guard lock(mu_);
  std::vector<std::pair<fs::path, std::uint64_t>> dirs;
  std::uint64_t total = 0;
  std::error_code ec;
  for (auto& d : fs::directory_iterator(o_.dir / "incidents", ec)) {
    std::uint64_t size = 0;
    for (auto& f : fs::recursive_directory_iterator(d.path(), ec))
      if (f.is_regular_file(ec)) size += f.file_size(ec);
    dirs.emplace_back(d.path(), size);
    total += size;
  }
  std::sort(dirs.begin(), dirs.end());  // names start with a UTC stamp: oldest first
  for (auto& [path, size] : dirs) {
    if (total <= o_.incidentCapBytes) break;
    fs::remove_all(path, ec);
    total -= size;
  }
}

void EventLog::pruneOldLogs() {
  auto cutoff = platform::dateUtc(clock_.epochMs() - std::int64_t{o_.retentionDays} * 86'400'000);
  std::error_code ec;
  for (auto& f : fs::directory_iterator(o_.dir, ec)) {
    auto name = f.path().filename().string();
    for (std::string prefix : {"events-", "snapshots-"}) {
      if (name.rfind(prefix, 0) != 0 || name.size() < prefix.size() + 10) continue;
      if (name.substr(prefix.size(), 10) < cutoff) fs::remove(f.path(), ec);
    }
  }
}

}  // namespace tcg::observability
