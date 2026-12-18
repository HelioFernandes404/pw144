#include "game/movemap.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <regex>

namespace tcg::game {

namespace {
template <class T>
T rd(std::span<const std::byte> d, std::size_t off) {
  T v{};
  std::memcpy(&v, d.data() + off, sizeof v);
  return v;
}
}  // namespace

bool MoveRegion::contains(float x, float z) const {
  return x >= x0 && x < x0 + static_cast<float>(width) && z <= zTop && z > zTop - static_cast<float>(height);
}

std::uint32_t MoveRegion::islandAt(float x, float z, int snapM) const {
  int c = static_cast<int>(std::floor(x - x0)), r = static_cast<int>(std::floor(zTop - z));
  std::uint32_t best = 0;
  int bestD = snapM * snapM + 1;
  for (int dr = -snapM; dr <= snapM; ++dr)
    for (int dc = -snapM; dc <= snapM; ++dc) {
      int rr = r + dr, cc = c + dc, d = dr * dr + dc * dc;
      if (rr < 0 || cc < 0 || rr >= height || cc >= width || d >= bestD) continue;
      if (auto id = island[static_cast<std::size_t>(rr) * static_cast<std::size_t>(width) + static_cast<std::size_t>(cc)]) {
        best = id;
        bestD = d;
      }
    }
  return best;
}

std::optional<MoveRegion> parseMoveRegion(std::span<const std::byte> d, float x0, float zTop) {
  if (d.size() < 28 || rd<std::uint32_t>(d, 0) != 1) return std::nullopt;
  auto rowBytes = rd<std::uint32_t>(d, 8), rows = rd<std::uint32_t>(d, 12), width = rd<std::uint32_t>(d, 16);
  if (rowBytes * 8 < width || rows == 0 || width == 0 || d.size() < 28 + std::size_t{rowBytes} * rows) return std::nullopt;
  MoveRegion m;
  m.x0 = x0;
  m.zTop = zTop;
  m.width = static_cast<int>(width);
  m.height = static_cast<int>(rows);
  std::size_t w = width, n = w * rows;
  m.island.assign(n, 0);
  std::vector<std::uint8_t> walk(n);
  for (std::size_t r = 0; r < rows; ++r)
    for (std::size_t c = 0; c < w; ++c)
      walk[r * w + c] = (std::to_integer<unsigned>(d[28 + r * rowBytes + c / 8]) >> (c % 8)) & 1;
  std::uint32_t next = 0;
  std::vector<std::size_t> stack;
  for (std::size_t s = 0; s < n; ++s) {
    if (!walk[s] || m.island[s]) continue;
    m.island[s] = ++next;
    stack.push_back(s);
    while (!stack.empty()) {
      auto p = stack.back();
      stack.pop_back();
      std::size_t r = p / w, c = p % w;
      auto visit = [&](std::size_t q) {
        if (walk[q] && !m.island[q]) {
          m.island[q] = next;
          stack.push_back(q);
        }
      };
      if (r > 0) visit(p - w);
      if (r + 1 < rows) visit(p + w);
      if (c > 0) visit(p - 1);
      if (c + 1 < w) visit(p + 1);
    }
  }
  return m;
}

MoveMap::MoveMap(std::filesystem::path dir) {
  static const std::regex name(R"(r(\d+)_(\d+)-c(\d+)_(\d+)-l0\.prmap)", std::regex::icase);
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
    std::smatch m;
    auto fn = e.path().filename().string();
    if (!std::regex_match(fn, m, name)) continue;
    int r0 = std::stoi(m[1]), r1 = std::stoi(m[2]), c0 = std::stoi(m[3]), c1 = std::stoi(m[4]);
    files_.push_back({e.path(), static_cast<float>(c0 * 1024 - 4096), static_cast<float>(5632 - r0 * 1024),
                      static_cast<float>((c1 - c0 + 1) * 1024), static_cast<float>((r1 - r0 + 1) * 1024)});
  }
}

const MoveRegion* MoveMap::region(float x, float z) {
  for (std::size_t i = 0; i < files_.size(); ++i) {
    const auto& f = files_[i];
    if (x < f.x0 || x >= f.x0 + f.width || z > f.zTop || z <= f.zTop - f.height) continue;
    if (auto it = loaded_.find(i); it != loaded_.end()) return it->second.get();
    std::ifstream in(f.path, std::ios::binary);
    std::vector<char> buf((std::istreambuf_iterator<char>(in)), {});
    auto parsed = parseMoveRegion(std::as_bytes(std::span(buf)), f.x0, f.zTop);
    if (!parsed) return nullptr;
    loaded_.clear();  // keep one region in memory (the largest is ~40 MB labelled)
    return loaded_.emplace(i, std::make_unique<MoveRegion>(std::move(*parsed))).first->second.get();
  }
  return nullptr;
}

std::optional<bool> MoveMap::connected(float ax, float az, float bx, float bz) {
  const auto* ra = region(ax, az);
  if (!ra) return std::nullopt;
  if (!ra->contains(bx, bz)) return false;  // another region file: another landmass
  auto ia = ra->islandAt(ax, az);
  if (!ia) return std::nullopt;  // the character is somewhere the map does not cover well
  return ia == ra->islandAt(bx, bz);
}

}  // namespace tcg::game
