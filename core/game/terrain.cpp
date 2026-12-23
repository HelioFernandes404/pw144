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

namespace {

// The cells around a trip, with what each step between them costs.
class RouteGrid {
 public:
  RouteGrid(Terrain& t, float ax, float az, float bx, float bz, const TerrainRouteOptions& o, const std::vector<Hazard>& avoid)
      : t_(t),
        o_(o),
        avoid_(avoid),
        minX_(std::min(ax, bx) - o.marginM),
        minZ_(std::min(az, bz) - o.marginM),
        w_(static_cast<int>((std::max(ax, bx) + o.marginM - minX_) / kCell) + 1),
        h_(static_cast<int>((std::max(az, bz) + o.marginM - minZ_) / kCell) + 1) {
    if (!fits()) return;
    heights_.assign(size(), std::numeric_limits<float>::quiet_NaN());
    if (o.solid) solid_.assign(size(), -1);
    if (o.walkable) walk_.assign(size(), Walk::Unread);
  }
  bool fits() const { return static_cast<long>(w_) * h_ <= 4'000'000; }  // > 4 km^2: too far for one plan
  std::size_t size() const { return static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_); }
  std::size_t index(int c, int r) const {
    return static_cast<std::size_t>(r) * static_cast<std::size_t>(w_) + static_cast<std::size_t>(c);
  }
  int col(std::size_t p) const { return static_cast<int>(p % static_cast<std::size_t>(w_)); }
  int row(std::size_t p) const { return static_cast<int>(p / static_cast<std::size_t>(w_)); }
  int colAt(float x) const { return static_cast<int>((x - minX_) / kCell); }
  int rowAt(float z) const { return static_cast<int>((z - minZ_) / kCell); }

  float height(int c, int r) {
    auto& v = heights_[index(c, r)];
    if (std::isnan(v)) v = t_.height(x(c), z(r)).value_or(std::numeric_limits<float>::infinity());
    return v;
  }
  TerrainLeg leg(std::size_t p) {
    int c = col(p), r = row(p);
    return {x(c), z(r), water(height(c, r))};
  }
  // Metres (weighted) from a cell to its neighbour; nullopt: no way there.
  std::optional<float> step(int c, int r, int nc, int nr) {
    if (nc < 0 || nr < 0 || nc >= w_ || nr >= h_ || blocked(c, r, nc, nr)) return std::nullopt;
    float hp = height(c, r), hq = height(nc, nr);
    if (!std::isfinite(hq)) return std::nullopt;
    bool wp = water(hp), wq = water(hq);
    bool slideDown = false;
    bool known = false;  // walking between two cells the movemap knows: a ramp, a ford, a bridge
    if (o_.walkable)
      if (auto ok = walk(nc, nr); ok != Walk::Unknown) {
        bool here = walk(c, r) == Walk::Yes;
        // Off the walkable ground (slid onto a slope; only the start can be): downhill gets out.
        slideDown = !here && !wp && hq <= hp;
        if (ok == Walk::No && !wq && !slideDown) return std::nullopt;  // a wall
        known = ok == Walk::Yes && here;
      }
    float len = (nr != r && nc != c ? 1.41421356F : 1.0F) * kCell;
    if (!known && !slideDown && !wp && !wq && std::abs(hq - hp) > o_.maxStepM * len / kCell) return std::nullopt;  // too steep
    if (!known && !slideDown && !wp && wq && hp - o_.waterLevel > o_.maxDropIntoWaterM)
      return std::nullopt;                                                               // cliff into the sea
    if (!known && wp && !wq && hq > o_.waterLevel + o_.exitAboveM) return std::nullopt;  // no beach here
    return len * (wq && !known ? o_.swimCost * (nearShore(nc, nr) ? 2.0F : 1.0F) : 1.0F) *
           (!wq && steep(nc, nr) ? o_.steepCost : 1.0F) * (wq ? 1.0F : solidCost(nc, nr));
  }
  // The straight line between two cells of the way leaves it through something the way goes round.
  bool cutsCorner(std::size_t a, std::size_t b) {
    int ac = col(a), ar = row(a), dc = col(b) - ac, dr = row(b) - ar, n = std::max(std::abs(dc), std::abs(dr));
    for (int i = 1; i < n; ++i) {
      int c = ac + static_cast<int>(std::lround(static_cast<double>(dc) * i / n));
      int r = ar + static_cast<int>(std::lround(static_cast<double>(dr) * i / n));
      if (solid(c, r) || inHazard(c, r)) return true;
    }
    return false;
  }

 private:
  enum class Walk : std::uint8_t { Unread, Unknown, No, Yes };
  Walk walk(int c, int r) {
    auto& w = walk_[index(c, r)];
    if (w == Walk::Unread) {
      auto ok = o_.walkable(x(c), z(r));
      w = !ok ? Walk::Unknown : *ok ? Walk::Yes : Walk::No;
    }
    return w;
  }
  float x(int c) const { return minX_ + (static_cast<float>(c) + 0.5F) * kCell; }
  float z(int r) const { return minZ_ + (static_cast<float>(r) + 0.5F) * kCell; }
  bool water(float hv) const { return hv < o_.waterLevel - 0.3F; }
  // Steeper than the character stands on (about 60 degrees: it slides). The movemap also marks such
  // slopes walkable, and bridges over steep ground look the same: a last resort, not a wall.
  bool steep(int c, int r) {
    if (c < 1 || r < 1 || c + 1 >= w_ || r + 1 >= h_) return false;
    float gx = (height(c + 1, r) - height(c - 1, r)) / (2 * kCell), gz = (height(c, r + 1) - height(c, r - 1)) / (2 * kCell);
    return std::hypot(gx, gz) > o_.slideSlope;
  }
  bool nearShore(int c, int r) {
    for (auto [dc, dr] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
      if (c + dc >= 0 && r + dr >= 0 && c + dc < w_ && r + dr < h_ && !water(height(c + dc, r + dr))) return true;
    return false;
  }
  bool blocked(int c, int r, int nc, int nr) const {
    return std::any_of(avoid_.begin(), avoid_.end(), [&](const Hazard& h) { return h.stops(x(c), z(r), x(nc), z(nr)); });
  }
  bool inHazard(int c, int r) const {
    return std::any_of(avoid_.begin(), avoid_.end(), [&](const Hazard& h) { return h.covers(x(c), z(r)); });
  }
  bool solid(int c, int r) {
    if (solid_.empty() || c < 0 || r < 0 || c >= w_ || r >= h_) return false;
    auto& s = solid_[index(c, r)];
    if (s < 0) s = o_.solid(x(c), z(r)) ? 1 : 0;
    return s == 1;
  }
  float solidCost(int c, int r) {
    if (solid_.empty()) return 1;
    if (solid(c, r)) return o_.solidCost;
    for (int dr = -1; dr <= 1; ++dr)
      for (int dc = -1; dc <= 1; ++dc)
        if (solid(c + dc, r + dr)) return o_.besideSolidCost;
    return 1;
  }

  Terrain& t_;
  const TerrainRouteOptions& o_;
  const std::vector<Hazard>& avoid_;
  float minX_, minZ_;
  int w_, h_;
  std::vector<signed char> solid_;  // -1: not read yet; empty: nothing known
  std::vector<Walk> walk_;          // what o_.walkable says
  std::vector<float> heights_;      // NaN: not read yet; infinity: unknown ground
};

// A* from a to b (within one cell of it); the cells of the way, empty when there is none.
std::vector<std::size_t> searchCells(RouteGrid& grid, int ac, int ar, int bc, int br, const std::function<bool()>& stop) {
  constexpr auto kNone = std::numeric_limits<std::uint32_t>::max();
  std::vector<float> g(grid.size(), std::numeric_limits<float>::infinity());
  std::vector<std::uint32_t> from(grid.size(), kNone);
  using Node = std::pair<float, std::size_t>;
  std::priority_queue<Node, std::vector<Node>, std::greater<>> open;
  auto heur = [&](int c, int r) { return std::hypot(static_cast<float>(c - bc), static_cast<float>(r - br)) * kCell; };
  if (!std::isfinite(grid.height(ac, ar))) return {};
  g[grid.index(ac, ar)] = 0;
  open.push({heur(ac, ar), grid.index(ac, ar)});
  for (std::uint32_t n = 1; !open.empty(); ++n) {
    if (n % 1024 == 0 && stop && stop()) return {};
    auto [f, p] = open.top();
    open.pop();
    int c = grid.col(p), r = grid.row(p);
    if (f - heur(c, r) > g[p] + 1e-3F) continue;
    if (std::abs(c - bc) <= 1 && std::abs(r - br) <= 1) {
      std::vector<std::size_t> cells{p};
      while (from[cells.back()] != kNone) cells.push_back(from[cells.back()]);
      std::reverse(cells.begin(), cells.end());
      return cells;
    }
    for (int dr = -1; dr <= 1; ++dr)
      for (int dc = -1; dc <= 1; ++dc) {
        if (!dr && !dc) continue;
        auto cost = grid.step(c, r, c + dc, r + dr);
        if (!cost) continue;
        float ng = g[p] + *cost;
        auto q = grid.index(c + dc, r + dr);
        if (ng < g[q]) {
          g[q] = ng;
          from[q] = static_cast<std::uint32_t>(p);
          open.push({ng + heur(c + dc, r + dr), q});
        }
      }
  }
  return {};
}

}  // namespace

std::vector<TerrainLeg> Terrain::route(float ax, float az, float bx, float bz, const TerrainRouteOptions& o,
                                       const std::vector<Hazard>& avoid) {
  RouteGrid grid(*this, ax, az, bx, bz, o, avoid);
  if (!grid.fits()) return {};
  auto cells = searchCells(grid, grid.colAt(ax), grid.rowAt(az), grid.colAt(bx), grid.rowAt(bz), o.stop);
  if (cells.empty()) return {};
  std::vector<TerrainLeg> out;
  auto every = static_cast<std::size_t>(std::max(1.0F, o.waypointM / kCell));
  std::size_t last = 0;
  for (std::size_t i = 1; i < cells.size(); ++i) {
    if (i - last > 1 && grid.cutsCorner(cells[last], cells[i])) {
      out.push_back(grid.leg(cells[i - 1]));
      last = i - 1;
    }
    bool shore = grid.leg(cells[i]).swim != grid.leg(cells[i - 1]).swim;  // a waypoint at every water edge
    if (i - last >= every || shore || i + 1 == cells.size()) {
      out.push_back(grid.leg(cells[i]));
      last = i;
    }
  }
  if (out.empty()) out.push_back({bx, bz, false});
  return out;
}

}  // namespace tcg::game
