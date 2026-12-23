#pragma once
// Items by tid, from the lists of data/elements.data whose place is known (re/symbols.toml files.items):
// name, NPC shop price, where they are worn and what wearing them needs. Items of other lists
// (mounts, wings, boxes...): absent.
#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>

namespace tcg::game {

struct ItemInfo {
  std::string name;
  int price = 0;                // what an NPC shop asks; 0: unknown
  std::uint32_t equipMask = 0;  // bit n: worn in equipment slot n
  std::uint32_t classMask = 0;  // bit n: class n may wear it
  int level = 0, str = 0, agi = 0, intel = 0, vit = 0;
};
using ItemTable = std::unordered_map<std::uint32_t, ItemInfo>;

ItemTable loadItems(const std::filesystem::path& install);

}  // namespace tcg::game
