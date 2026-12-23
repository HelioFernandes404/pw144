#include "apps/daemon/world_surface.h"

#include "game/obstacles.h"

#include <memory>

namespace tcg::daemon {

std::filesystem::path obstaclesPath(const config::AccountConfig& acc) {
  return acc.runDir.parent_path() / "shared" / "obstacles-world.bin";
}

features::GroundHeight loadObstacles(const config::AccountConfig& acc, observability::EventBus& bus) {
  if (!acc.worldObstacles) return {};
  auto path = obstaclesPath(acc);
  auto loaded = game::ObstacleMap::load(path);
  if (!loaded) {
    bus.emit(events::WorldObstaclesLoaded{std::filesystem::exists(path) ? "corrupt" : "missing", 0});
    return {};
  }
  auto map = std::make_shared<const game::ObstacleMap>(std::move(*loaded));
  bus.emit(events::WorldObstaclesLoaded{"loaded", static_cast<std::int64_t>(map->covered())});
  return [map](float x, float z) { return map->top(x, z); };
}

}  // namespace tcg::daemon
