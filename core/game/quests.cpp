#include "game/quests.h"

#include "game/mobs.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>

namespace tcg::game {

namespace off = offsets;
namespace k = offsets::constants::task;
namespace tt = offsets::task_template;

namespace {

std::string wideName(std::span<const std::byte> raw) {
  std::size_t len = 0;
  while (len + 1 < raw.size() && (raw[len] != std::byte{0} || raw[len + 1] != std::byte{0})) len += 2;
  return utf16leToUtf8(raw.first(len));
}

template <typename T>
T at(std::span<const std::byte> b, std::size_t o) {
  T v{};
  if (o + sizeof(T) <= b.size()) std::memcpy(&v, b.data() + o, sizeof(T));
  return v;
}

std::vector<QuestItem> readItems(const platform::Memory& m, std::uint32_t countAt, std::uint32_t listAt) {
  std::vector<QuestItem> out;
  auto n = m.u32(countAt).value_or(0), arr = m.u32(listAt).value_or(0);
  for (std::uint32_t j = 0; arr && j < n && j < 8; ++j) {
    auto tid = m.u32(arr + j * k::item_size + k::item_tid).value_or(0);
    if (tid) out.push_back({tid, static_cast<int>(m.u32(arr + j * k::item_size + k::item_wanted).value_or(0))});
  }
  return out;
}

std::vector<std::uint32_t> readMonsterTids(const platform::Memory& m, std::uint32_t templ) {
  std::vector<std::uint32_t> out;
  auto n = m.u32(templ + tt::monster_count).value_or(0), arr = m.u32(templ + tt::monsters).value_or(0);
  for (std::uint32_t j = 0; arr && j < n && j < 8; ++j)
    if (auto tid = m.u32(arr + j * k::monster_size); tid && *tid) out.push_back(*tid);
  return out;
}

}  // namespace

std::optional<std::uint32_t> taskInterface(const platform::Memory& m, std::uint32_t host) {
  auto ti = m.u32(host + off::host::task_interface);
  if (!ti || !*ti || m.u32(*ti) != off::task_interface::vtable) return std::nullopt;
  return ti;
}

std::optional<std::vector<ActiveQuest>> readActiveQuests(const platform::Memory& m, std::uint32_t host) {
  auto ti = taskInterface(m, host);
  if (!ti) return std::nullopt;
  auto list = m.u32(*ti + off::task_interface::active_list);
  if (!list || !*list) return std::nullopt;
  auto count = m.get<std::uint8_t>(*list);
  if (!count) return std::nullopt;
  std::vector<ActiveQuest> out;
  for (std::uint32_t i = 0; i < *count; ++i) {
    std::array<std::byte, k::active_size> e{};
    if (!m.read(*list + k::active_entries + i * k::active_size, e)) return std::nullopt;
    std::span<const std::byte> es(e);
    ActiveQuest q;
    q.id = at<std::uint16_t>(es, k::active_id);
    auto parent = at<std::uint8_t>(es, k::active_parent), child = at<std::uint8_t>(es, k::active_child);
    q.parent = parent == 0xff ? -1 : parent;
    q.child = child == 0xff ? -1 : child;
    q.templ = at<std::uint32_t>(es, k::active_template);
    if (q.templ && m.u32(q.templ) == off::task_template::vtable && m.u32(q.templ + tt::id) == q.id) {
      std::array<std::byte, 60> name{};
      if (m.read(q.templ + tt::name, name)) q.name = wideName(name);
      q.giverNpc = m.u32(q.templ + tt::giver_npc).value_or(0);
      q.deliverNpc = m.u32(q.templ + tt::deliver_npc).value_or(0);
      q.method = static_cast<int>(m.u32(q.templ + tt::method).value_or(0));
      q.levelMin = static_cast<int>(m.u32(q.templ + tt::level_min).value_or(0));
      q.levelMax = static_cast<int>(m.u32(q.templ + tt::level_max).value_or(0));
      q.acceptTime = at<std::uint32_t>(es, k::active_accept_time);
      q.waitSeconds = static_cast<int>(m.u32(q.templ + tt::wait_seconds).value_or(0));
      auto n = m.u32(q.templ + tt::monster_count).value_or(0);
      auto arr = m.u32(q.templ + tt::monsters).value_or(0);
      for (std::uint32_t j = 0; arr && j < n && j < 8; ++j) {
        std::array<std::byte, k::monster_size> mw{};
        if (!m.read(arr + j * k::monster_size, mw)) break;
        std::span<const std::byte> ms(mw);
        QuestMonster qm;
        qm.tid = at<std::uint32_t>(ms, 0);
        qm.wanted = static_cast<int>(at<std::uint32_t>(ms, 4));
        qm.dropItem = at<std::uint32_t>(ms, 8);
        qm.dropWanted = static_cast<int>(at<std::uint32_t>(ms, 12));
        if (k::active_kills + 2 * (j + 1) <= k::active_size) qm.killed = at<std::uint16_t>(es, k::active_kills + 2 * j);
        q.monsters.push_back(qm);
      }
      if (q.method == k::method_collect) q.items = readItems(m, q.templ + tt::item_count, q.templ + tt::items);
      if (q.method == k::method_reach) {
        q.siteMap = static_cast<int>(m.u32(q.templ + tt::site_map).value_or(0));
        auto sn = m.u32(q.templ + tt::site_count).value_or(0), sa = m.u32(q.templ + tt::sites).value_or(0);
        for (std::uint32_t j = 0; sa && j < sn && j < 8; ++j)
          if (auto box = m.get<QuestSite>(sa + j * k::site_size)) q.sites.push_back(*box);
      }
    }
    out.push_back(std::move(q));
  }
  return out;
}

std::optional<std::set<std::uint32_t>> readFinishedQuests(const platform::Memory& m, std::uint32_t host) {
  auto ti = taskInterface(m, host);
  if (!ti) return std::nullopt;
  auto list = m.u32(*ti + off::task_interface::finished_list);
  if (!list || !*list) return std::nullopt;
  auto count = m.get<std::uint16_t>(*list);
  if (!count || *count > 0x4000 / k::finished_size) return std::nullopt;
  std::vector<std::uint32_t> raw(*count);
  if (!m.read(*list + k::finished_entries, std::as_writable_bytes(std::span(raw)))) return std::nullopt;
  std::set<std::uint32_t> ids;
  for (auto v : raw) ids.insert(v & 0xffffu);
  return ids;
}

std::optional<std::uint32_t> taskTemplate(const platform::Memory& m, std::uint32_t id) {
  auto game = m.u32(off::globals::game);
  if (!game || !*game) return std::nullopt;
  auto man = m.u32(*game + off::game::task_manager);
  if (!man || !*man) return std::nullopt;
  auto buckets = m.u32(*man + off::task_manager::buckets);
  auto n = m.u32(*man + off::task_manager::bucket_count);
  if (!buckets || !*buckets || !n || !*n) return std::nullopt;
  auto node = m.u32(*buckets + 4 * (id % *n));
  for (int hops = 0; node && *node && hops < 64; ++hops) {
    if (m.u32(*node + k::node_id) == id) {
      auto t = m.u32(*node + k::node_template);
      if (t && *t && m.u32(*t) == off::task_template::vtable && m.u32(*t + tt::id) == id) return t;
      return std::nullopt;
    }
    node = m.u32(*node + k::node_next);
  }
  return std::nullopt;
}

int fillTaskFacts(const platform::Memory& m, std::vector<TaskInfo>& tasks) {
  int found = 0;
  for (auto& t : tasks) {
    auto tp = taskTemplate(m, t.id);
    if (!tp) continue;
    ++found;
    // The best award the task can give (0x922de0 picks one by time ratio or item count).
    t.exp = t.gold = 0;
    auto take = [&](std::uint32_t aw) {
      t.exp = std::max(t.exp, static_cast<int>(m.u32(aw + k::award_exp).value_or(0)));
      t.gold = std::max(t.gold, static_cast<int>(m.u32(aw + k::award_gold).value_or(0)));
    };
    auto type = m.u32(*tp + tt::award_type).value_or(0);
    if (type == k::award_type_ratio || type == k::award_type_item) {
      auto list = m.u32(*tp + (type == k::award_type_ratio ? tt::award_by_ratio : tt::award_by_item)).value_or(0);
      auto n = list ? m.u32(list).value_or(0) : 0;
      auto arr = list ? m.u32(list + (type == k::award_type_ratio ? k::award_ratio_list : k::award_item_list)).value_or(0) : 0;
      for (std::uint32_t j = 0; arr && j < n && j < 5; ++j) take(arr + j * k::award_size);
    } else if (auto aw = m.u32(*tp + tt::award_success); aw && *aw) {
      take(*aw);
    }
    t.waitSeconds = static_cast<int>(m.u32(*tp + tt::wait_seconds).value_or(0));
    t.monsterTids = readMonsterTids(m, *tp);
    t.premises.clear();
    auto np = m.u32(*tp + tt::premise_count).value_or(0);
    for (std::uint32_t j = 0; j < np && j < 20; ++j)
      if (auto id = m.u32(*tp + tt::premises + 4 * j); id && *id) t.premises.push_back(*id);
    t.needed = readItems(m, *tp + tt::need_count, *tp + tt::need_items);
    t.items = readItems(m, *tp + tt::item_count, *tp + tt::items);
    t.given = readItems(m, *tp + tt::given_count, *tp + tt::given_items);
    t.steps.clear();
    // A container may nest containers (TK 8815 -> 8837..8841 -> boxes/mobs/wait). Flatten the
    // descendant steps so the planner sees every kill, delivery, site and wait task.
    auto walk = [&](auto&& self, std::uint32_t parent, int depth) -> void {
      if (depth > 4) return;
      for (auto child = m.u32(parent + tt::first_child).value_or(0); child && t.steps.size() < 64 && m.u32(child) == tt::vtable;
           child = m.u32(child + tt::next_sibling).value_or(0)) {
        SubTask s;
        s.id = m.u32(child + tt::id).value_or(0);
        s.deliverNpc = m.u32(child + tt::deliver_npc).value_or(0);
        s.method = static_cast<int>(m.u32(child + tt::method).value_or(0));
        s.timeLimitS = static_cast<int>(m.u32(child + tt::time_limit).value_or(0));
        s.waitSeconds = static_cast<int>(m.u32(child + tt::wait_seconds).value_or(0));
        s.siteMap = static_cast<int>(m.u32(child + tt::site_map).value_or(0));
        s.site = m.u32(child + tt::site_count).value_or(0) > 0;
        s.monsterTids = readMonsterTids(m, child);
        s.items = readItems(m, child + tt::item_count, child + tt::items);
        t.monsterTids.insert(t.monsterTids.end(), s.monsterTids.begin(), s.monsterTids.end());
        t.steps.push_back(std::move(s));
        self(self, child, depth + 1);
      }
    };
    walk(walk, *tp, 0);
  }
  return found;
}

std::vector<TaskInfo> parseTaskFile(std::span<const std::byte> file) {
  constexpr std::size_t kFixed = 0x436;
  constexpr std::uint32_t kMagic = 0x93858361, kVersion = 0x7c;
  // Fixed block = template + 4 (re/notes/quests.md).
  auto fo = [](std::uint32_t templateOffset) { return templateOffset - 4; };
  std::vector<TaskInfo> out;
  if (file.size() < 12 || at<std::uint32_t>(file, 0) != kMagic || at<std::uint32_t>(file, 4) != kVersion) return out;
  auto n = at<std::uint32_t>(file, 8);
  if (12 + static_cast<std::size_t>(n) * 4 > file.size()) return out;
  for (std::uint32_t i = 0; i < n; ++i) {
    auto o = at<std::uint32_t>(file, 12 + 4 * i);
    if (o + kFixed > file.size()) continue;
    auto f = file.subspan(o, kFixed);
    TaskInfo t;
    t.id = at<std::uint32_t>(f, fo(tt::id));
    std::array<std::byte, 60> name{};
    auto key = static_cast<std::uint16_t>(t.id & 0xffff);
    for (std::size_t c = 0; c < 30; ++c) {
      auto w = static_cast<std::uint16_t>(at<std::uint16_t>(f, fo(tt::name) + 2 * c) ^ key);
      std::memcpy(name.data() + 2 * c, &w, 2);
    }
    t.name = wideName(name);
    t.giverNpc = at<std::uint32_t>(f, fo(tt::giver_npc));
    t.deliverNpc = at<std::uint32_t>(f, fo(tt::deliver_npc));
    t.method = static_cast<int>(at<std::uint32_t>(f, fo(tt::method)));
    t.levelMin = static_cast<int>(at<std::uint32_t>(f, fo(tt::level_min)));
    t.levelMax = static_cast<int>(at<std::uint32_t>(f, fo(tt::level_max)));
    t.monsterCount = static_cast<int>(at<std::uint32_t>(f, fo(tt::monster_count)));
    t.timeLimitS = static_cast<int>(at<std::uint32_t>(f, fo(tt::time_limit)));
    t.teamMembers = static_cast<int>(at<std::uint32_t>(f, fo(tt::team_members)));
    out.push_back(std::move(t));
  }
  return out;
}

std::vector<TaskInfo> loadTaskFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  std::vector<std::byte> buf(std::filesystem::file_size(path));
  in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
  return parseTaskFile(buf);
}

}  // namespace tcg::game
