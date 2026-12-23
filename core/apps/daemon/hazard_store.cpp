#include "apps/daemon/hazard_store.h"

#include <unistd.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>

namespace tcg::daemon {

using nlohmann::json;

namespace {

// A learned hazard expires after a day: a false one (a bug, a player in the way) must not block
// a street for every Account forever; a real one is learned again on the next trip.
constexpr std::int64_t kHazardTtlS = 24 * 3600;

std::int64_t unixNow() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// Two Daemons write these: whole files only, each from a name of its own.
void writeJson(const std::filesystem::path& path, const json& j) {
  std::filesystem::create_directories(path.parent_path());
  auto tmp = path;
  tmp += "." + std::to_string(::getpid()) + ".tmp";
  std::ofstream(tmp) << j.dump();
  std::filesystem::rename(tmp, path);
}

}  // namespace

std::filesystem::path hazardsPath(const config::AccountConfig& acc) {
  return acc.runDir.parent_path() / "shared" / "hazards-world.json";
}

std::vector<game::Hazard> loadHazards(const std::filesystem::path& path) {
  std::vector<game::Hazard> out;
  auto now = unixNow();
  if (std::ifstream in(path); in) {
    auto j = json::parse(in, nullptr, false);
    if (j.is_array())
      for (const auto& h : j) {
        if (!h.is_array() || h.size() < 3) continue;
        std::int64_t seen = h.size() >= 4 ? h[3].get<std::int64_t>() : now;
        if (now - seen > kHazardTtlS) continue;
        out.push_back({h[0].get<float>(), h[1].get<float>(), h[2].get<float>(), seen});
      }
  }
  return out;
}

void saveHazards(const std::filesystem::path& path, const std::vector<game::Hazard>& ours) {
  auto all = loadHazards(path);
  auto now = unixNow();
  for (auto h : ours) {
    if (h.seenS == 0) {
      std::erase_if(all, [&](const game::Hazard& o) {
        float d = std::hypot(o.x - h.x, o.z - h.z);
        return d < 1 || d + o.r <= h.r + 0.5F;
      });
      h.seenS = now;
    }
    if (h.r <= 0 || now - h.seenS > kHazardTtlS) continue;
    if (std::none_of(all.begin(), all.end(), [&](const game::Hazard& o) { return std::hypot(o.x - h.x, o.z - h.z) < 1; }))
      all.push_back(h);
  }
  json j = json::array();
  for (const auto& h : all) j.push_back({h.x, h.z, h.r, h.seenS});
  writeJson(path, j);
}

std::filesystem::path trailsPath(const config::AccountConfig& acc) {
  return acc.runDir.parent_path() / "shared" / "trails-world.json";
}

features::TrailBook loadTrails(const std::filesystem::path& path) {
  features::TrailBook book;
  std::ifstream in(path);
  auto j = in ? json::parse(in, nullptr, false) : json();
  if (!j.is_array()) return book;
  for (const auto& t : j) {
    features::Trail trail;
    for (const auto& p : t)
      if (p.is_array() && p.size() == 2 && p[0].is_number() && p[1].is_number())
        trail.emplace_back(p[0].get<float>(), p[1].get<float>());
    if (!trail.empty()) book.add(std::move(trail));
  }
  return book;
}

void saveTrails(const std::filesystem::path& path, const features::TrailBook& ours) {
  auto book = loadTrails(path);
  for (const auto& t : ours.all()) book.add(t);
  json j = json::array();
  for (const auto& t : book.all()) {
    json points = json::array();
    for (auto [x, z] : t) points.push_back({std::round(x * 10.0) / 10.0, std::round(z * 10.0) / 10.0});
    j.push_back(std::move(points));
  }
  writeJson(path, j);
}

WalkStore::WalkStore(const config::AccountConfig& acc) : hazards_(hazardsPath(acc)), trails_(trailsPath(acc)) {}

WalkStore::Stamp WalkStore::stampOf(const std::filesystem::path& p) {
  std::error_code none;
  auto t = std::filesystem::last_write_time(p, none);
  return none ? Stamp{} : t;
}

void WalkStore::load(features::Navigator& nav) {
  hazardsAt_ = stampOf(hazards_);
  trailsAt_ = stampOf(trails_);
  nav.setHazards(loadHazards(hazards_));
  nav.setTrails(loadTrails(trails_));
}

void WalkStore::sync(features::Navigator& nav, std::int64_t nowMs) {
  constexpr std::int64_t kCheckMs = 5000;
  bool hazards = nav.takeHazardsChanged(), trails = nav.takeTrailsChanged();
  if (hazards) saveHazards(hazards_, nav.hazards());
  if (trails) saveTrails(trails_, nav.trails());
  if (!hazards && !trails && nowMs - checkedMs_ < kCheckMs) return;
  checkedMs_ = nowMs;
  if (hazards || trails || stampOf(hazards_) != hazardsAt_ || stampOf(trails_) != trailsAt_) load(nav);
}

}  // namespace tcg::daemon
