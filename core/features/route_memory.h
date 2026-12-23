#pragma once
// Route Memory: what each place of the Route has cost so far (docs/design/phase-0.3.md). It learns
// from the event stream itself, so the running Daemon and a replay of old logs learn the same.
// Per cell of the world: Gatherings, attacks and the seconds they took. Old data fades by half
// every halfLifeH; a place with few visits is pulled towards the average of all places.
// Per place only, not per Mine kind: the kind added nothing on account 2's logs (2026-12-22).
#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace tcg::features {

struct RouteMemoryConfig {
  double cellM = 60;
  double priorVisits = 4;  // the average weighs as much as this many visits to the place
  double halfLifeH = 48;
  // Not tried for this long: judged as an average place again, so no place is avoided for ever.
  double recheckH = 12;
  double maxRisk = 0.9;
  // The average before any data (account 2, 2026-12-21/22).
  double startRisk = 0.3, startLossS = 30;
  double maxVisitS = 180;  // longer is something else (a pause, a wait), not the price of the place
};

class RouteMemory {
 public:
  struct Risk {
    double risk = 0;    // chance that a visit ends in an attack
    double lossS = 0;   // seconds an attacked visit takes
    double extraS = 0;  // expected seconds lost to attacks per Mine gathered here
    double visits = 0;  // faded number of visits behind it
    bool recheck = false;
  };
  struct Totals {
    std::size_t cells = 0;
    double gathers = 0, attacks = 0;
  };
  enum class LoadResult { Loaded, Missing, Corrupt };

  explicit RouteMemory(RouteMemoryConfig config = {}) : c_(config) {}

  // One event of the log (or of the bus), in order. true: a visit was added.
  bool observe(std::string_view event, const nlohmann::json& fields, std::int64_t epochMs);
  Risk at(double x, double z, std::int64_t nowMs) const;
  Totals totals(std::int64_t nowMs) const;

  nlohmann::json toJson() const;
  // A missing or unreadable file, or one with other cells, leaves the memory empty.
  LoadResult load(const std::filesystem::path& path);
  bool save(const std::filesystem::path& path) const;  // false: not written (never throws)
  // Learns every events-*.jsonl of the folder, oldest first; bad lines are skipped. Events read.
  // nullopt: a log could not be read, the memory is not whole.
  std::optional<std::size_t> replay(const std::filesystem::path& logDir);

 private:
  using Cell = std::pair<int, int>;
  struct Stats {
    double attempts = 0, gathers = 0, attacks = 0, gatherS = 0, attackS = 0;
    std::int64_t atMs = 0;       // the counts are faded up to here
    std::int64_t checkedMs = 0;  // last visit that ended in a Gathering or an attack
  };
  struct Visit {
    double x = 0, z = 0;
    std::uint32_t tid = 0;
    std::int64_t sinceMs = 0;
    bool timed = true;     // false: a Challenge or a respawn wait is in its time
    bool started = false;  // its Gathering began
    bool attacked = false;
  };

  Cell cellOf(double x, double z) const;
  Stats faded(Stats s, std::int64_t nowMs) const;
  double riskOf(const Stats& s, double average) const;
  double lossOf(const Stats& s, double average) const;
  void choose(const nlohmann::json& fields, std::int64_t nowMs);
  void attack(Visit& v, std::int64_t nowMs);
  void gather(const Visit& v, std::int64_t nowMs);
  void count(const Visit& v, const Stats& result, std::int64_t nowMs);
  double visitSeconds(const Visit& v, std::int64_t nowMs, double fallback) const;

  RouteMemoryConfig c_;
  std::map<Cell, Stats> cells_;
  Stats all_;  // every cell together: the average
  std::optional<Visit> visit_;
};

}  // namespace tcg::features
