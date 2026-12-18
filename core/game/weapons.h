#pragma once
// Weapon requirements shipped with the Client (re/notes/weapon-requirements.md):
// data/elements.data, WEAPON_ESSENCE records (dagger list: major 23749, sub 25719, stride 0x590).
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace tcg::game {

struct WeaponRequirement {
  std::uint32_t id = 0;
  int level = 0, strength = 0, agility = 0;
  std::uint32_t classMask = 0;
};

namespace weapon_essence {
inline constexpr std::uint32_t dagger_major = 23749, dagger_sub = 25719;
inline constexpr std::uint32_t mercenary_mask = 32;
inline constexpr std::size_t id = 0x0, major = 0x4, sub = 0x8, require_strength = 0x250, require_agility = 0x254,
                             class_mask = 0x260, require_level = 0x264;
}  // namespace weapon_essence

// Every dagger record of an elements.data image (scan by major/sub type, plausibility checked).
std::vector<WeaponRequirement> parseDaggers(std::span<const std::byte> elementsData);
std::vector<WeaponRequirement> loadDaggers(const std::filesystem::path& install);

// Highest STR any weapon of the class needs up to this level (Full DEX: no STR beyond it).
int strengthTarget(const std::vector<WeaponRequirement>& weapons, int level, std::uint32_t classMask);

struct PointSplit {
  int strength = 0, agility = 0;
};
// Full DEX: unspent points go to STR only up to strTarget, the rest to DEX (agility).
PointSplit fullDexSplit(int unspent, int strength, int strTarget);

}  // namespace tcg::game
