#pragma once
// Mob data shipped with the Client (re/notes/mob-data.md):
//  - templates: data/elements.data, MONSTER_ESSENCE list (stride 0x680)
//  - spawn points: configs.pck → configs\coord_data.txt (tid map x y z, world metres)
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace tcg::game {

struct MonsterTemplate {
  std::uint32_t tid = 0;
  std::string name;  // UTF-8
  int level = 0, hp = 0, exp = 0, spirit = 0;
  int damageMin = 0, damageMax = 0;
  bool aggressive = false;
  std::string element;    // e.g. "R-Água V-Terra"
  int strategy = 0;       // 0 melee, 1 ranged physical, 2 caster, 3 melee (4.6 m), 4 sentinel, 5 runs, 6 stake, 7 tower
  float attackRange = 0;  // metres
};

struct SpawnPoint {
  std::uint32_t tid = 0;
  std::string map;  // "world" or an instance dir "aNN"
  float x = 0, y = 0, z = 0;
};

namespace monster_essence {
inline constexpr std::size_t stride = 0x680;
inline constexpr std::size_t known_count_offset = 0x8af15e;  // elements.data MD5 8caf00d0…
inline constexpr std::size_t id = 0x0, name = 0x8, element_text = 0x68, size = 0x210, level = 0x220, life = 0x22c, exp = 0x24c,
                             spirit = 0x250, damage_min = 0x26c, damage_max = 0x270, aggressive = 0x2b8, strategy = 0x218,
                             attack_range = 0x29c;
}  // namespace monster_essence

// The MONSTER_ESSENCE list of an elements.data image: at the known offset when it validates,
// otherwise located by scanning for a count followed by plausible records. Empty if not found.
std::vector<MonsterTemplate> parseMonsterEssence(std::span<const std::byte> elementsData);

// coord_data.txt (already decoded to UTF-8 or raw GBK: only ASCII columns are used).
std::vector<SpawnPoint> parseCoordData(std::string_view text);

struct MobData {
  std::vector<MonsterTemplate> monsters;
  std::vector<SpawnPoint> spawns;
};
// Reads both from an install (read-only): data/elements.data and configs.pck.
MobData loadMobData(const std::filesystem::path& install);

// NPC names by tid: NPC_ESSENCE of data/elements.data (re/symbols.toml files.npc_essence).
std::unordered_map<std::uint32_t, std::string> loadNpcNames(const std::filesystem::path& install);

// Boss / elite by HP against the median HP of every monster of the same level (no flag in
// MONSTER_ESSENCE, re/notes/quests.md): >= 10x boss, >= 2x elite.
enum class MonsterRank { Normal, Elite, Boss };
std::unordered_map<std::uint32_t, MonsterRank> rankMonsters(const std::vector<MonsterTemplate>& monsters);

std::string utf16leToUtf8(std::span<const std::byte> s);

}  // namespace tcg::game
