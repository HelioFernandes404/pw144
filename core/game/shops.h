#pragma once
// What service NPCs sell: NPC_ESSENCE +0x2e4 (sell service) and the sell service list of
// data/elements.data (re/notes/items.md, "NPC shops").
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <vector>

namespace tcg::game {

struct ShopGood {
  std::uint32_t tid = 0;
  int index = 0;  // page * 32 + position: what the buy packet carries
};
using ShopTable = std::unordered_map<std::uint32_t, std::vector<ShopGood>>;  // by NPC tid

// A list of elements.data: its records, empty when the count found at `at` is not `count`.
std::vector<char> readElementList(std::ifstream& f, std::size_t at, std::uint32_t count, std::size_t stride);
struct ElementList {
  std::size_t at;
  std::uint32_t count;
  std::size_t stride;
};
inline constexpr ElementList kNpcList{0x175aed2, 3591, 0x370};  // NPC_ESSENCE

// NPCs that hatch pet eggs (re/notes/pet.md). Empty when the file is another Client build.
std::vector<std::uint32_t> loadHatchers(const std::filesystem::path& install);

// Empty when the file is another Client build.
ShopTable loadShops(const std::filesystem::path& install);

}  // namespace tcg::game
