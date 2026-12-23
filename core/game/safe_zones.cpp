#include "game/safe_zones.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <utility>

namespace tcg::game {

namespace {
using Polygon = std::vector<std::pair<double, double>>;

bool inside(const Polygon& p, double x, double z) {
  bool in = false;
  for (std::size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) {
    auto [ax, az] = p[i];
    auto [bx, bz] = p[j];
    if ((az > z) != (bz > z) && x < (bx - ax) * (z - az) / (bz - az) + ax) in = !in;
  }
  return in;
}
}  // namespace

std::vector<SafeZone> parseSafeZones(std::string_view utf16) {
  std::string text;  // only the numbers matter: other characters become '?'
  for (std::size_t i = 0; i + 1 < utf16.size(); i += 2)
    text += utf16[i + 1] == 0 && utf16[i] != ',' ? utf16[i] : utf16[i + 1] == 0 ? ' ' : '?';
  std::istringstream lines(text);
  std::vector<SafeZone> out;
  std::string line;
  while (std::getline(lines, line)) {
    if (!line.starts_with("[region]")) continue;
    int type = 0, count = 0;
    std::getline(lines, line);  // the name
    if (!std::getline(lines, line) || !(std::istringstream(line) >> type >> count) || count < 3 || count > 10'000) continue;
    Polygon p;
    double x = 0, y = 0, z = 0, sx = 0, sz = 0;
    for (int i = 0; i < count && std::getline(lines, line) && std::istringstream(line) >> x >> y >> z; ++i) {
      p.emplace_back(x, z);
      sx += x / count;
      sz += z / count;
    }
    if (type == 1 && std::cmp_equal(p.size(), count) && inside(p, sx, sz)) out.push_back({sx, sz});
  }
  return out;
}

std::vector<SafeZone> loadSafeZones(const std::filesystem::path& mapDir) {
  std::ifstream in(mapDir / "region.clt", std::ios::binary);
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return parseSafeZones(bytes);
}

}  // namespace tcg::game
