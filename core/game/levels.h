#pragma once
// Exp needed to leave each level: "Curva de Evolução do Jogador" in data/elements.data
// (re/symbols.toml files.level_exp).
#include <cstddef>
#include <filesystem>
#include <span>
#include <vector>

namespace tcg::game {

// [0] = level 1. Empty when the data does not look like the table (another Client build).
std::vector<int> parseLevelExp(std::span<const std::byte> elementsData);
std::vector<int> loadLevelExp(const std::filesystem::path& install);
// Exp to leave `level`; 0 when unknown.
inline int expToLeave(const std::vector<int>& table, int level) {
  return level >= 1 && static_cast<std::size_t>(level) <= table.size() ? table[static_cast<std::size_t>(level) - 1] : 0;
}

}  // namespace tcg::game
