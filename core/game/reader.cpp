#include "game/reader.h"

#include "game/offsets.h"  // generated

#include <cmath>
#include <unordered_set>

namespace tcg::game {

namespace off = tcg::offsets;

std::optional<HostState> GameReader::host() const {
  auto game = m_.u32(off::globals::game);
  if (!game || !*game) return std::nullopt;
  auto pm = m_.u32(*game + off::game::player_manager);
  if (!pm || !*pm) return std::nullopt;
  auto host = m_.u32(*pm + off::player_manager::host);
  auto world = m_.u32(*pm + off::player_manager::world);
  if (!host || !world || !*host || !*world) return std::nullopt;
  if (m_.u32(*host) != off::host::vtable) return std::nullopt;
  auto pos = m_.vec3(*host + off::host::position);
  if (!pos || !std::isfinite(pos->x) || !std::isfinite(pos->z)) return std::nullopt;
  return HostState{*host, *world, *pos};
}

std::optional<ActionState> GameReader::action(const HostState& h) const {
  auto am = m_.u32(h.host + off::host::action_manager);
  if (!am || !*am || m_.u32(*am) != off::action_manager::vtable) return std::nullopt;
  auto group = m_.u32(*am + off::action_manager::active_group);
  if (!group || *group > 2) return std::nullopt;
  std::uint32_t base = *group * off::action_manager::group_stride;
  auto vec = m_.u32(*am + off::action_manager::groups + base);
  auto count = m_.u32(*am + off::action_manager::group_counts + base);
  if (!vec || !count || *count < 1 || *count > 64) return std::nullopt;
  ActionState st;
  for (std::uint32_t i = 0; i < *count; ++i) {
    auto obj = m_.u32(*vec + 4 * i);
    if (!obj || !*obj) return std::nullopt;
    auto id = m_.u32(*obj + off::action::id);
    if (!id) return std::nullopt;
    if (*id == off::constants::action_id::gather) {
      auto active = m_.get<std::uint8_t>(*obj + off::action::gather_active);
      if (active && *active) {
        st.kind = ActionKind::Gathering;
        st.gatherTid = m_.u32(*obj + off::action::gather_tid).value_or(0);
        return st;
      }
    }
    if (*id == off::constants::action_id::move)
      st.kind = ActionKind::Moving;
    else if (*id != off::constants::action_id::idle && st.kind == ActionKind::Idle)
      st.kind = ActionKind::Busy;
  }
  return st;
}

std::optional<std::vector<Mine>> GameReader::mines(const HostState& h) const {
  auto man = m_.u32(h.world + off::world::matter_manager);
  if (!man || !*man || m_.u32(*man) != off::object_manager::vtable) return std::nullopt;
  auto buckets = m_.u32(*man + off::object_manager::buckets);
  auto count = m_.u32(*man + off::object_manager::bucket_count);
  if (!buckets || !count || *count < 1 || *count > 4096) return std::nullopt;
  std::vector<std::uint32_t> heads(*count);
  if (!m_.read(*buckets, std::as_writable_bytes(std::span(heads)))) return std::nullopt;
  std::vector<Mine> out;
  std::unordered_set<std::uint32_t> seen;
  for (auto node : heads) {
    while (node) {
      if (!seen.insert(node).second || seen.size() > 8192) return std::nullopt;  // changed mid-walk
      auto next = m_.u32(node + off::hash_node::next);
      auto obj = m_.u32(node + off::hash_node::object);
      auto key = m_.u32(node + off::hash_node::key);
      if (!next || !obj || !key) return std::nullopt;
      node = *next;
      if (!*obj || m_.u32(*obj + off::world_object::kind) != off::constants::object_kind::matter) continue;
      auto id = m_.u32(*obj + off::matter::id);
      auto tid = m_.u32(*obj + off::matter::tid);
      auto flag = m_.get<std::uint8_t>(*obj + off::matter::mine_flag);
      if (!id || !tid || !flag || *id != *key || *flag != 2) continue;
      const MineInfo* info = findMine(*tid);
      if (!info) continue;
      auto pos = m_.vec3(*obj + off::world_object::position);
      if (!pos) continue;
      out.push_back(Mine{*id, *tid, *pos, info});
    }
  }
  return out;
}

double distance2d(const Vec3& a, const Vec3& b) {
  double dx = a.x - b.x, dz = a.z - b.z;
  return std::sqrt(dx * dx + dz * dz);
}

double distance3d(const Vec3& a, const Vec3& b) {
  double dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

}  // namespace tcg::game
