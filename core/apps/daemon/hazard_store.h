#pragma once
// What the Navigator learned by walking, shared by every Account: hazards in runs/shared/hazards-world.json,
// trails in runs/shared/trails-world.json.
#include "config/config.h"
#include "features/navigator.h"
#include "game/movemap.h"

#include <filesystem>
#include <vector>

namespace tcg::daemon {

std::filesystem::path hazardsPath(const config::AccountConfig& acc);
// Hazards seen in the last day (a false one must not block a street for every Account forever).
std::vector<game::Hazard> loadHazards(const std::filesystem::path& path);
// Merges ours into the shared file (other Accounts write it too). One of ours with seenS 0 (changed since the
// last save) replaces the circles it grew over; with r 0 it is taken out.
void saveHazards(const std::filesystem::path& path, const std::vector<game::Hazard>& ours);

std::filesystem::path trailsPath(const config::AccountConfig& acc);
features::TrailBook loadTrails(const std::filesystem::path& path);
void saveTrails(const std::filesystem::path& path, const features::TrailBook& ours);

// Keeps one Navigator and the shared files in step: saves what it learned, reads what the others did.
class WalkStore {
 public:
  explicit WalkStore(const config::AccountConfig& acc);
  void load(features::Navigator& nav);
  void sync(features::Navigator& nav, std::int64_t nowMs);

 private:
  using Stamp = std::filesystem::file_time_type;
  static Stamp stampOf(const std::filesystem::path& p);
  std::filesystem::path hazards_, trails_;
  Stamp hazardsAt_{}, trailsAt_{};
  std::int64_t checkedMs_ = 0;
};

}  // namespace tcg::daemon
