#include "apps/daemon/gather_activity.h"

#include "apps/daemon/hazard_store.h"
#include "features/air_path.h"
#include "game/map_mines.h"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace tcg::daemon {

using nlohmann::json;
namespace ev = tcg::events;

namespace {

constexpr float kWaterLevel = 216;  // sea surface; the terrain goes on under it (per map later)

features::NavConfig routeNavConfig(const config::AccountConfig& acc) {
  features::NavConfig c;
  c.allowFly = true;
  if (acc.route.flyMinM > 0) {  // Route by air: up, straight, down to each Mine
    c.flyMinWalkM = acc.route.flyMinM;
    c.flight.altitudeM = acc.route.flyAltitudeM;
    // Low over the terrain a tree or a building can be in the way: climb over it soon.
    if (acc.route.flyClearanceM > 0) {
      c.flight.progressMs = 5000;
      // Stuck on the ground among monsters (both deaths of 2026-12-22 began so): try another way soon.
      c.flight.climbStallMs = 2500;
      c.flight.climbClears = 4;
    }
  }
  return c;
}

}  // namespace

GatherActivity::GatherActivity(const Services& s)
    : s_(s),
      terrain_(s.acc.original / "maps" / "world"),
      nav_(routeNavConfig(s.acc), s.exec, s.bus, s.clock),
      gathering_(s.acc.route, s.exec, s.bus, s.clock),
      wanted_(s.autoStart),
      lastGatherMs_(s.clock.monoMs()) {
  nav_.setHazards(loadHazards(hazardsPath(s.acc)));
  if (s.acc.route.flyMinM > 0) gathering_.setNavigator(&nav_);
  gathering_.setGround([this](float x, float z) {
    auto h = terrain_.height(x, z);
    return h ? std::optional(std::max(*h, kWaterLevel)) : std::nullopt;
  });
  // Map Mine list: rect of the Route Area (or waypoints) plus a margin.
  const auto& r = s.acc.route;
  double x0 = 1e9, z0 = 1e9, x1 = -1e9, z1 = -1e9;
  auto grow = [&](double x, double z) { x0 = std::min(x0, x), z0 = std::min(z0, z), x1 = std::max(x1, x), z1 = std::max(z1, z); };
  for (auto& p : r.area) grow(p.x, p.z);
  for (auto& w : r.waypoints) grow(w.x - r.radiusM, w.z - r.radiusM), grow(w.x + r.radiusM, w.z + r.radiusM);
  mapRect_ = {int(std::floor(x0)) - 50, int(std::floor(z0)) - 50, int(std::ceil(x1)) + 50, int(std::ceil(z1)) + 50};

  s.bus.addHook([this](std::string_view name, const json& f) {
    if (name == ev::GatheringGathered::kName) {
      failStreak_ = 0;
      lastGatherMs_ = s_.clock.monoMs();
    } else if (name == ev::GatheringFailed::kName && f.value("failures", 0) > 0) {
      if (++failStreak_ >= 5) {
        s_.incidents.record("repeated_failures", f.value("reason", ""));
        failStreak_ = 0;
      }
    }
  });
}

std::optional<std::vector<features::MapCandidate>> GatherActivity::mapList(const World& w) {
  const auto* host = w.host();
  if (!host) return std::nullopt;
  auto now = s_.clock.monoMs();
  if (w.exec && now - lastMapRequestMs_ >= s_.acc.route.mapRefreshMs) {
    lastMapRequestMs_ = now;
    auto r = game::mapRequestRect(mapRect_, host->position.x, host->position.z);
    if (s_.exec.requestMapMines(r[0], r[1], r[2], r[3])) lastMapSentOkMs_ = now;
  }
  auto mm = game::readMapMines(*w.memory, host->world);
  if (!mm || !mm->valid || mm->worldId != mm->currentWorld) return std::nullopt;
  // Fresh = we keep asking for it, or the world map was open recently (Lua Bridge).
  auto nowClient = static_cast<std::int32_t>(now);
  bool fresh = now - lastMapSentOkMs_ <= 2 * s_.acc.route.mapRefreshMs + 30'000 ||
               static_cast<std::int32_t>(nowClient - mm->lastFrameMs) <= 120'000;
  if (!fresh) return std::nullopt;
  std::vector<features::MapCandidate> list;
  list.reserve(mm->mines.size());
  for (auto& e : mm->mines) {
    const auto* info = game::findMine(e.tid);
    if (!info) continue;
    std::int64_t rem = e.deadlineMs == 0 ? 0 : static_cast<std::int32_t>(e.deadlineMs - nowClient);
    list.push_back({e.x, e.z, e.tid, info, rem});
  }
  return list;
}

void GatherActivity::tick(const World& w, const TickState& t) {
  features::WorldView view = w.view;
  view.mapList = mapList(w);
  mapCount_ = view.mapList ? std::optional<long>(static_cast<long>(view.mapList->size())) : std::nullopt;
  if (wanted_ && t.ready && gathering_.phase() == features::GatheringEngine::Phase::Stopped) gathering_.start();
  bool blocked = !t.ready || t.challengeActive || (t.host && t.host->blocksRoute());
  gathering_.setPaused(blocked);
  bool dead = t.host && t.host->dead();
  if (dead && !wasDead_ && w.host()) gathering_.died(w.host()->position);
  wasDead_ = dead;
  gathering_.tick(view);
  if (blocked || gathering_.phase() == features::GatheringEngine::Phase::Stopped)
    lastGatherMs_ = s_.clock.monoMs();
  else if (s_.clock.monoMs() - lastGatherMs_ > s_.acc.noGatheringIncidentMs) {
    auto detail = "no Gathering for " + std::to_string(s_.acc.noGatheringIncidentMs / 1000) + " s";
    w.memoryOk ? s_.incidents.record("no_gathering", detail) : s_.incidents.recordWithoutDump("no_gathering", detail);
    lastGatherMs_ = s_.clock.monoMs();
  }
}

std::optional<json> GatherActivity::handle(const Command& c, const World&) {
  if (c.type == "route.start" || c.type == "route.stop") {
    wanted_ = c.type == "route.start" && !s_.observe;
    if (!wanted_) gathering_.stop();
    return json{{"type", "ok"}};
  }
  if (c.type != "route.layers") return std::nullopt;
  // Trails and avoid zones drawn on the Route UI (already saved to the profile by it).
  const auto& req = c.req;
  features::AirLayers air;
  auto lines = [&](const char* key, std::size_t minimum, auto& out) {
    if (!req.contains(key) || !req[key].is_array()) return true;
    for (auto& line : req[key]) {
      if (!line.is_array() || line.size() < minimum) return false;
      auto& line_out = out.emplace_back();
      for (auto& p : line) {
        if (!p.is_array() || p.size() < 2 || p.size() > 3) return false;
        for (auto& v : p)
          if (!v.is_number()) return false;
        if constexpr (std::is_same_v<std::decay_t<decltype(line_out[0])>, features::AirPoint>)
          line_out.push_back({p[0].get<double>(), p[1].get<double>(), p.size() == 3 ? p[2].get<double>() : 0.0});
        else
          line_out.push_back({p[0].get<double>(), p[1].get<double>()});
      }
    }
    return true;
  };
  if (!lines("trails", 2, air.trails) || !lines("avoid", 3, air.avoid))
    return json{{"type", "error"}, {"error", "trails/avoid: lists of [x, z] points"}};
  gathering_.setAirLayers(std::move(air));
  if (req.contains("waypoints") && req["waypoints"].is_array() && req["waypoints"].size() >= 2) {
    std::vector<platform::Vec3> wps;
    for (auto& p : req["waypoints"])
      if (p.is_array() && p.size() == 2 && p[0].is_number() && p[1].is_number())
        wps.push_back({p[0].get<float>(), 0.0f, p[1].get<float>()});
    if (wps.size() >= 2) gathering_.setWaypoints(std::move(wps));
  }
  return json{{"type", "ok"}};
}

void GatherActivity::describe(json& j) const {
  j["gathering"] = gathering_.status();
  j["map_mines"] = mapCount_ ? json(*mapCount_) : json(-1);
  j["nav"] = navStatus(nav_);
}

}  // namespace tcg::daemon
