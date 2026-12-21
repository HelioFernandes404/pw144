#include "apps/daemon/hazard_store.h"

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
    if (h.seenS == 0) h.seenS = now;
    if (now - h.seenS > kHazardTtlS) continue;
    if (std::none_of(all.begin(), all.end(), [&](const game::Hazard& o) { return std::hypot(o.x - h.x, o.z - h.z) < 1; }))
      all.push_back(h);
  }
  json j = json::array();
  for (const auto& h : all) j.push_back({h.x, h.z, h.r, h.seenS});
  std::filesystem::create_directories(path.parent_path());
  auto tmp = path;
  tmp += ".tmp";
  std::ofstream(tmp) << j.dump();
  std::filesystem::rename(tmp, path);
}

}  // namespace tcg::daemon
