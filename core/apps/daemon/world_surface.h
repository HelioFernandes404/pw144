#pragma once
// The map's obstacles for this Daemon ([world] obstacles): runs/shared/obstacles-world.bin, made
// once by `tcg world-obstacles`.
#include "config/config.h"
#include "features/air_height.h"
#include "observability/event_bus.h"

#include <filesystem>

namespace tcg::daemon {

std::filesystem::path obstaclesPath(const config::AccountConfig& acc);
// Empty when switched off or when there is no usable file (then flights know the terrain only, as
// before; world.obstacles_loaded says which).
features::GroundHeight loadObstacles(const config::AccountConfig& acc, observability::EventBus& bus);

}  // namespace tcg::daemon
