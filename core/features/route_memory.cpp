#include "features/route_memory.h"

#include "observability/events.h"  // generated

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <vector>

namespace tcg::features {

using nlohmann::json;
namespace ev = tcg::events;
namespace fs = std::filesystem;

namespace {

constexpr int kFileVersion = 1;

double numberOr(const json& j, const char* key, double fallback) {
  auto it = j.find(key);
  return it != j.end() && it->is_number() ? it->get<double>() : fallback;
}

std::string textOf(const json& j, const char* key) {
  auto it = j.find(key);
  return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

// The log's "2026-12-22T12:33:04.066Z".
std::optional<std::int64_t> epochOf(const std::string& iso) {
  if (iso.size() != 24 || iso[10] != 'T' || iso[23] != 'Z') return std::nullopt;
  bool good = true;
  auto number = [&](std::size_t at, std::size_t n) {
    int v = 0;
    auto [end, error] = std::from_chars(iso.data() + at, iso.data() + at + n, v);
    good = good && error == std::errc() && end == iso.data() + at + n;
    return v;
  };
  int y = number(0, 4), mo = number(5, 2), d = number(8, 2);
  int h = number(11, 2), mi = number(14, 2), s = number(17, 2), ms = number(20, 3);
  if (!good) return std::nullopt;
  std::chrono::year_month_day day{std::chrono::year(y), std::chrono::month(static_cast<unsigned>(mo)),
                                  std::chrono::day(static_cast<unsigned>(d))};
  if (!day.ok()) return std::nullopt;
  auto t = std::chrono::sys_days(day) + std::chrono::hours(h) + std::chrono::minutes(mi) + std::chrono::seconds(s);
  return std::chrono::duration_cast<std::chrono::milliseconds>(t.time_since_epoch()).count() + ms;
}

}  // namespace

RouteMemory::Cell RouteMemory::cellOf(double x, double z) const {
  return {static_cast<int>(std::floor(x / c_.cellM)), static_cast<int>(std::floor(z / c_.cellM))};
}

RouteMemory::Stats RouteMemory::faded(Stats s, std::int64_t nowMs) const {
  if (nowMs <= s.atMs) return s;  // same moment, or the clock went back
  double f = std::exp2(-static_cast<double>(nowMs - s.atMs) / 3'600'000.0 / c_.halfLifeH);
  for (double* v : {&s.attempts, &s.gathers, &s.attacks, &s.gatherS, &s.attackS}) *v *= f;
  s.atMs = nowMs;
  return s;
}

double RouteMemory::riskOf(const Stats& s, double average) const {
  return (s.attacks + c_.priorVisits * average) / (s.gathers + s.attacks + c_.priorVisits);
}

double RouteMemory::lossOf(const Stats& s, double average) const {
  return (s.attackS + c_.priorVisits * average) / (s.attacks + c_.priorVisits);
}

RouteMemory::Risk RouteMemory::at(double x, double z, std::int64_t nowMs) const {
  auto all = faded(all_, nowMs);
  double averageRisk = riskOf(all, c_.startRisk), averageLoss = lossOf(all, c_.startLossS);
  Risk r{averageRisk, averageLoss};
  if (auto it = cells_.find(cellOf(x, z)); it != cells_.end()) {
    auto s = faded(it->second, nowMs);
    r.risk = riskOf(s, averageRisk);
    r.lossS = lossOf(s, averageLoss);
    r.visits = s.gathers + s.attacks;
    if (r.risk > averageRisk && static_cast<double>(nowMs - s.checkedMs) >= c_.recheckH * 3'600'000.0) {
      r.risk = averageRisk;
      r.lossS = averageLoss;
      r.recheck = true;
    }
  }
  r.risk = std::min(r.risk, c_.maxRisk);
  // One Mine takes 1 / (1 - risk) visits, all but the last one attacked. With this added to the
  // travel and the gathering, 1 / seconds is the true rate of Mines at this place.
  r.extraS = r.risk / (1 - r.risk) * r.lossS;
  return r;
}

RouteMemory::Totals RouteMemory::totals(std::int64_t nowMs) const {
  auto all = faded(all_, nowMs);
  return {cells_.size(), all.gathers, all.attacks};
}

// ---------------------------------------------------------------- learning

double RouteMemory::visitSeconds(const Visit& v, std::int64_t nowMs, double fallback) const {
  double s = static_cast<double>(nowMs - v.sinceMs) / 1000;
  return v.timed && s >= 0 && s <= c_.maxVisitS ? s : fallback;
}

void RouteMemory::count(const Visit& v, const Stats& result, std::int64_t nowMs) {
  for (Stats* s : {&cells_[cellOf(v.x, v.z)], &all_}) {
    *s = faded(*s, nowMs);
    s->attempts += result.attempts;
    s->gathers += result.gathers;
    s->attacks += result.attacks;
    s->gatherS += result.gatherS;
    s->attackS += result.attackS;
    if (result.gathers + result.attacks > 0) s->checkedMs = std::max(s->checkedMs, nowMs);
  }
}

void RouteMemory::choose(const json& f, std::int64_t nowMs) {
  double x = numberOr(f, "x", NAN), z = numberOr(f, "z", NAN);
  // Far past any map: a cell index must fit an int.
  if (!(std::fabs(x) < 1e6 && std::fabs(z) < 1e6)) {
    visit_.reset();
    return;
  }
  auto tid = static_cast<std::uint32_t>(numberOr(f, "tid", 0));
  bool waiting = numberOr(f, "remaining_s", 0) > 0;
  // Chosen again on the way (a hit in flight, a Challenge): the same visit goes on.
  if (visit_ && visit_->x == x && visit_->z == z && visit_->tid == tid && !visit_->attacked && visit_->timed) return;
  visit_ = Visit{x, z, tid, nowMs, !waiting};
}

void RouteMemory::attack(Visit& v, std::int64_t nowMs) {
  if (v.attacked) return;  // one attack per visit: route.evade comes before gathering.failed
  v.attacked = true;
  auto average = lossOf(faded(all_, nowMs), c_.startLossS);
  Stats s;
  s.attempts = s.attacks = 1;
  s.attackS = visitSeconds(v, nowMs, average);
  count(v, s, nowMs);
}

void RouteMemory::gather(const Visit& v, std::int64_t nowMs) {
  Stats s;
  s.attempts = v.attacked ? 0 : 1;  // attacked, came back, gathered: still one attempt
  s.gathers = 1;
  auto all = faded(all_, nowMs);
  s.gatherS = visitSeconds(v, nowMs, all.gathers > 0 ? all.gatherS / all.gathers : 0);
  count(v, s, nowMs);
}

bool RouteMemory::observe(std::string_view event, const json& f, std::int64_t nowMs) {
  if (event == ev::RouteTargetChosen::kName) {
    choose(f, nowMs);
    return false;
  }
  if (event == ev::RouteSessionStarted::kName || event == ev::RouteSessionEnded::kName || event == ev::RouteFallback::kName ||
      event == ev::DaemonStarted::kName) {
    visit_.reset();  // a patrol names no place, and a new session starts from nowhere
    return false;
  }
  if (!visit_) return false;
  Visit& v = *visit_;
  if (event == ev::ChallengeOpened::kName) {
    v.timed = false;
    return false;
  }
  if (event == ev::GatheringStarted::kName) {
    v.started = true;
    return false;
  }
  if (event == ev::RouteEvade::kName) {
    bool first = !v.attacked;
    attack(v, nowMs);
    return first;
  }
  if (event == ev::HostDied::kName) {
    if (v.started) attack(v, nowMs);  // on the way it died of the place left behind
  } else if (event == ev::GatheringGathered::kName) {
    gather(v, nowMs);
  } else if (event == ev::GatheringFailed::kName || event == ev::RouteMineGone::kName) {
    auto reason = textOf(f, "reason");
    // The hit came from the place left behind, and the character goes back to this Mine.
    if (reason == "hit_on_the_way") return false;
    if (reason == "attacked") {
      attack(v, nowMs);
    } else if (!v.attacked) {  // taken, not there...: an attempt, but it says nothing about risk
      Stats s;
      s.attempts = 1;
      count(v, s, nowMs);
    }
  } else {
    return false;
  }
  visit_.reset();
  return true;
}

// ---------------------------------------------------------------- file

json RouteMemory::toJson() const {
  json cells = json::array();
  for (const auto& [k, s] : cells_)
    cells.push_back({k.first, k.second, s.attempts, s.gathers, s.attacks, s.gatherS, s.attackS, s.atMs, s.checkedMs});
  return {{"version", kFileVersion},
          {"cell_m", c_.cellM},
          {"columns", {"cx", "cz", "attempts", "gathers", "attacks", "gather_s", "attack_s", "at_ms", "checked_ms"}},
          {"cells", std::move(cells)}};
}

RouteMemory::LoadResult RouteMemory::load(const fs::path& path) {
  cells_.clear();
  all_ = {};
  visit_.reset();
  std::error_code ec;
  if (!fs::exists(path, ec)) return LoadResult::Missing;
  std::ifstream in(path);
  auto j = json::parse(in, nullptr, false);
  if (!j.is_object() || numberOr(j, "version", 0) != kFileVersion || numberOr(j, "cell_m", 0) != c_.cellM ||
      !j.contains("cells") || !j["cells"].is_array())
    return LoadResult::Corrupt;
  std::map<Cell, Stats> cells;
  std::int64_t newest = 0;
  for (const auto& row : j["cells"]) {
    if (!row.is_array() || row.size() != 9) return LoadResult::Corrupt;
    std::vector<double> v;
    for (const auto& n : row) {
      if (!n.is_number()) return LoadResult::Corrupt;
      v.push_back(n.get<double>());
    }
    if (std::fabs(v[0]) > 1e6 || std::fabs(v[1]) > 1e6) return LoadResult::Corrupt;
    if (std::any_of(v.begin() + 2, v.end(), [](double n) { return !(n >= 0 && n < 1e15); })) return LoadResult::Corrupt;
    Stats s{v[2], v[3], v[4], v[5], v[6], static_cast<std::int64_t>(v[7]), static_cast<std::int64_t>(v[8])};
    newest = std::max(newest, s.atMs);
    cells[{static_cast<int>(v[0]), static_cast<int>(v[1])}] = s;
  }
  cells_ = std::move(cells);
  all_.atMs = newest;
  for (const auto& [k, cell] : cells_) {
    auto s = faded(cell, newest);
    all_.attempts += s.attempts;
    all_.gathers += s.gathers;
    all_.attacks += s.attacks;
    all_.gatherS += s.gatherS;
    all_.attackS += s.attackS;
  }
  return LoadResult::Loaded;
}

bool RouteMemory::save(const fs::path& path) const {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  auto tmp = path;
  tmp += ".tmp";
  {
    std::ofstream out(tmp);
    out << toJson().dump() << "\n";
    out.close();
    if (!out) return false;
  }
  fs::rename(tmp, path, ec);
  return !ec;
}

std::optional<std::size_t> RouteMemory::replay(const fs::path& logDir) {
  std::vector<fs::path> files;
  std::error_code ec;
  if (!fs::exists(logDir, ec) && !ec) return 0;  // nothing recorded yet
  for (fs::directory_iterator it(logDir, ec), end; !ec && it != end; it.increment(ec)) {
    auto name = it->path().filename().string();
    if (name.rfind("events-", 0) == 0 && it->path().extension() == ".jsonl") files.push_back(it->path());
  }
  if (ec) return std::nullopt;
  std::sort(files.begin(), files.end());  // the date is in the name
  std::size_t events = 0;
  for (const auto& file : files) {
    std::ifstream in(file);
    if (!in) return std::nullopt;
    for (std::string line; std::getline(in, line);) {
      auto e = json::parse(line, nullptr, false);
      if (!e.is_object()) continue;
      auto at = epochOf(textOf(e, "ts"));
      if (!at) continue;
      ++events;
      observe(textOf(e, "event"), e, *at);
    }
    if (in.bad()) return std::nullopt;
  }
  return events;
}

}  // namespace tcg::features
