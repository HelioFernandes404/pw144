#include "game/obstacles.h"

#include "game/pck.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>

namespace tcg::game {

namespace {

constexpr float kNone = -std::numeric_limits<float>::infinity();
constexpr std::uint32_t kFileMagic = 0x31534254;  // "TBS1"
constexpr std::uint32_t kHullMagic = 0x31485254;  // "TRH1"
constexpr float kX0 = -4096, kZ0 = -5632;         // corner of the map
constexpr std::uint32_t kFileEnd = 0xffffffff;
constexpr std::size_t kHullHead = 14 * 4, kPlane = 17;  // center, extents, min, max, flags, count; planes

template <class T>
T at(std::span<const std::byte> s, std::size_t o) {
  T v{};
  std::memcpy(&v, s.data() + o, sizeof v);
  return v;
}

// A hull starts with its box twice: center and half size, then min and max. Nothing else in the
// file agrees with itself that way, so hulls are found without walking the meshes before them.
bool hullAt(std::span<const std::byte> d, std::size_t o) {
  for (std::size_t i = 0; i < 3; ++i) {
    auto half = at<float>(d, o + 12 + 4 * i), lo = at<float>(d, o + 24 + 4 * i), hi = at<float>(d, o + 36 + 4 * i);
    auto center = at<float>(d, o + 4 * i);
    if (!(half > 0 && half < 2000 && std::fabs(center) < 20'000)) return false;
    if (!(std::fabs(center - (lo + hi) / 2) < 0.02F && std::fabs(half - (hi - lo) / 2) < 0.02F)) return false;
  }
  auto planes = at<std::uint32_t>(d, o + 52);
  if (planes < 4 || planes > 4096 || o + kHullHead + kPlane * planes > d.size()) return false;
  auto x = at<float>(d, o + 56), y = at<float>(d, o + 60), z = at<float>(d, o + 64);
  return std::fabs(x * x + y * y + z * z - 1) < 0.01F;
}

}  // namespace

std::optional<Hull::Span> Hull::span(float x, float z) const {
  if (x < min[0] || x > max[0] || z < min[2] || z > max[2]) return std::nullopt;
  constexpr float kFlat = 1e-4F, kSlack = 0.01F;
  float lo = min[1], hi = max[1];
  for (const auto& p : planes) {
    float left = p.dist - p.nx * x - p.nz * z;  // ny * y <= left
    if (std::fabs(p.ny) < kFlat) {
      if (left < -kSlack) return std::nullopt;
    } else if (p.ny > 0) {
      hi = std::min(hi, left / p.ny);
    } else {
      lo = std::max(lo, left / p.ny);
    }
  }
  return hi >= lo - kSlack ? std::optional(Span{std::min(lo, hi), hi}) : std::nullopt;
}

std::optional<float> Hull::top(float x, float z) const {
  auto s = span(x, z);
  return s ? std::optional(s->top) : std::nullopt;
}

std::optional<float> Hull::enter(const float (&a)[3], const float (&b)[3]) const {
  constexpr float kParallel = 1e-6F;
  float from = 0, to = 1;
  for (const auto& p : planes) {
    float out = p.nx * a[0] + p.ny * a[1] + p.nz * a[2] - p.dist;  // > 0: a is outside this plane
    float along = p.nx * (b[0] - a[0]) + p.ny * (b[1] - a[1]) + p.nz * (b[2] - a[2]);
    if (std::fabs(along) < kParallel) {
      if (out > 0) return std::nullopt;
    } else if (along < 0) {
      from = std::max(from, -out / along);
    } else {
      to = std::min(to, -out / along);
    }
  }
  return from <= to ? std::optional(from) : std::nullopt;
}

std::vector<Hull> parseModelHulls(std::span<const std::byte> d) {
  std::vector<Hull> out;
  if (d.size() < 4 || std::memcmp(d.data(), "MOXB", 4) != 0) return out;
  for (std::size_t o = 4; o + kHullHead + kPlane <= d.size();) {
    if (!hullAt(d, o)) {
      ++o;
      continue;
    }
    Hull h;
    for (std::size_t i = 0; i < 3; ++i) {
      h.min[i] = at<float>(d, o + 24 + 4 * i);
      h.max[i] = at<float>(d, o + 36 + 4 * i);
    }
    auto planes = at<std::uint32_t>(d, o + 52);
    o += kHullHead;
    for (std::uint32_t i = 0; i < planes; ++i, o += kPlane)
      h.planes.push_back({at<float>(d, o), at<float>(d, o + 4), at<float>(d, o + 8), at<float>(d, o + 12)});
    out.push_back(std::move(h));
  }
  return out;
}

ObstacleMap::ObstacleMap(float x0, float z0, int cols, int rows)
    : x0_(x0),
      z0_(z0),
      cols_(cols),
      rows_(rows),
      blocks_(static_cast<std::size_t>(cols / kBlock) * static_cast<std::size_t>(rows / kBlock)) {}

float* ObstacleMap::cell(int col, int row, bool create) {
  auto& block = blocks_[static_cast<std::size_t>(row / kBlock) * static_cast<std::size_t>(cols_ / kBlock) +
                        static_cast<std::size_t>(col / kBlock)];
  if (block.empty()) {
    if (!create) return nullptr;
    block.assign(static_cast<std::size_t>(kBlock) * kBlock, kNone);
  }
  return &block[static_cast<std::size_t>(row % kBlock) * kBlock + static_cast<std::size_t>(col % kBlock)];
}

const float* ObstacleMap::cell(int col, int row) const { return const_cast<ObstacleMap*>(this)->cell(col, row, false); }

void ObstacleMap::add(const Hull& h) {
  // A cell takes the highest of 3 x 3 points: a thin wall must not fall between the samples.
  constexpr int kSamples = 3;
  constexpr float kStep = kCellM / kSamples;
  auto index = [](float v, float from, int count) {
    return std::clamp(static_cast<int>(std::floor((v - from) / kCellM)), 0, count - 1);
  };
  int c0 = index(h.min[0], x0_, cols_), c1 = index(h.max[0], x0_, cols_);
  int r0 = index(h.min[2], z0_, rows_), r1 = index(h.max[2], z0_, rows_);
  for (int r = r0; r <= r1; ++r)
    for (int c = c0; c <= c1; ++c)
      for (int s = 0; s < kSamples * kSamples; ++s) {
        int col = s % kSamples, row = s / kSamples;
        float x = x0_ + static_cast<float>(c) * kCellM + (static_cast<float>(col) + 0.5F) * kStep;
        float z = z0_ + static_cast<float>(r) * kCellM + (static_cast<float>(row) + 0.5F) * kStep;
        if (auto y = h.top(x, z)) {
          float* top = cell(c, r, true);
          *top = std::max(*top, *y);
        }
      }
}

std::optional<float> ObstacleMap::top(float x, float z) const {
  float c = std::floor((x - x0_) / kCellM), r = std::floor((z - z0_) / kCellM);
  if (!(c >= 0 && r >= 0 && c < static_cast<float>(cols_) && r < static_cast<float>(rows_))) return std::nullopt;
  const float* y = cell(static_cast<int>(c), static_cast<int>(r));
  return y && *y != kNone ? std::optional(*y) : std::nullopt;
}

std::size_t ObstacleMap::covered() const {
  std::size_t n = 0;
  for (const auto& b : blocks_)
    n += static_cast<std::size_t>(std::count_if(b.begin(), b.end(), [](float y) { return y != kNone; }));
  return n;
}

bool ObstacleMap::save(const std::filesystem::path& path) const {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  auto tmp = path;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary);
    auto put = [&](const auto& v) { out.write(reinterpret_cast<const char*>(&v), sizeof v); };
    put(kFileMagic), put(x0_), put(z0_), put(static_cast<std::int32_t>(cols_)), put(static_cast<std::int32_t>(rows_));
    for (std::size_t i = 0; i < blocks_.size(); ++i) {
      if (blocks_[i].empty()) continue;
      put(static_cast<std::uint32_t>(i));
      out.write(reinterpret_cast<const char*>(blocks_[i].data()),
                static_cast<std::streamsize>(blocks_[i].size() * sizeof(float)));
    }
    put(kFileEnd);
    out.close();
    if (!out) return false;
  }
  std::filesystem::rename(tmp, path, ec);
  return !ec;
}

std::optional<ObstacleMap> ObstacleMap::load(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  auto get = [&](auto& v) { return static_cast<bool>(in.read(reinterpret_cast<char*>(&v), sizeof v)); };
  std::uint32_t magic = 0;
  float x0 = 0, z0 = 0;
  std::int32_t cols = 0, rows = 0;
  if (!get(magic) || magic != kFileMagic || !get(x0) || !get(z0) || !get(cols) || !get(rows)) return std::nullopt;
  if (cols <= 0 || rows <= 0 || cols > 16'384 || rows > 16'384 || cols % kBlock || rows % kBlock) return std::nullopt;
  ObstacleMap m(x0, z0, cols, rows);
  for (std::uint32_t i = 0; get(i);) {
    if (i == kFileEnd) return m;
    if (i >= m.blocks_.size()) return std::nullopt;
    auto& b = m.blocks_[i];
    b.resize(static_cast<std::size_t>(kBlock) * kBlock);
    if (!in.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(b.size() * sizeof(float)))) return std::nullopt;
  }
  return std::nullopt;  // cut short
}

void HullMap::add(const Hull& h) {
  auto index = [](float v, float from, int count) {
    return std::clamp(static_cast<int>(std::floor((v - from) / kBlockM)), 0, count - 1);
  };
  int c0 = index(h.min[0], kX0, kCols), c1 = index(h.max[0], kX0, kCols);
  int r0 = index(h.min[2], kZ0, kRows), r1 = index(h.max[2], kZ0, kRows);
  for (int r = r0; r <= r1; ++r)
    for (int c = c0; c <= c1; ++c) blocks_[r * kCols + c].push_back(h);
}

bool HullMap::save(const std::filesystem::path& path) const {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  auto tmp = path;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary);
    auto put = [&](const auto& v) { out.write(reinterpret_cast<const char*>(&v), sizeof v); };
    std::vector<std::uint64_t> offsets(static_cast<std::size_t>(kCols) * kRows + 1);
    auto head = static_cast<std::streamsize>(offsets.size() * sizeof(std::uint64_t));
    put(kHullMagic);
    out.write(reinterpret_cast<const char*>(offsets.data()), head);
    for (std::size_t i = 0; i + 1 < offsets.size(); ++i) {
      offsets[i] = static_cast<std::uint64_t>(out.tellp());
      auto b = blocks_.find(static_cast<int>(i));
      if (b == blocks_.end()) continue;
      for (const auto& h : b->second) {
        put(h.min), put(h.max), put(static_cast<std::uint32_t>(h.planes.size()));
        out.write(reinterpret_cast<const char*>(h.planes.data()),
                  static_cast<std::streamsize>(h.planes.size() * sizeof(Hull::Plane)));
      }
    }
    offsets.back() = static_cast<std::uint64_t>(out.tellp());
    out.seekp(sizeof kHullMagic);
    out.write(reinterpret_cast<const char*>(offsets.data()), head);
    out.close();
    if (!out) return false;
  }
  std::filesystem::rename(tmp, path, ec);
  return !ec;
}

std::optional<HullMap> HullMap::open(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  HullMap m;
  m.path_ = path;
  m.offsets_.resize(static_cast<std::size_t>(kCols) * kRows + 1);
  std::uint32_t magic = 0;
  auto head = static_cast<std::streamsize>(m.offsets_.size() * sizeof(std::uint64_t));
  if (!in.read(reinterpret_cast<char*>(&magic), sizeof magic) || magic != kHullMagic) return std::nullopt;
  if (!in.read(reinterpret_cast<char*>(m.offsets_.data()), head)) return std::nullopt;
  std::error_code ec;
  auto size = std::filesystem::file_size(path, ec);
  if (ec || m.offsets_.back() != size || !std::is_sorted(m.offsets_.begin(), m.offsets_.end())) return std::nullopt;
  return m;
}

const HullMap::Block& HullMap::block(int index) const {
  auto [it, fresh] = blocks_.try_emplace(index);
  if (!fresh || offsets_.empty()) return it->second;
  auto i = static_cast<std::size_t>(index);
  std::vector<std::byte> d(offsets_[i + 1] - offsets_[i]);
  std::ifstream in(path_, std::ios::binary);
  in.seekg(static_cast<std::streamoff>(offsets_[i]));
  if (!in.read(reinterpret_cast<char*>(d.data()), static_cast<std::streamsize>(d.size()))) return it->second;
  constexpr std::size_t kHead = 6 * sizeof(float) + sizeof(std::uint32_t);
  for (std::size_t o = 0; o + kHead <= d.size();) {
    Hull h;
    std::memcpy(h.min, d.data() + o, sizeof h.min);
    std::memcpy(h.max, d.data() + o + sizeof h.min, sizeof h.max);
    std::size_t planes = at<std::uint32_t>(d, o + 2 * sizeof h.min);
    o += kHead;
    if (planes > (d.size() - o) / sizeof(Hull::Plane)) break;
    h.planes.resize(planes);
    std::memcpy(h.planes.data(), d.data() + o, planes * sizeof(Hull::Plane));
    o += planes * sizeof(Hull::Plane);
    it->second.push_back(std::move(h));
  }
  return it->second;
}

std::vector<Hull::Span> HullMap::levels(float x, float z) const {
  std::vector<Hull::Span> all, out;
  float c = std::floor((x - kX0) / kBlockM), r = std::floor((z - kZ0) / kBlockM);
  if (!(c >= 0 && r >= 0 && c < static_cast<float>(kCols) && r < static_cast<float>(kRows))) return out;
  for (const auto& h : block(static_cast<int>(r) * kCols + static_cast<int>(c)))
    if (auto s = h.span(x, z)) all.push_back(*s);
  std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.bottom < b.bottom; });
  constexpr float kTouch = 0.05F;
  for (const auto& s : all) {
    if (!out.empty() && s.bottom <= out.back().top + kTouch)
      out.back().top = std::max(out.back().top, s.top);
    else
      out.push_back(s);
  }
  return out;
}

std::optional<float> HullMap::hit(const float (&a)[3], const float (&b)[3]) const {
  auto index = [](float v, float from, int count) {
    return std::clamp(static_cast<int>(std::floor((v - from) / kBlockM)), 0, count - 1);
  };
  auto [x0, x1] = std::minmax(a[0], b[0]);
  auto [z0, z1] = std::minmax(a[2], b[2]);
  std::optional<float> first;
  const float length = std::hypot(b[0] - a[0], b[2] - a[2]);
  for (int r = index(z0, kZ0, kRows); r <= index(z1, kZ0, kRows); ++r)
    for (int c = index(x0, kX0, kCols); c <= index(x1, kX0, kCols); ++c) {
      float x = kX0 + (static_cast<float>(c) + 0.5F) * kBlockM, z = kZ0 + (static_cast<float>(r) + 0.5F) * kBlockM;
      if (std::fabs((x - a[0]) * (b[2] - a[2]) - (z - a[2]) * (b[0] - a[0])) > kBlockM * length) continue;  // off the line
      for (const auto& h : block(r * kCols + c))
        if (auto t = h.enter(a, b)) first = std::min(first.value_or(1), *t);
    }
  if (!first) return std::nullopt;
  return *first * std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
}

ObstacleMap buildObstacles(const std::filesystem::path& clientDir, const char* map, ObstacleStats* stats, HullMap* solids) {
  Pck pck(clientDir / "litmodels.pck");
  const std::string prefix = std::string("litmodels\\") + map + "\\";
  ObstacleMap out;
  ObstacleStats s;
  for (const auto& e : pck.entries()) {
    auto name = toLower(e.path);
    if (name.rfind(prefix, 0) != 0 || !name.ends_with(".bmd")) continue;
    ++s.models;
    auto hulls = parseModelHulls(pck.read(e));
    s.withHulls += !hulls.empty();
    s.hulls += hulls.size();
    for (const auto& h : hulls) {
      // Five boxes of a whole 1024 m sub-terrain, 1500 m high: a marker, not a building (the ground
      // inside one was probed live).
      if (h.max[0] - h.min[0] > 1000 && h.max[2] - h.min[2] > 1000) continue;
      out.add(h);
      if (solids) solids->add(h);
    }
  }
  if (stats) *stats = s;
  return out;
}

}  // namespace tcg::game
