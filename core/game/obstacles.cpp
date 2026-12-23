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

std::optional<float> Hull::top(float x, float z) const {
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
  return hi >= lo - kSlack ? std::optional(hi) : std::nullopt;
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

ObstacleMap buildObstacles(const std::filesystem::path& clientDir, const char* map, ObstacleStats* stats) {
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
    }
  }
  if (stats) *stats = s;
  return out;
}

}  // namespace tcg::game
