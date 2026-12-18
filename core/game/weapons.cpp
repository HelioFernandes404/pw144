#include "game/weapons.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>

namespace tcg::game {

namespace {
template <typename T>
T at(std::span<const std::byte> b, std::size_t off) {
  T v{};
  std::memcpy(&v, b.data() + off, sizeof v);
  return v;
}
}  // namespace

std::vector<WeaponRequirement> parseDaggers(std::span<const std::byte> b) {
  namespace w = weapon_essence;
  std::vector<WeaponRequirement> out;
  std::set<std::uint32_t> seen;
  if (b.size() < w::require_level + 4) return out;
  for (std::size_t o = 0; o + w::require_level + 4 <= b.size(); ++o) {
    if (at<std::uint32_t>(b, o + w::major) != w::dagger_major || at<std::uint32_t>(b, o + w::sub) != w::dagger_sub) continue;
    WeaponRequirement r{at<std::uint32_t>(b, o + w::id), at<std::int32_t>(b, o + w::require_level),
                        at<std::int32_t>(b, o + w::require_strength), at<std::int32_t>(b, o + w::require_agility),
                        at<std::uint32_t>(b, o + w::class_mask)};
    if (r.id == 0 || r.level < 0 || r.level > 200 || r.strength < 0 || r.strength > 1000 || r.agility < 0 || r.agility > 1000 ||
        !seen.insert(r.id).second)
      continue;
    out.push_back(r);
  }
  return out;
}

std::vector<WeaponRequirement> loadDaggers(const std::filesystem::path& install) {
  std::ifstream f(install / "data" / "elements.data", std::ios::binary);
  if (!f) throw std::runtime_error("cannot open data/elements.data");
  std::vector<char> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return parseDaggers(std::as_bytes(std::span(raw)));
}

int strengthTarget(const std::vector<WeaponRequirement>& weapons, int level, std::uint32_t classMask) {
  int t = 0;
  for (const auto& w : weapons)
    if ((w.classMask & classMask) && w.level <= level) t = std::max(t, w.strength);
  return t;
}

PointSplit fullDexSplit(int unspent, int strength, int strTarget) {
  if (unspent <= 0) return {};
  int s = std::clamp(strTarget - strength, 0, unspent);
  return {s, unspent - s};
}

}  // namespace tcg::game
