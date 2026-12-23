#include "game/shops.h"

#include <cstring>
#include <fstream>
#include <map>

namespace tcg::game {

namespace {

constexpr std::size_t kNpcSell = 0x2e4;
constexpr std::size_t kNpcServices = 0x350;  // mask of the services without a list of their own
constexpr std::uint32_t kHatchService = 0x200;
constexpr std::size_t kSells = 0x1154816, kSellStride = 0x1128;
constexpr std::uint32_t kSellCount = 152;
constexpr std::size_t kPages = 8, kPageGoods = 32, kFirstPage = 0x44, kPageSize = 540, kPageHeader = 28, kGoodSize = 16;

std::uint32_t u32(const std::vector<char>& b, std::size_t at) {
  std::uint32_t v = 0;
  std::memcpy(&v, b.data() + at, 4);
  return v;
}

}  // namespace

std::vector<char> readElementList(std::ifstream& f, std::size_t at, std::uint32_t count, std::size_t stride) {
  std::uint32_t n = 0;
  f.seekg(static_cast<std::streamoff>(at));
  if (!f.read(reinterpret_cast<char*>(&n), 4) || n != count) return {};
  std::vector<char> buf(count * stride);
  if (!f.read(buf.data(), static_cast<std::streamsize>(buf.size()))) return {};
  return buf;
}

std::vector<std::uint32_t> loadHatchers(const std::filesystem::path& install) {
  std::ifstream f(install / "data" / "elements.data", std::ios::binary);
  auto npcs = readElementList(f, kNpcList.at, kNpcList.count, kNpcList.stride);
  std::vector<std::uint32_t> out;
  for (std::size_t r = 0; r < npcs.size(); r += kNpcList.stride)
    if (u32(npcs, r + kNpcServices) & kHatchService) out.push_back(u32(npcs, r));
  return out;
}

ShopTable loadShops(const std::filesystem::path& install) {
  std::ifstream f(install / "data" / "elements.data", std::ios::binary);
  auto sells = readElementList(f, kSells, kSellCount, kSellStride);
  auto npcs = readElementList(f, kNpcList.at, kNpcList.count, kNpcList.stride);
  std::map<std::uint32_t, std::vector<ShopGood>> services;
  for (std::size_t r = 0; r < sells.size(); r += kSellStride)
    for (std::size_t i = 0; i < kPages * kPageGoods; ++i) {
      auto at = r + kFirstPage + i / kPageGoods * kPageSize + kPageHeader + i % kPageGoods * kGoodSize;
      if (auto tid = u32(sells, at)) services[u32(sells, r)].push_back({tid, static_cast<int>(i)});
    }
  ShopTable out;
  for (std::size_t r = 0; r < npcs.size(); r += kNpcList.stride)
    if (auto s = services.find(u32(npcs, r + kNpcSell)); s != services.end()) out[u32(npcs, r)] = s->second;
  return out;
}

}  // namespace tcg::game
