#include "game/movemap.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <queue>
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
  int c = static_cast<int>(std::floor(x - x0)),
      r = height - 1 - static_cast<int>(std::floor(zTop - z));  // row 0 is the south edge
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

std::vector<std::uint32_t> MoveRegion::islandsNear(float x, float z, int snapM) const {
  std::vector<std::uint32_t> out;
  int c = static_cast<int>(std::floor(x - x0)), r = height - 1 - static_cast<int>(std::floor(zTop - z));
  for (int dr = -snapM; dr <= snapM; ++dr)
    for (int dc = -snapM; dc <= snapM; ++dc) {
      int rr = r + dr, cc = c + dc;
      if (rr < 0 || cc < 0 || rr >= height || cc >= width || dr * dr + dc * dc > snapM * snapM) continue;
      auto id = island[static_cast<std::size_t>(rr) * static_cast<std::size_t>(width) + static_cast<std::size_t>(cc)];
      if (id && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    }
  return out;
}

std::vector<std::pair<float, float>> MoveRegion::route(float ax, float az, float bx, float bz, int snapM, int stepM,
                                                       const std::vector<Hazard>& avoid,
                                                       const std::function<bool()>& stop) const {
  auto cellOf = [&](float x, float z) {
    return std::pair{static_cast<int>(std::floor(x - x0)), height - 1 - static_cast<int>(std::floor(zTop - z))};
  };
  auto [ac, ar] = cellOf(ax, az);
  auto [bc, br] = cellOf(bx, bz);
  auto w = static_cast<std::size_t>(width);
  auto idx = [&](int c, int r) { return static_cast<std::size_t>(r) * w + static_cast<std::size_t>(c); };
  auto inside = [&](int c, int r) { return c >= 0 && r >= 0 && c < width && r < height; };
  std::vector<float> g(island.size(), std::numeric_limits<float>::infinity());
  std::vector<std::uint32_t> from(island.size(), std::numeric_limits<std::uint32_t>::max());
  using Node = std::pair<float, std::size_t>;
  std::priority_queue<Node, std::vector<Node>, std::greater<>> open;
  auto h = [&](std::size_t p) {
    return std::hypot(static_cast<float>(static_cast<int>(p % w) - bc), static_cast<float>(static_cast<int>(p / w) - br));
  };
  for (int dr = -snapM; dr <= snapM; ++dr)
    for (int dc = -snapM; dc <= snapM; ++dc) {
      int c = ac + dc, r = ar + dr;
      if (!inside(c, r) || dr * dr + dc * dc > snapM * snapM || !island[idx(c, r)]) continue;
      auto p = idx(c, r);
      g[p] = std::hypot(static_cast<float>(dc), static_cast<float>(dr));
      open.push({g[p] + h(p), p});
    }
  std::size_t goal = std::numeric_limits<std::size_t>::max();
  for (std::uint32_t n = 1; !open.empty(); ++n) {
    if (n % 1024 == 0 && stop && stop()) return {};
    auto [f, p] = open.top();
    open.pop();
    if (f - h(p) > g[p] + 1e-3f) continue;
    int c = static_cast<int>(p % w), r = static_cast<int>(p / w);
    if ((c - bc) * (c - bc) + (r - br) * (r - br) <= snapM * snapM) {
      goal = p;
      break;
    }
    for (int dr = -1; dr <= 1; ++dr)
      for (int dc = -1; dc <= 1; ++dc) {
        if (!dr && !dc) continue;
        int nc = c + dc, nr = r + dr;
        if (!inside(nc, nr) || !island[idx(nc, nr)]) continue;
        if (!avoid.empty()) {
          auto at = [&](int col, int row) {
            return std::pair{x0 + static_cast<float>(col) + 0.5f, zTop - static_cast<float>(height - 1 - row) - 0.5f};
          };
          auto [hx, hz] = at(c, r);
          auto [wx, wz] = at(nc, nr);
          if (std::any_of(avoid.begin(), avoid.end(), [&](const Hazard& zone) { return zone.stops(hx, hz, wx, wz); })) continue;
        }
        if (dr && dc && (!island[idx(c + dc, r)] || !island[idx(c, r + dr)])) continue;  // no corner cutting
        auto q = idx(nc, nr);
        float ng = g[p] + ((dr && dc) ? 1.41421356f : 1.0f);
        if (ng < g[q]) {
          g[q] = ng;
          from[q] = static_cast<std::uint32_t>(p);
          open.push({ng + h(q), q});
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
  std::vector<std::pair<float, float>> out;
  auto world = [&](std::size_t p) {
    return std::pair{x0 + static_cast<float>(p % w) + 0.5f,
                     zTop - static_cast<float>(height - 1 - static_cast<int>(p / w)) - 0.5f};
  };
  for (std::size_t i = static_cast<std::size_t>(stepM); i < cells.size(); i += static_cast<std::size_t>(stepM))
    out.push_back(world(cells[i]));
  if (out.empty() || cells.size() % static_cast<std::size_t>(stepM) != 0) out.push_back(world(cells.back()));
  return out;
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

MoveMap::MoveMap(const std::filesystem::path& dir) {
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
    return load(i);
  }
  return nullptr;
}

void MoveMap::loadAll() {
  kept_ = files_.size();
  for (std::size_t i = 0; i < files_.size(); ++i) load(i);
}

const MoveRegion* MoveMap::load(std::size_t i) {
  if (auto it = loaded_.find(i); it != loaded_.end()) {
    if (recent_.back() != i) {
      std::erase(recent_, i);
      recent_.push_back(i);
    }
    return it->second.get();
  }
  const auto& f = files_[i];
  std::ifstream in(f.path, std::ios::binary);
  std::error_code ec;
  auto size = std::filesystem::file_size(f.path, ec);
  std::vector<char> buf(ec ? 0 : size);
  in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
  auto parsed = parseMoveRegion(std::as_bytes(std::span(buf)), f.x0, f.zTop);
  if (!parsed) return nullptr;
  // A few regions in memory (the largest is ~40 MB labelled): questions about two places alternate.
  if (recent_.size() >= kept_) {
    loaded_.erase(recent_.front());
    recent_.erase(recent_.begin());
  }
  recent_.push_back(i);
  return loaded_.emplace(i, std::make_unique<MoveRegion>(std::move(*parsed))).first->second.get();
}

std::optional<bool> MoveMap::connected(float ax, float az, float bx, float bz) {
  const auto* ra = region(ax, az);
  if (!ra) return std::nullopt;
  if (!ra->contains(bx, bz)) return false;  // another region file: another landmass
  auto ia = ra->islandsNear(ax, az);
  if (ia.empty()) return std::nullopt;  // the character is somewhere the map does not cover well
  for (auto id : ra->islandsNear(bx, bz))
    if (std::find(ia.begin(), ia.end(), id) != ia.end()) return true;
  return false;
}

std::optional<std::pair<float, float>> MoveMap::standable(float ax, float az, float x, float z, int snapM) {
  const auto* r = region(ax, az);
  if (!r) return std::pair{x, z};
  auto near = r->islandsNear(ax, az);
  if (near.empty()) return std::pair{x, z};
  std::optional<std::pair<float, float>> best;
  double bestD = snapM + 0.5;
  for (int dz = -snapM; dz <= snapM; ++dz)
    for (int dx = -snapM; dx <= snapM; ++dx) {
      double d = std::hypot(dx, dz);
      float cx = x + static_cast<float>(dx), cz = z + static_cast<float>(dz);
      if (d >= bestD || !r->contains(cx, cz)) continue;
      auto id = r->islandAt(cx, cz, 0);
      if (id && std::find(near.begin(), near.end(), id) != near.end()) best = std::pair{cx, cz}, bestD = d;
    }
  return best;
}

std::optional<bool> MoveMap::walkable(float x, float z) {
  const auto* r = region(x, z);
  if (!r) return std::nullopt;
  return r->islandAt(x, z, 0) != 0;
}

std::vector<std::pair<float, float>> MoveMap::route(float ax, float az, float bx, float bz, const std::vector<Hazard>& avoid,
                                                    const std::function<bool()>& stop) {
  const auto* ra = region(ax, az);
  if (!ra || !ra->contains(bx, bz)) return {};
  return ra->route(ax, az, bx, bz, 15, 15, avoid, stop);
}

std::optional<std::size_t> MoveMap::islandSize(float x, float z) {
  const auto* r = region(x, z);
  if (!r) return std::nullopt;
  if (r->sizes.empty()) {
    for (auto& [k, p] : loaded_)
      if (p.get() == r) {
        for (auto id : p->island) {
          if (id >= p->sizes.size()) p->sizes.resize(id + 1);
          if (id) ++p->sizes[id];
        }
        break;
      }
  }
  int c = static_cast<int>(std::floor(x - r->x0)),
      row = r->height - 1 - static_cast<int>(std::floor(r->zTop - z));  // rows are stored south first
  if (c < 0 || row < 0 || c >= r->width || row >= r->height) return std::nullopt;
  auto id = r->island[static_cast<std::size_t>(row) * static_cast<std::size_t>(r->width) + static_cast<std::size_t>(c)];
  return id < r->sizes.size() ? r->sizes[id] : 0;
}

std::optional<bool> MoveMap::land(float x, float z) {
  constexpr std::size_t kLedge = 5000;  // m2
  std::optional<bool> out;
  for (float dx : {-0.5F, 0.5F})
    for (float dz : {-0.5F, 0.5F})
      if (auto s = islandSize(x + dx, z + dz)) {
        if (*s >= kLedge) return true;
        out = false;
      }
  return out;
}

}  // namespace tcg::game
