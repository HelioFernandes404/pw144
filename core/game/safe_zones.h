#pragma once
// The safe zones of a map: maps/<map>/region.clt, UTF-16 text ([region]: name, "type points", then one x y z per
// point). Type 1 is safe; the file was read with the character standing in two of them (re/notes/players.md).
#include <filesystem>
#include <string_view>
#include <vector>

namespace tcg::game {

struct SafeZone {
  double x = 0, z = 0;  // its middle, always inside
};

std::vector<SafeZone> parseSafeZones(std::string_view utf16);
std::vector<SafeZone> loadSafeZones(const std::filesystem::path& mapDir);  // empty when unreadable

}  // namespace tcg::game
