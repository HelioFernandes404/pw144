#include "game/teleports.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>

namespace tcg::game {

namespace {
double dist(float ax, float az, float bx, float bz) { return std::hypot(ax - bx, az - bz); }

std::string slurp(const std::filesystem::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) throw std::runtime_error("cannot open " + p.string());
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}
}  // namespace

TeleportNetwork::TeleportNetwork(std::vector<Teleporter> teleporters, const std::vector<Waypoint>& waypoints)
    : teleporters_(std::move(teleporters)) {
  for (const auto& w : waypoints) waypoints_[w.id] = w;
}

const Waypoint* TeleportNetwork::waypoint(std::uint32_t id) const {
  auto it = waypoints_.find(id);
  return it == waypoints_.end() ? nullptr : &it->second;
}

std::optional<TeleportRoute> TeleportNetwork::plan(float ax, float az, float bx, float bz, const TeleportLimits& lim,
                                                   const TeleportPlanConfig& cfg) const {
  // Dijkstra over teleporters: reach one on foot, or by landing from another and walking to it.
  // A transmit costs hopCostM; each fee must be affordable on its own and the total at the end.
  const auto n = teleporters_.size();
  constexpr double inf = 1e18;
  std::vector<double> best(n, inf);
  std::vector<int> hops(n, 0), fee(n, 0);
  struct Prev {
    int from = -1;  // teleporter we transmitted from (-1: walked from the start)
    int dest = -1;  // its destination index
  };
  std::vector<Prev> prev(n);
  std::vector<bool> done(n, false);
  auto usable = [&](const Teleporter& t, const TeleportDest& d) -> const Waypoint* {
    if (d.level > lim.level || d.fee > lim.money) return nullptr;
    if (std::find(lim.activated.begin(), lim.activated.end(), d.waypoint) == lim.activated.end()) return nullptr;
    if (lim.blocked.count({t.tid, d.waypoint})) return nullptr;
    return waypoint(d.waypoint);
  };
  for (std::size_t i = 0; i < n; ++i) best[i] = dist(ax, az, teleporters_[i].x, teleporters_[i].z);
  double goalCost = dist(ax, az, bx, bz);  // walking all the way
  int goalFrom = -1, goalDest = -1;
  for (;;) {
    int u = -1;
    for (std::size_t i = 0; i < n; ++i)
      if (!done[i] && best[i] < inf && (u < 0 || best[i] < best[static_cast<std::size_t>(u)])) u = static_cast<int>(i);
    if (u < 0 || best[static_cast<std::size_t>(u)] >= goalCost) break;
    auto ui = static_cast<std::size_t>(u);
    done[ui] = true;
    if (hops[ui] >= cfg.maxHops) continue;
    const auto& t = teleporters_[ui];
    for (std::size_t k = 0; k < t.dests.size(); ++k) {
      const auto& d = t.dests[k];
      const Waypoint* w = usable(t, d);
      if (!w || fee[ui] + d.fee > lim.money) continue;
      double landed = best[ui] + cfg.hopCostM;
      if (double g = landed + dist(w->x, w->z, bx, bz); g < goalCost) {
        goalCost = g;
        goalFrom = u;
        goalDest = static_cast<int>(k);
      }
      for (std::size_t j = 0; j < n; ++j) {
        if (done[j]) continue;
        double c = landed + dist(w->x, w->z, teleporters_[j].x, teleporters_[j].z);
        if (c < best[j]) {
          best[j] = c;
          hops[j] = hops[ui] + 1;
          fee[j] = fee[ui] + d.fee;
          prev[j] = {u, static_cast<int>(k)};
        }
      }
    }
  }
  if (goalFrom < 0) return std::nullopt;
  TeleportRoute r;
  r.walkM = dist(ax, az, bx, bz);
  r.costM = goalCost;
  for (int at = goalFrom, k = goalDest; at >= 0;) {
    const auto& t = teleporters_[static_cast<std::size_t>(at)];
    const auto& d = t.dests[static_cast<std::size_t>(k)];
    const Waypoint* w = waypoint(d.waypoint);
    r.hops.insert(r.hops.begin(), {t.tid, t.x, t.z, d.index, d.waypoint, w->x, w->z, d.fee});
    r.fee += d.fee;
    const auto& p = prev[static_cast<std::size_t>(at)];
    at = p.from;
    k = p.dest;
  }
  return r;
}

std::vector<Teleporter> parseTeleporters(std::string_view text) {
  auto j = nlohmann::json::parse(text, nullptr, false);
  std::vector<Teleporter> out;
  if (!j.is_object() || !j.contains("teleporters")) return out;
  for (const auto& t : j["teleporters"]) {
    if (!t.contains("transmit") || !t["transmit"].is_object() || !t.contains("positions") || t["positions"].empty()) continue;
    const auto& p = t["positions"][0];
    if (p.value("map", "") != "world") continue;
    Teleporter r{t.value("tid", 0U), p.value("x", 0.0F), p.value("z", 0.0F), {}};
    int i = 0;
    for (const auto& d : t["transmit"].value("destinations", nlohmann::json::array())) {
      r.dests.push_back({d.value("waypoint", 0U), d.value("fee", 0), d.value("level", 0), i});
      ++i;
    }
    if (r.tid && !r.dests.empty()) out.push_back(std::move(r));
  }
  return out;
}

std::vector<Waypoint> parseWorldTargets(std::string_view b) {
  std::string text;  // UTF-16LE to ASCII: only digits, quotes and separators matter here
  std::size_t start =
      b.size() >= 2 && static_cast<unsigned char>(b[0]) == 0xff && static_cast<unsigned char>(b[1]) == 0xfe ? 2 : 0;
  for (std::size_t i = start; i + 1 < b.size(); i += 2) {
    auto c = static_cast<unsigned>(static_cast<unsigned char>(b[i])) |
             (static_cast<unsigned>(static_cast<unsigned char>(b[i + 1])) << 8);
    text.push_back(c < 128 ? static_cast<char>(c) : '?');
  }
  std::vector<Waypoint> out;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    // id "name" world "x,y,z" domain
    auto q1 = line.find('"'), q2 = q1 == std::string::npos ? q1 : line.find('"', q1 + 1);
    auto q3 = q2 == std::string::npos ? q2 : line.find('"', q2 + 1), q4 = q3 == std::string::npos ? q3 : line.find('"', q3 + 1);
    if (q4 == std::string::npos) continue;
    try {
      auto id = std::stoul(line.substr(0, q1));
      auto world = std::stoi(line.substr(q2 + 1, q3 - q2 - 1));
      std::istringstream xyz(line.substr(q3 + 1, q4 - q3 - 1));
      Waypoint w{static_cast<std::uint32_t>(id), 0, 0, 0};
      char c1 = 0, c2 = 0;
      if (world != 1 || !(xyz >> w.x >> c1 >> w.y >> c2 >> w.z)) continue;
      out.push_back(w);
    } catch (const std::exception&) {
      continue;
    }
  }
  return out;
}

TeleportNetwork loadTeleportNetwork(const std::filesystem::path& teleportersJson, const std::filesystem::path& worldTargets) {
  return {parseTeleporters(slurp(teleportersJson)), parseWorldTargets(slurp(worldTargets))};
}

}  // namespace tcg::game
