#include "apps/daemon/trip_planner.h"

#include <algorithm>
#include <cmath>

namespace tcg::daemon {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

bool TripRequest::same(const TripRequest& o) const {
  return ax == o.ax && az == o.az && bx == o.bx && bz == o.bz &&
         std::equal(avoid.begin(), avoid.end(), o.avoid.begin(), o.avoid.end(),
                    [](const auto& p, const auto& q) { return p.x == q.x && p.z == q.z && p.r == q.r; });
}

BackgroundSearch::BackgroundSearch(Fn search, std::int64_t maxMs)
    : search_(std::move(search)), maxMs_(maxMs), thread_([this] { loop(); }) {}

BackgroundSearch::~BackgroundSearch() {
  {
    std::lock_guard lock(mu_);
    quit_ = true;
    drop_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

std::optional<Legs> BackgroundSearch::ask(const TripRequest& r, std::int64_t waitMs) {
  std::unique_lock lock(mu_);
  if (!wanted_ || !wanted_->same(r)) {
    wanted_ = r;
    done_ = false;
    drop_ = true;
    wake_.notify_all();
    ready_.wait_for(lock, milliseconds(waitMs), [&] { return done_; });
  }
  return done_ ? std::optional(found_) : std::nullopt;
}

void BackgroundSearch::loop() {
  std::unique_lock lock(mu_);
  for (;;) {
    wake_.wait(lock, [&] { return quit_ || (wanted_ && !done_); });
    if (quit_ || !wanted_) return;
    auto request = *wanted_;
    drop_ = false;
    lock.unlock();
    auto until = Clock::now() + milliseconds(maxMs_);
    auto legs = search_(request, [&] { return drop_ || Clock::now() >= until; });
    lock.lock();
    if (drop_) continue;
    found_ = std::move(legs);
    done_ = true;
    ready_.notify_all();
  }
}

TripPlanner::TripPlanner(const std::filesystem::path& world, std::shared_ptr<game::MoveMap> moves, TripLimits limits, Solid solid)
    : limits_(limits),
      solid_(std::move(solid)),
      moves_(std::move(moves)),
      trips_([this, maps = std::make_shared<Maps>(world)](const auto& r, const auto& stop) { return search(*maps, r, stop); },
             limits.planMs),
      islands_([this, maps = std::make_shared<Maps>(world)](const auto& r, const auto& stop) { return search(*maps, r, stop); },
               limits.crossingMs) {}

std::vector<TripPlanner::Crossing> TripPlanner::crossings() {
  std::lock_guard lock(mu_);
  return crossings_;
}

Legs TripPlanner::search(Maps& maps, const TripRequest& r, const std::function<bool()>& stop) {
  auto& [moves, terrain] = maps;
  Legs legs;
  game::TerrainRouteOptions opt;
  opt.waterLevel = kWaterLevel;
  opt.walkable = [&moves](float x, float z) { return moves.land(x, z); };
  opt.stop = stop;
  if (solid_)
    opt.solid = [&](float x, float z) {
      auto ground = terrain.height(x, z);
      return ground && solid_(x, z, *ground);
    };
  auto over = [&](float tx, float tz) {
    for (const auto& l : terrain.route(r.ax, r.az, tx, tz, opt, r.avoid)) legs.push_back({l.x, l.z, l.swim});
  };
  // Terrain first: the movemap alone climbs slopes the character slides on.
  over(r.bx, r.bz);
  if (legs.empty() && moves.connected(r.ax, r.az, r.bx, r.bz).value_or(false))
    for (auto [x, z] : moves.route(r.ax, r.az, r.bx, r.bz, r.avoid, stop)) legs.push_back({x, z, false});
  auto wide = [&](float tx, float tz) {
    for (float margin : {150.0F, 800.0F}) {  // a detour along the coast needs the wide search
      opt.marginM = margin;
      if (legs.empty() && !stop()) over(tx, tz);
    }
  };
  if (legs.empty()) wide(r.bx, r.bz);
  for (const auto& c : crossings()) {
    if (!legs.empty() || stop()) break;
    if (!c.ok || !moves.connected(c.bx, c.bz, r.bx, r.bz).value_or(false)) continue;
    auto rest = moves.route(c.bx, c.bz, r.bx, r.bz, r.avoid, stop);
    if (rest.empty()) continue;
    wide(c.bx, c.bz);
    if (!legs.empty())
      for (auto [x, z] : rest) legs.push_back({x, z, false});
  }
  return legs;
}

bool TripPlanner::crossable(const features::QuestPoint& a, const features::QuestPoint& b) {
  if (asked_)
    if (auto legs = islands_.ask(*asked_, 0)) {
      std::lock_guard lock(mu_);
      crossings_.push_back({asked_->ax, asked_->az, asked_->bx, asked_->bz, !legs->empty()});
      asked_.reset();
    }
  for (const auto& c : crossings()) {
    if (std::hypot(a.x - c.ax, a.z - c.az) > 30 && !moves_->connected(a.x, a.z, c.ax, c.az).value_or(false)) continue;
    if (c.ok ? moves_->connected(b.x, b.z, c.bx, c.bz).value_or(false) : std::hypot(b.x - c.bx, b.z - c.bz) < 100) return c.ok;
  }
  unknownAt_ = Clock::now();
  if (!asked_) {
    asked_ = TripRequest{a.x, a.z, b.x, b.z, {}};
    islands_.ask(*asked_, 0);
  }
  return false;
}

// Whoever needs an answer asks every tick; a question nobody repeats is over.
bool TripPlanner::deciding() const { return unknownAt_ && Clock::now() - *unknownAt_ < milliseconds(2000); }

}  // namespace tcg::daemon
