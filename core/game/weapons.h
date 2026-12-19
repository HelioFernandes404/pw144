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

// ARMOR_ESSENCE (re/notes/weapon-requirements.md, "Arcane armor"): chest/legs/feet/wrist,
// arcane subtypes. Their STR is what a Feiticeira needs (her weapons need the same or less).
namespace armor_essence {
inline constexpr std::uint32_t chest = 125, legs = 150, feet = 216, wrist = 346;
inline constexpr std::uint32_t arcane_chest = 153, arcane_legs = 202, arcane_feet = 219, arcane_wrist = 356;
inline constexpr std::uint32_t venomancer_mask = 8;
inline constexpr int max_grade = 16;  // grade 17 records are placeholders
inline constexpr std::size_t id = 0x0, major = 0x4, sub = 0x8, grade = 0x170, require_strength = 0x174, require_agility = 0x178,
                             class_mask = 0x184, require_level = 0x188;
}  // namespace armor_essence

// Every dagger record of an elements.data image (scan by major/sub type, plausibility checked).
std::vector<WeaponRequirement> parseDaggers(std::span<const std::byte> elementsData);
std::vector<WeaponRequirement> loadDaggers(const std::filesystem::path& install);

// Every arcane armor record (chest, legs, feet, wrist) of an elements.data image.
std::vector<WeaponRequirement> parseArcaneArmor(std::span<const std::byte> elementsData);
std::vector<WeaponRequirement> loadArcaneArmor(const std::filesystem::path& install);

// Highest STR any weapon of the class needs up to this level (Full DEX: no STR beyond it).
int strengthTarget(const std::vector<WeaponRequirement>& weapons, int level, std::uint32_t classMask);

struct PointSplit {
  int strength = 0, agility = 0, intelligence = 0;
};
// Full DEX: unspent points go to STR only up to strTarget, the rest to DEX (agility).
PointSplit fullDexSplit(int unspent, int strength, int strTarget);
// Mage: unspent points go to STR only up to strTarget, the rest to INT.
PointSplit mageSplit(int unspent, int strength, int strTarget);

}  // namespace tcg::game
