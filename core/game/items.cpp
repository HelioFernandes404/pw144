#include "game/items.h"

#include "game/mobs.h"

#include <cstring>
#include <fstream>
#include <map>
#include <span>
#include <vector>

namespace tcg::game {

namespace {

struct List {
  std::size_t at;       // its u32 count
  std::uint32_t count;  // checked: another count is another Client build
  std::size_t stride, name;
  std::size_t price = 0;                                        // 0: not known
  std::size_t str = 0, agi = 0, intel = 0, vit = 0, level = 0;  // to wear it; 0: no such field
  std::size_t classes = 0;
};
constexpr List kLists[] = {
    {0x40540, 2331, 0x590, 0xc, 0x2a8, 0x250, 0x254, 0x258, 0x25c, 0x264, 0x260},   // weapons
    {0x36b220, 2152, 0x46c, 0xc, 0x1f0, 0x174, 0x178, 0x17c, 0x180, 0x188, 0x184},  // armour
    {0x5be118, 886, 0x494, 0xc, 0x24c, 0, 0, 0, 0, 0x1e4, 0x1e0},                   // accessories
    {0x6bc000, 155, 0x178, 0xc, 0x168},                                             // potions
    {0x6cc30c, 1014, 0x170, 0xc, 0x150},                                            // materials
    {0x727580, 62, 0x16c, 8, 0x150},                                                // attack amulets
    {0x72ce38, 28, 0x270, 8},                                                       // defence amulets
    {0x73186a, 1297, 0x15c, 8},                                                     // skill books
    {0x8123c2, 27, 0x160, 4, 0x150},                                                // scrolls, coins
    {0x881ff2, 58, 0x37c, 8},                                                       // arrows
    {0x88eade, 27, 0x154, 8, 0x148},                                                // quivers
    {0x89109e, 161, 0x1dc, 8},                                                      // stones
    {0x2b8abfc, 19, 0x75c, 4},                                                      // pet eggs
    {0x2b937d4, 16, 0x168, 4, 0x158},                                               // pet food
};
constexpr std::size_t kNameBytes = 64;
// Armour and accessory kinds: {u32 id, wchar[32] name, u32 equip mask}; an item names its kind at +8.
constexpr List kKinds[] = {{0x36ad54, 17, 0x48, 4}, {0x5bded4, 8, 0x48, 4}};
constexpr std::size_t kKindOf = 8, kKindMask = 0x44;
constexpr std::uint32_t kWeaponMask = 1;

std::uint32_t u32(std::span<const std::byte> rec, std::size_t at) {
  std::uint32_t v = 0;
  std::memcpy(&v, rec.data() + at, 4);
  return v;
}

int number(std::span<const std::byte> rec, std::size_t at) { return at ? static_cast<int>(u32(rec, at)) : 0; }

std::vector<std::byte> readList(std::ifstream& f, const List& l) {
  std::vector<std::byte> buf(4 + l.stride * l.count);
  f.seekg(static_cast<std::streamoff>(l.at));
  if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) return {};
  if (u32(buf, 0) != l.count) return {};
  buf.erase(buf.begin(), buf.begin() + 4);
  return buf;
}

std::string nameAt(std::span<const std::byte> rec, std::size_t at) {
  auto name = rec.subspan(at, kNameBytes);
  std::size_t len = 0;
  while (len + 1 < name.size() && (name[len] != std::byte{0} || name[len + 1] != std::byte{0})) len += 2;
  return utf16leToUtf8(name.first(len));
}

}  // namespace

ItemTable loadItems(const std::filesystem::path& install) {
  ItemTable out;
  std::ifstream f(install / "data" / "elements.data", std::ios::binary);
  std::map<std::uint32_t, std::uint32_t> masks;
  for (const auto& l : kKinds) {
    auto buf = readList(f, l);
    for (std::size_t o = 0; o < buf.size(); o += l.stride) {
      auto rec = std::span<const std::byte>(buf).subspan(o, l.stride);
      masks[u32(rec, 0)] = u32(rec, kKindMask);
    }
  }
  for (const auto& l : kLists) {
    auto buf = readList(f, l);
    if (buf.empty()) return {};
    for (std::size_t o = 0; o < buf.size(); o += l.stride) {
      auto rec = std::span<const std::byte>(buf).subspan(o, l.stride);
      ItemInfo i{nameAt(rec, l.name), number(rec, l.price), 0, 0, 0, 0, 0, 0, 0};
      if (i.name.empty()) continue;
      if (l.classes) {
        auto kind = masks.find(u32(rec, kKindOf));
        i.equipMask = &l == &kLists[0] ? kWeaponMask : kind == masks.end() ? 0 : kind->second;
        i.classMask = u32(rec, l.classes);
        i.level = number(rec, l.level);
        i.str = number(rec, l.str), i.agi = number(rec, l.agi);
        i.intel = number(rec, l.intel), i.vit = number(rec, l.vit);
      }
      out.try_emplace(u32(rec, 0), std::move(i));
    }
  }
  return out;
}

}  // namespace tcg::game
