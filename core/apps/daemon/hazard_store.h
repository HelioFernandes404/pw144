#pragma once
// Hazards the Navigator learned, shared by every Account in runs/shared/hazards-world.json.
#include "config/config.h"
#include "game/movemap.h"

#include <filesystem>
#include <vector>

namespace tcg::daemon {

std::filesystem::path hazardsPath(const config::AccountConfig& acc);
// Hazards seen in the last day (a false one must not block a street for every Account forever).
std::vector<game::Hazard> loadHazards(const std::filesystem::path& path);
// Merges ours into the shared file (other Accounts write it too).
void saveHazards(const std::filesystem::path& path, const std::vector<game::Hazard>& ours);

}  // namespace tcg::daemon
