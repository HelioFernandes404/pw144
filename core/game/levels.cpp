#include "game/levels.h"

#include <cstdint>
#include <cstring>
#include <fstream>

namespace tcg::game {

namespace {
constexpr std::size_t kAt = 0x245d528, kLevels = 105;
constexpr int kFirst = 55, kNinth = 4635;  // checked before trusting the offset
}  // namespace

std::vector<int> parseLevelExp(std::span<const std::byte> data) {
  std::vector<int> out;
  if (data.size() < kAt + 4 * kLevels) return out;
  for (std::size_t i = 0; i < kLevels; ++i) {
    std::uint32_t v = 0;
    std::memcpy(&v, data.data() + kAt + 4 * i, 4);
    if (v == 0 || v > 2'000'000'000U || (!out.empty() && static_cast<int>(v) <= out.back())) break;
    out.push_back(static_cast<int>(v));
  }
  if (out.size() < 9 || out[0] != kFirst || out[8] != kNinth) out.clear();
  return out;
}

std::vector<int> loadLevelExp(const std::filesystem::path& install) {
  std::ifstream f(install / "data" / "elements.data", std::ios::binary);
  if (!f) return {};
  std::vector<std::byte> buf(kAt + 4 * kLevels);
  f.seekg(static_cast<std::streamoff>(kAt));
  f.read(reinterpret_cast<char*>(buf.data() + kAt), static_cast<std::streamsize>(4 * kLevels));
  return f ? parseLevelExp(buf) : std::vector<int>{};
}

}  // namespace tcg::game
