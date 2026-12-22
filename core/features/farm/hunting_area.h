#pragma once
// Auto Farm's Hunting Ground: where it is, the spots that trap the character, the players on it, and which ground to move to.
#include "features/farm/types.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <map>
#include <vector>

namespace tcg::features {

class HuntingArea {
 public:
  HuntingArea(const FarmConfig& config, observability::EventBus& bus, const platform::Clock& clock)
      : c_(config), bus_(bus), clock_(clock), x_(config.x), z_(config.z), radiusM_(config.radiusM) {}

  double x() const { return x_; }
  double z() const { return z_; }
  double radiusM() const { return radiusM_; }
  double distance(const platform::Vec3& p) const { return distanceTo(p, x_, z_); }
  bool contains(const platform::Vec3& p) const { return distance(p) <= radiusM_; }
  void moveTo(double x, double z);
  // A new session: the level is checked again.
  void reset() { checkedLevel_ = -1; }

  // Spots that walled the character in: the ground stays clear of them, their mobs are ignored.
  const std::vector<platform::Vec3>& traps() const { return traps_; }
  void addTrap(const platform::Vec3& p);
  bool nearTrap(const platform::Vec3& p) const;

  // Its mobs are too low now: the nearest better ground, once per level. true: moved.
  bool upgrade(const platform::Vec3& here, int level, int band);
  // The way to this one is blocked: another within `maxM` of the character. true: moved.
  bool switchNear(const platform::Vec3& here, int level, double maxM);
  bool reachableFrom(const platform::Vec3& here) const { return reachable(here, x_, z_); }

  // Reports a player who stays on the ground (crowdedMs).
  void watchCrowd(const FarmView& v);
  int playersNear() const { return playersNear_; }

 private:
  void avoidTraps();
  bool reachable(const platform::Vec3& here, double x, double z) const;
  void take(const FarmConfig::GroundCandidate& g, int level, double distanceM);

  const FarmConfig& c_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  double x_, z_, radiusM_;
  std::vector<platform::Vec3> traps_;
  int checkedLevel_ = -1;
  std::map<std::uint32_t, std::int64_t> crowdSince_;
  std::map<std::uint32_t, bool> crowdReported_;
  int playersNear_ = 0;
};

}  // namespace tcg::features
