#include "game/mobs.h"

#include "game/pck.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace tcg::game {

namespace {
namespace me = monster_essence;

template <typename T>
T at(std::span<const std::byte> b, std::size_t off) {
  T v{};
  std::memcpy(&v, b.data() + off, sizeof v);
  return v;
}

bool plausible(std::span<const std::byte> b, std::size_t rec) {
  if (rec + me::stride > b.size()) return false;
  auto id = at<std::uint32_t>(b, rec + me::id);
  auto size = at<float>(b, rec + me::size);
  auto level = at<std::int32_t>(b, rec + me::level);
  auto life = at<std::int32_t>(b, rec + me::life);
  auto aggr = at<std::uint32_t>(b, rec + me::aggressive);
  return id > 0 && id < 1'000'000 && size > 0.01f && size < 100.f && level >= 0 && level <= 200 && life > 0 && aggr <= 1;
}

bool listAt(std::span<const std::byte> b, std::size_t countOff) {
  if (countOff + 4 > b.size()) return false;
  auto count = at<std::uint32_t>(b, countOff);
  if (count < 100 || count > 50'000) return false;
  std::size_t first = countOff + 4;
  if (first + std::size_t{count} * me::stride > b.size()) return false;
  for (std::size_t i : {std::size_t{0}, std::size_t{1}, std::size_t{count / 2}, std::size_t{count - 1}})
    if (!plausible(b, first + i * me::stride)) return false;
  return true;
}

std::string trimNul(std::string s) {
  if (auto p = s.find('\0'); p != std::string::npos) s.resize(p);
  return s;
}
}  // namespace

std::string utf16leToUtf8(std::span<const std::byte> s) {
  std::string out;
  for (std::size_t i = 0; i + 1 < s.size(); i += 2) {
    std::uint32_t c = std::to_integer<std::uint32_t>(s[i]) | (std::to_integer<std::uint32_t>(s[i + 1]) << 8);
    if (c == 0) break;
    if (c >= 0xd800 && c < 0xdc00 && i + 3 < s.size()) {
      std::uint32_t lo = std::to_integer<std::uint32_t>(s[i + 2]) | (std::to_integer<std::uint32_t>(s[i + 3]) << 8);
      c = 0x10000 + ((c - 0xd800) << 10) + (lo - 0xdc00);
      i += 2;
    }
    if (c < 0x80) {
      out += static_cast<char>(c);
    } else if (c < 0x800) {
      out += static_cast<char>(0xc0 | (c >> 6));
      out += static_cast<char>(0x80 | (c & 0x3f));
    } else if (c < 0x10000) {
      out += static_cast<char>(0xe0 | (c >> 12));
      out += static_cast<char>(0x80 | ((c >> 6) & 0x3f));
      out += static_cast<char>(0x80 | (c & 0x3f));
    } else {
      out += static_cast<char>(0xf0 | (c >> 18));
      out += static_cast<char>(0x80 | ((c >> 12) & 0x3f));
      out += static_cast<char>(0x80 | ((c >> 6) & 0x3f));
      out += static_cast<char>(0x80 | (c & 0x3f));
    }
  }
  return out;
}

std::vector<MonsterTemplate> parseMonsterEssence(std::span<const std::byte> b) {
  std::size_t countOff = me::known_count_offset;
  if (!listAt(b, countOff)) {
    countOff = 0;
    for (std::size_t off = 6; off + 4 + me::stride < b.size(); ++off)
      if (plausible(b, off + 4) && listAt(b, off)) {
        countOff = off;
        break;
      }
    if (!countOff) return {};
  }
  auto count = at<std::uint32_t>(b, countOff);
  std::vector<MonsterTemplate> out;
  out.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    std::size_t r = countOff + 4 + i * me::stride;
    MonsterTemplate m;
    m.tid = at<std::uint32_t>(b, r + me::id);
    m.name = utf16leToUtf8(b.subspan(r + me::name, 64));
    m.element = utf16leToUtf8(b.subspan(r + me::element_text, 32));
    m.level = at<std::int32_t>(b, r + me::level);
    m.hp = at<std::int32_t>(b, r + me::life);
    m.exp = at<std::int32_t>(b, r + me::exp);
    m.spirit = at<std::int32_t>(b, r + me::spirit);
    m.damageMin = at<std::int32_t>(b, r + me::damage_min);
    m.damageMax = at<std::int32_t>(b, r + me::damage_max);
    m.aggressive = at<std::uint32_t>(b, r + me::aggressive) == 1;
    m.strategy = static_cast<int>(at<std::uint32_t>(b, r + me::strategy));
    m.attackRange = at<float>(b, r + me::attack_range);
    out.push_back(std::move(m));
  }
  return out;
}

std::vector<SpawnPoint> parseCoordData(std::string_view text) {
  std::vector<SpawnPoint> out;
  std::istringstream in{std::string(text)};
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#' || line.starts_with("//")) continue;
    std::istringstream ls(line);
    SpawnPoint p;
    std::string tid;
    if (!(ls >> tid >> p.map >> p.x >> p.y >> p.z)) continue;
    if (tid.empty() || tid.find_first_not_of("0123456789") != std::string::npos) continue;
    p.tid = static_cast<std::uint32_t>(std::stoul(tid));
    p.map = trimNul(p.map);
    out.push_back(std::move(p));
  }
  return out;
}

MobData loadMobData(const std::filesystem::path& install) {
  MobData d;
  std::ifstream f(install / "data" / "elements.data", std::ios::binary);
  if (!f) throw std::runtime_error("cannot open data/elements.data");
  std::vector<char> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  d.monsters = parseMonsterEssence(std::as_bytes(std::span(raw)));
  Pck pck(install / "configs.pck");
  const auto* e = pck.find("configs\\coord_data.txt");
  if (!e) throw std::runtime_error("configs.pck: configs\\coord_data.txt missing");
  auto bytes = pck.read(*e);
  d.spawns = parseCoordData(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
  return d;
}

std::unordered_map<std::uint32_t, MonsterRank> rankMonsters(const std::vector<MonsterTemplate>& monsters) {
  std::map<int, std::vector<int>> hpOf;
  for (const auto& m : monsters)
    if (m.hp > 0) hpOf[m.level].push_back(m.hp);
  std::map<int, double> median;
  for (auto& [level, v] : hpOf) {
    std::sort(v.begin(), v.end());
    median[level] = v.size() % 2 ? v[v.size() / 2] : (v[v.size() / 2 - 1] + v[v.size() / 2]) / 2.0;
  }
  std::unordered_map<std::uint32_t, MonsterRank> out;
  for (const auto& m : monsters) {
    auto it = median.find(m.level);
    double ratio = it != median.end() && it->second > 0 ? m.hp / it->second : 1;
    out[m.tid] = ratio >= 10 ? MonsterRank::Boss : ratio >= 2 ? MonsterRank::Elite : MonsterRank::Normal;
  }
  return out;
}

std::unordered_map<std::uint32_t, std::string> loadNpcNames(const std::filesystem::path& install) {
  constexpr std::size_t kCountAt = 0x175aed2, kStride = 0x370, kNameAt = 4, kNameBytes = 64;
  constexpr std::uint32_t kCount = 3591;  // another count: another Client build
  std::unordered_map<std::uint32_t, std::string> out;
  std::ifstream f(install / "data" / "elements.data", std::ios::binary);
  std::vector<std::byte> buf(4 + kStride * kCount);
  f.seekg(static_cast<std::streamoff>(kCountAt));
  f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
  std::uint32_t count = 0;
  std::memcpy(&count, buf.data(), 4);
  if (!f || count != kCount) return out;
  for (std::size_t i = 0; i < kCount; ++i) {
    auto rec = std::span<const std::byte>(buf).subspan(4 + i * kStride, kStride);
    std::uint32_t id = 0;
    std::memcpy(&id, rec.data(), 4);
    auto name = rec.subspan(kNameAt, kNameBytes);
    std::size_t len = 0;
    while (len + 1 < name.size() && (name[len] != std::byte{0} || name[len + 1] != std::byte{0})) len += 2;
    out[id] = utf16leToUtf8(name.first(len));
  }
  return out;
}

}  // namespace tcg::game
