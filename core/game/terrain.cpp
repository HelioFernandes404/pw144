#include "game/terrain.h"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <queue>

namespace tcg::game {

namespace {
constexpr std::uint32_t kMagic = 0x54424b42;  // bytes "BKBT"
constexpr int kBlocks = 256, kVerts = 33, kHeader = 36;
constexpr float kSub = 1024, kBlock = 64, kCell = 2;

template <class T>
T at(std::span<const std::byte> s, std::size_t o) {
  T v{};
  std::memcpy(&v, s.data() + o, sizeof v);
  return v;
}
}  // namespace

std::optional<std::vector<float>> parseTerrainBlock(std::span<const std::byte> file, int block) {
  if (file.size() < 16 + 4 * kBlocks || at<std::uint32_t>(file, 0) != kMagic || block < 0 || block >= kBlocks)
    return std::nullopt;
  auto n = at<std::uint32_t>(file, 8);
  if (n != kBlocks) return std::nullopt;
  auto o = at<std::uint32_t>(file, 16 + 4 * static_cast<std::size_t>(block));
  if (o + kHeader > file.size()) return std::nullopt;
  auto len = at<std::uint32_t>(file, o + 16);
  if (o + kHeader + len > file.size()) return std::nullopt;
  std::vector<float> h(kVerts * kVerts);
  uLongf out = h.size() * sizeof(float);
  if (::uncompress(reinterpret_cast<Bytef*>(h.data()), &out, reinterpret_cast<const Bytef*>(file.data() + o + kHeader), len) !=
          Z_OK ||
      out != h.size() * sizeof(float))
    return std::nullopt;
  return h;
}

Terrain::Terrain(std::filesystem::path dir, std::string prefix, TerrainLayout layout)
    : dir_(std::move(dir)), prefix_(std::move(prefix)), l_(layout) {}

const std::vector<float>* Terrain::block(int sub, int b) {
  auto key = std::make_pair(sub, b);
  if (auto it = blocks_.find(key); it != blocks_.end()) return it->second.empty() ? nullptr : &it->second;
  auto f = files_.find(sub);
  if (f == files_.end()) {
    std::vector<std::byte> buf;
    auto path = dir_ / (prefix_ + "_" + std::to_string(sub) + ".t2bk");
    if (std::ifstream in(path, std::ios::binary); in) {
      buf.resize(std::filesystem::file_size(path));
      in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    }
    f = files_.emplace(sub, std::move(buf)).first;
  }
  auto h = parseTerrainBlock(f->second, b);
  auto& slot = blocks_[key];
  if (h) slot = std::move(*h);
  return slot.empty() ? nullptr : &slot;
}

std::optional<float> Terrain::height(float x, float z) {
  float sx = x - l_.west, sz = l_.north - z;
  if (sx < 0 || sz < 0) return std::nullopt;
  int sc = static_cast<int>(sx / kSub), sr = static_cast<int>(sz / kSub);
  if (sc >= l_.cols || sr >= l_.rows) return std::nullopt;
  float lx = sx - static_cast<float>(sc) * kSub, lz = sz - static_cast<float>(sr) * kSub;
  int bc = static_cast<int>(lx / kBlock), br = static_cast<int>(lz / kBlock);
  const auto* h = block(sr * l_.cols + sc + 1, br * 16 + bc);
  if (!h) return std::nullopt;
  float gx = (lx - static_cast<float>(bc) * kBlock) / kCell, gz = (lz - static_cast<float>(br) * kBlock) / kCell;
  int i = std::min(static_cast<int>(gx), kVerts - 2), j = std::min(static_cast<int>(gz), kVerts - 2);
  float fx = gx - static_cast<float>(i), fz = gz - static_cast<float>(j);
  auto v = [&](int r, int c) {
    return (*h)[static_cast<std::size_t>(r) * static_cast<std::size_t>(kVerts) + static_cast<std::size_t>(c)];
  };
  float a = v(j, i) * (1 - fx) + v(j, i + 1) * fx, c = v(j + 1, i) * (1 - fx) + v(j + 1, i + 1) * fx;
  return a * (1 - fz) + c * fz;
}

std::vector<TerrainLeg> Terrain::route(float ax, float az, float bx, float bz, const TerrainRouteOptions& o,
                                       const std::vector<Hazard>& avoid) {
  float minX = std::min(ax, bx) - o.marginM, minZ = std::min(az, bz) - o.marginM;
  int w = static_cast<int>((std::max(ax, bx) + o.marginM - minX) / kCell) + 1;
  int h = static_cast<int>((std::max(az, bz) + o.marginM - minZ) / kCell) + 1;
  if (static_cast<long>(w) * h > 4'000'000) return {};  // > 4 km^2: too far for one plan
  auto n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
  auto wx = [&](int c) { return minX + (static_cast<float>(c) + 0.5F) * kCell; };
  auto wz = [&](int r) { return minZ + (static_cast<float>(r) + 0.5F) * kCell; };
  std::vector<float> ht(n, std::numeric_limits<float>::quiet_NaN());
  auto H = [&](int c, int r) -> float {
    auto& v = ht[static_cast<std::size_t>(r) * static_cast<std::size_t>(w) + static_cast<std::size_t>(c)];
    if (std::isnan(v)) v = height(wx(c), wz(r)).value_or(std::numeric_limits<float>::infinity());
    return v;
  };
  auto water = [&](float hv) { return hv < o.waterLevel - 0.3F; };
  // Steeper than the character stands on (about 60 degrees: it slides). The movemap also marks such
  // slopes walkable, and bridges over steep ground look the same: a last resort, not a wall.
  auto steep = [&](int c, int r) {
    if (c < 1 || r < 1 || c + 1 >= w || r + 1 >= h) return false;
    float gx = (H(c + 1, r) - H(c - 1, r)) / (2 * kCell), gz = (H(c, r + 1) - H(c, r - 1)) / (2 * kCell);
    return std::hypot(gx, gz) > o.slideSlope;
  };
  auto nearShore = [&](int c, int r) {
    for (auto [dc, dr] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
      if (c + dc >= 0 && r + dr >= 0 && c + dc < w && r + dr < h && !water(H(c + dc, r + dr))) return true;
    return false;
  };
  auto blocked = [&](int c, int r) {
    float x = wx(c), z = wz(r);
    return std::any_of(avoid.begin(), avoid.end(),
                       [&](const Hazard& hz) { return (x - hz.x) * (x - hz.x) + (z - hz.z) * (z - hz.z) < hz.r * hz.r; });
  };
  int ac = static_cast<int>((ax - minX) / kCell), ar = static_cast<int>((az - minZ) / kCell);
  int bc = static_cast<int>((bx - minX) / kCell), br = static_cast<int>((bz - minZ) / kCell);
  auto idx = [&](int c, int r) {
    return static_cast<std::size_t>(r) * static_cast<std::size_t>(w) + static_cast<std::size_t>(c);
  };
  std::vector<float> g(n, std::numeric_limits<float>::infinity());
  std::vector<std::uint32_t> from(n, std::numeric_limits<std::uint32_t>::max());
  using Node = std::pair<float, std::size_t>;
  std::priority_queue<Node, std::vector<Node>, std::greater<>> open;
  auto heur = [&](int c, int r) { return std::hypot(static_cast<float>(c - bc), static_cast<float>(r - br)) * kCell; };
  if (!std::isfinite(H(ac, ar))) return {};
  g[idx(ac, ar)] = 0;
  open.push({heur(ac, ar), idx(ac, ar)});
  std::size_t goal = std::numeric_limits<std::size_t>::max();
  while (!open.empty()) {
    auto [f, p] = open.top();
    open.pop();
    int c = static_cast<int>(p % static_cast<std::size_t>(w)), r = static_cast<int>(p / static_cast<std::size_t>(w));
    if (f - heur(c, r) > g[p] + 1e-3F) continue;
    if (std::abs(c - bc) <= 1 && std::abs(r - br) <= 1) {
      goal = p;
      break;
    }
    float hp = H(c, r);
    bool wp = water(hp);
    for (int dr = -1; dr <= 1; ++dr)
      for (int dc = -1; dc <= 1; ++dc) {
        if (!dr && !dc) continue;
        int nc = c + dc, nr = r + dr;
        if (nc < 0 || nr < 0 || nc >= w || nr >= h || blocked(nc, nr)) continue;
        float hq = H(nc, nr);
        if (!std::isfinite(hq)) continue;
        bool wq = water(hq);
        bool slideDown = false;
        bool known = false;  // walking between two cells the movemap knows: a ramp, a ford, a bridge
        if (o.walkable)
          if (auto ok = o.walkable(wx(nc), wz(nr)); ok) {
            bool here = o.walkable(wx(c), wz(r)).value_or(false);
            // Off the walkable ground (slid onto a slope; only the start can be): downhill gets out.
            slideDown = !here && !wp && hq <= hp;
            if (!*ok && !wq && !slideDown) continue;  // a wall
            known = *ok && here;
          }
        float len = (dr && dc ? 1.41421356F : 1.0F) * kCell;
        if (!known && !slideDown && !wp && !wq && std::abs(hq - hp) > o.maxStepM * len / kCell) continue;  // too steep
        if (!known && !slideDown && !wp && wq && hp - o.waterLevel > o.maxDropIntoWaterM) continue;        // cliff into the sea
        if (!known && wp && !wq && hq > o.waterLevel + o.exitAboveM) continue;                             // no beach here
        float ng = g[p] + len * (wq && !known ? o.swimCost * (nearShore(nc, nr) ? 2.0F : 1.0F) : 1.0F) *
                              (!wq && steep(nc, nr) ? o.steepCost : 1.0F);
        auto q = idx(nc, nr);
        if (ng < g[q]) {
          g[q] = ng;
          from[q] = static_cast<std::uint32_t>(p);
          open.push({ng + heur(nc, nr), q});
        }
      }
  }
  if (goal == std::numeric_limits<std::size_t>::max()) return {};
  std::vector<std::size_t> cells;
  for (auto p = goal;; p = from[p]) {
    cells.push_back(p);
    if (from[p] == std::numeric_limits<std::uint32_t>::max()) break;
  }
  std::reverse(cells.begin(), cells.end());
  std::vector<TerrainLeg> out;
  auto leg = [&](std::size_t p) {
    int c = static_cast<int>(p % static_cast<std::size_t>(w)), r = static_cast<int>(p / static_cast<std::size_t>(w));
    return TerrainLeg{wx(c), wz(r), water(H(c, r))};
  };
  auto every = static_cast<std::size_t>(std::max(1.0F, o.waypointM / kCell));
  std::size_t last = 0;
  for (std::size_t i = 1; i < cells.size(); ++i) {
    bool shore = leg(cells[i]).swim != leg(cells[i - 1]).swim;  // a waypoint at every water edge
    if (i - last >= every || shore || i + 1 == cells.size()) {
      out.push_back(leg(cells[i]));
      last = i;
    }
  }
  if (out.empty()) out.push_back({bx, bz, false});
  return out;
}

}  // namespace tcg::game
