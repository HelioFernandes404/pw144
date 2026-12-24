#include "game/reader.h"

#include "game/mobs.h"
#include "game/offsets.h"  // generated

#include <array>
#include <span>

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

std::optional<Motion> GameReader::motion(const HostState& h) const {
  auto mode = m_.get<std::int32_t>(h.host + off::host::move_mode);
  auto env = m_.get<std::int32_t>(h.host + off::host::move_env);
  auto ground = m_.get<float>(h.host + off::host::ground_height);
  if (!mode || !env || !ground) return std::nullopt;
  return Motion{*mode, *env, *ground};
}

std::optional<Mount> GameReader::mount(const HostState& h) const {
  namespace pc = off::pet_corral;
  namespace pd = off::pet_data;
  constexpr std::uint32_t kSlots = 21;
  constexpr std::int32_t kMountKind = 0;
  auto corral = m_.u32(h.host + off::host::pet_corral);
  if (!corral || !*corral || m_.u32(*corral) != pc::vtable) return std::nullopt;
  for (std::uint32_t i = 0; i < kSlots; ++i) {
    auto pet = m_.u32(*corral + pc::slots + 4 * i);
    if (!pet || !*pet || m_.u32(*pet) != pd::vtable || m_.get<std::int32_t>(*pet + pd::kind) != kMountKind) continue;
    auto species = m_.u32(*pet + pd::species);
    auto loyalty = m_.get<std::int32_t>(*pet + pd::loyalty), hunger = m_.get<std::int32_t>(*pet + pd::hunger);
    auto level = m_.get<std::int32_t>(*pet + pd::level);
    auto hp = m_.get<float>(*pet + pd::hp_ratio);
    auto riding = m_.u32(h.host + off::host::riding);
    if (!species || !loyalty || !hunger || !level || !hp || !riding) return std::nullopt;
    Mount out{static_cast<int>(i), *species, "", *loyalty, *level, *hunger, *hp > 0, *riding != 0, 0};
    out.foodCooldownMs = m_.get<std::int32_t>(h.host + off::host::item_cooldown_pet_food).value_or(0);
    if (auto text = m_.u32(*pet + pd::name); text && *text) {
      std::array<std::byte, 64> raw{};
      auto len = m_.get<std::int32_t>(*text - 8);
      if (len && *len > 0 && *len <= 32 && m_.read(*text, std::span(raw).first(static_cast<std::size_t>(*len) * 2)))
        out.name = utf16leToUtf8(std::span<const std::byte>(raw).first(static_cast<std::size_t>(*len) * 2));
    }
    return out;
  }
  return std::nullopt;
}

std::optional<PetCorral> GameReader::petCorral(const HostState& h) const {
  namespace pc = off::pet_corral;
  constexpr int kSlots = 21;
  auto corral = m_.u32(h.host + off::host::pet_corral);
  if (!corral || !*corral || m_.u32(*corral) != pc::vtable) return std::nullopt;
  auto open = m_.get<std::int32_t>(*corral + pc::capacity);
  std::array<std::uint32_t, kSlots> pets{};
  if (!open || *open < 0 || *open > kSlots || !m_.read(*corral + pc::slots, std::as_writable_bytes(std::span(pets))))
    return std::nullopt;
  PetCorral out{*open, {}};
  for (int i = 0; i < *open; ++i)
    if (pets[static_cast<std::size_t>(i)]) out.taken.push_back(i);
  return out;
}

std::optional<float> GameReader::flySpeed(const HostState& h) const {
  auto v = m_.get<float>(h.host + off::host::fly_speed);
  return v && *v > 0.5F && *v < 50 ? v : std::nullopt;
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

std::optional<MoveOrder> GameReader::moveOrder(const HostState& h) const {
  auto am = m_.u32(h.host + off::host::action_manager);
  if (!am || !*am || m_.u32(*am) != off::action_manager::vtable) return std::nullopt;
  auto group = m_.u32(*am + off::action_manager::active_group);
  if (!group || *group > 2) return std::nullopt;
  std::uint32_t base = *group * off::action_manager::group_stride;
  auto vec = m_.u32(*am + off::action_manager::groups + base);
  auto count = m_.u32(*am + off::action_manager::group_counts + base);
  if (!vec || !count || *count > 64) return std::nullopt;
  for (std::uint32_t i = 0; i < *count; ++i) {
    auto work = m_.u32(*vec + 4 * i);
    if (!work || !*work || m_.u32(*work) != off::move_work::vtable) continue;
    auto kind = m_.u32(*work + off::move_work::kind);
    auto to = m_.get<Vec3>(*work + off::move_work::destination);
    if (kind && to) return MoveOrder{static_cast<int>(*kind), *to};
  }
  return std::nullopt;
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

std::optional<std::vector<OtherPlayer>> GameReader::players(const HostState& h) const {
  auto man = m_.u32(h.world + off::world::player_manager);
  if (!man || !*man || m_.u32(*man) != off::else_player_manager::vtable) return std::nullopt;
  auto buckets = m_.u32(*man + off::else_player_manager::buckets);
  auto count = m_.u32(*man + off::else_player_manager::bucket_count);
  if (!buckets || !count || *count < 1 || *count > 4096) return std::nullopt;
  std::vector<std::uint32_t> heads(*count);
  if (!m_.read(*buckets, std::as_writable_bytes(std::span(heads)))) return std::nullopt;
  std::vector<OtherPlayer> out;
  std::unordered_set<std::uint32_t> seen;
  for (auto node : heads) {
    while (node) {
      if (!seen.insert(node).second || seen.size() > 8192) return std::nullopt;  // changed mid-walk
      auto next = m_.u32(node + off::hash_node::next);
      auto obj = m_.u32(node + off::hash_node::object);
      auto key = m_.u32(node + off::hash_node::key);
      if (!next || !obj || !key) return std::nullopt;
      node = *next;
      if (!*obj || m_.u32(*obj) != off::else_player::vtable) continue;
      auto id = m_.u32(*obj + off::else_player::id);
      auto pos = m_.vec3(*obj + off::world_object::position);
      if (!id || !pos || *id != *key || std::isnan(pos->x)) continue;
      out.push_back(OtherPlayer{*id, *pos, m_.u32(*obj + off::else_player::selected_target).value_or(0)});
    }
  }
  return out;
}

std::optional<std::vector<GroundItem>> GameReader::groundItems(const HostState& h) const {
  auto man = m_.u32(h.world + off::world::matter_manager);
  if (!man || !*man || m_.u32(*man) != off::object_manager::vtable) return std::nullopt;
  auto buckets = m_.u32(*man + off::object_manager::buckets);
  auto count = m_.u32(*man + off::object_manager::bucket_count);
  if (!buckets || !count || *count < 1 || *count > 4096) return std::nullopt;
  std::vector<std::uint32_t> heads(*count);
  if (!m_.read(*buckets, std::as_writable_bytes(std::span(heads)))) return std::nullopt;
  std::vector<GroundItem> out;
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
      if (!id || !tid || !flag || *id != *key || *flag != off::constants::matter_flag::ground_item) continue;
      auto pos = m_.vec3(*obj + off::world_object::position);
      if (!pos || std::isnan(pos->x)) continue;
      out.push_back(GroundItem{*id, *tid, *pos});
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

namespace hv {
// The dead bit stays "hypothesis" in re/symbols.toml until seen live on a death; kept here,
// validated by range checks, until then. Sitting (bit 5) was seen live.
constexpr std::uint32_t cur_hp = offsets::host::cur_hp, cur_mp = offsets::host::cur_mp;
constexpr std::uint32_t max_hp = offsets::host::max_hp, max_mp = offsets::host::max_mp;
constexpr std::uint32_t state = 0x764, dead_bit = 0x80, sitting_bit = 0x20;
constexpr std::uint32_t pack = offsets::host::pack, pack_vtable = offsets::inventory::vtable,
                        pack_items = offsets::inventory::items, pack_size = offsets::inventory::size;
}  // namespace hv

std::optional<Vitals> GameReader::vitals(const HostState& host) const {
  auto hp = m_.get<std::int32_t>(host.host + hv::cur_hp);
  auto maxHp = m_.get<std::int32_t>(host.host + hv::max_hp);
  auto mp = m_.get<std::int32_t>(host.host + hv::cur_mp);
  auto maxMp = m_.get<std::int32_t>(host.host + hv::max_mp);
  auto state = m_.u32(host.host + hv::state);
  if (!hp || !maxHp || !mp || !maxMp || !state) return std::nullopt;
  if (*maxHp <= 0 || *hp < 0 || *hp > *maxHp) return std::nullopt;  // layout changed
  return Vitals{*hp, *maxHp, *mp, *maxMp, (*state & hv::dead_bit) != 0, (*state & hv::sitting_bit) != 0};
}

std::optional<RushFly> GameReader::rushFly(const HostState& h) const {
  constexpr std::uint32_t kFlyerSlot = 12, kFlying = 0x10;
  auto state = m_.u32(h.host + hv::state);
  auto on = m_.get<std::uint8_t>(h.host + off::host::rush_fly);
  auto speed = m_.get<float>(h.host + off::host::fly_speed);
  auto cooldown = m_.get<std::int32_t>(h.host + off::host::rush_cooldown);
  auto pack = m_.u32(h.host + off::host::equip_pack);
  if (!state || !on || !speed || !cooldown || !pack || !*pack || m_.u32(*pack) != hv::pack_vtable) return std::nullopt;
  auto items = m_.u32(*pack + hv::pack_items);
  auto size = m_.get<std::int32_t>(*pack + hv::pack_size);
  if (!items || !*items || !size || *size <= static_cast<std::int32_t>(kFlyerSlot)) return std::nullopt;
  auto flyer = m_.u32(*items + 4 * kFlyerSlot);
  if (!flyer || !*flyer) return std::nullopt;
  auto charge = m_.get<std::int32_t>(*flyer + off::item::fly_charge_ms);
  auto most = m_.get<std::int32_t>(*flyer + off::item::fly_charge_max);
  if (!charge || !most || *most <= 0) return std::nullopt;
  return RushFly{(*state & kFlying) != 0, *on != 0, *speed, *cooldown, *charge, *most};
}

std::optional<InventorySpace> GameReader::inventory(const HostState& host) const {
  auto pack = m_.u32(host.host + hv::pack);
  if (!pack || !*pack || m_.u32(*pack) != hv::pack_vtable) return std::nullopt;
  auto items = m_.u32(*pack + hv::pack_items);
  auto size = m_.get<std::int32_t>(*pack + hv::pack_size);
  if (!items || !size || *size <= 0 || *size > 256) return std::nullopt;
  std::vector<std::uint32_t> slots(static_cast<std::size_t>(*size));
  if (!m_.read(*items, std::as_writable_bytes(std::span(slots)))) return std::nullopt;
  InventorySpace inv{*size, 0};
  for (auto s : slots)
    if (s == 0) ++inv.free;
  return inv;
}

std::optional<PetEgg> GameReader::petEgg(const HostState& h, int bagSlot) const {
  namespace pe = off::pet_egg;
  auto pack = m_.u32(h.host + hv::pack);
  if (!pack || !*pack || m_.u32(*pack) != hv::pack_vtable) return std::nullopt;
  auto items = m_.u32(*pack + hv::pack_items);
  auto size = m_.get<std::int32_t>(*pack + hv::pack_size);
  if (!items || !size || bagSlot < 0 || bagSlot >= *size) return std::nullopt;
  auto egg = m_.u32(*items + 4 * static_cast<std::uint32_t>(bagSlot));
  if (!egg || !*egg || m_.u32(*egg) != pe::vtable) return std::nullopt;
  auto level = m_.get<std::int32_t>(*egg + pe::level);
  auto pet = m_.get<std::int16_t>(*egg + pe::pet_level);
  auto classes = m_.u32(*egg + pe::class_mask);
  auto rec = m_.u32(*egg + pe::record);
  if (!level || !pet || !classes || !rec || !*rec) return std::nullopt;
  auto species = m_.u32(*rec + off::pet_egg_record::species);
  auto cost = m_.get<std::int32_t>(*rec + off::pet_egg_record::hatch_cost);
  if (!species || !cost) return std::nullopt;
  return PetEgg{*species, std::max(*level, static_cast<int>(*pet)), *classes, *cost};
}

std::optional<std::vector<InventoryItem>> GameReader::items(const HostState& host) const {
  return packItems(host.host + hv::pack);
}

std::optional<std::vector<InventoryItem>> GameReader::equipment(const HostState& host) const {
  return packItems(host.host + offsets::host::equip_pack);
}

std::optional<std::vector<InventoryItem>> GameReader::taskItems(const HostState& host) const {
  return packItems(host.host + offsets::host::task_pack);
}

std::optional<std::vector<InventoryItem>> GameReader::packItems(std::uint32_t packPtr) const {
  auto pack = m_.u32(packPtr);
  if (!pack || !*pack || m_.u32(*pack) != hv::pack_vtable) return std::nullopt;
  auto items = m_.u32(*pack + hv::pack_items);
  auto size = m_.get<std::int32_t>(*pack + hv::pack_size);
  if (!items || !size || *size <= 0 || *size > 256) return std::nullopt;
  std::vector<std::uint32_t> slots(static_cast<std::size_t>(*size));
  if (!m_.read(*items, std::as_writable_bytes(std::span(slots)))) return std::nullopt;
  std::vector<InventoryItem> out;
  for (std::size_t i = 0; i < slots.size(); ++i) {
    if (!slots[i]) continue;
    auto tid = m_.u32(slots[i] + offsets::item::tid);
    auto count = m_.get<std::int32_t>(slots[i] + offsets::item::count);
    if (!tid || !count || *count < 1) continue;
    out.push_back(InventoryItem{static_cast<int>(i), *tid, *count, m_.u32(slots[i] + offsets::item::equip_mask).value_or(0)});
  }
  return out;
}

namespace {

std::optional<std::vector<BoothItem>> dealItems(const platform::Memory& m, std::uint32_t packPtr) {
  namespace di = off::deal_inventory;
  auto pack = m.u32(packPtr);
  if (!pack || !*pack || m.u32(*pack) != di::vtable) return std::nullopt;
  auto items = m.u32(*pack + di::items);
  auto info = m.u32(*pack + di::info);
  auto size = m.get<std::int32_t>(*pack + di::size);
  if (!items || !info || !size || *size < 0 || *size > 64) return std::nullopt;
  std::vector<BoothItem> out;
  for (int i = 0; i < *size; ++i) {
    auto item = m.u32(*items + 4 * static_cast<std::uint32_t>(i));
    if (!item || !*item) continue;
    auto tid = m.u32(*item + off::item::tid);
    auto count = m.get<std::int32_t>(*item + off::item::count);
    auto price = m.get<std::int32_t>(*item + off::item::price);
    auto origin = m.get<std::int32_t>(*info + 16 * static_cast<std::uint32_t>(i));
    if (!tid || !count || !price || !origin || *count < 1) continue;
    out.push_back({*origin, *tid, *count, *price});
  }
  return out;
}

}  // namespace

std::optional<Booth> GameReader::otherBooth(const HostState& host) const {
  auto selling = dealItems(m_, host.host + off::host::other_booth_sell_pack);
  auto buying = dealItems(m_, host.host + off::host::other_booth_buy_pack);
  if (!selling || !buying) return std::nullopt;
  return Booth{std::move(*selling), std::move(*buying)};
}

std::optional<std::uint32_t> GameReader::boothCrc(const HostState& host) const {
  return m_.u32(host.host + off::host::booth_crc);
}

std::optional<Character> GameReader::character(const HostState& host) const {
  namespace h = off::host;
  Character c;
  auto id = m_.u32(host.host + h::id);
  auto target = m_.u32(host.host + h::selected_target);
  auto level = m_.get<std::int32_t>(host.host + h::level);
  auto exp = m_.get<std::int32_t>(host.host + h::exp);
  auto points = m_.get<std::int32_t>(host.host + h::unspent_points);
  auto vit = m_.get<std::int32_t>(host.host + h::vit);
  auto in = m_.get<std::int32_t>(host.host + h::int_);
  auto str = m_.get<std::int32_t>(host.host + h::str_);
  auto agi = m_.get<std::int32_t>(host.host + h::agi);
  if (!id || !target || !level || !exp || !points || !vit || !in || !str || !agi) return std::nullopt;
  if (*level < 1 || *level > 150 || *points < 0 || *points > 1000) return std::nullopt;  // layout changed
  c.id = *id;
  c.selectedTarget = *target;
  c.level = *level;
  c.exp = *exp;
  c.unspentPoints = *points;
  c.vit = *vit;
  c.intel = *in;
  c.str = *str;
  c.agi = *agi;
  c.classId = m_.get<std::int32_t>(host.host + h::profession).value_or(-1);
  c.spirit = m_.get<std::int32_t>(host.host + h::spirit).value_or(0);
  c.cultivation = m_.get<std::int32_t>(host.host + h::cultivation).value_or(0);
  return c;
}

std::string GameReader::playerName(std::uint32_t id) const {
  namespace pm = off::player_manager;
  constexpr int kMaxChain = 200;
  constexpr std::int32_t kMaxName = 32;
  auto game = m_.u32(off::globals::game);
  auto players = game && *game ? m_.u32(*game + off::game::player_manager) : std::nullopt;
  if (!players || !*players) return {};
  auto buckets = m_.u32(*players + pm::name_buckets), size = m_.u32(*players + pm::name_bucket_count);
  if (!buckets || !*buckets || !size || !*size) return {};
  auto node = m_.u32(*buckets + 4 * (id % *size));
  for (int i = 0; node && *node && i < kMaxChain; ++i, node = m_.u32(*node)) {
    if (m_.u32(*node + 8) != id) continue;
    auto holder = m_.u32(*node + 4);
    auto text = holder && *holder ? m_.u32(*holder) : std::nullopt;
    auto len = text && *text ? m_.get<std::int32_t>(*text - 8) : std::nullopt;
    std::array<std::byte, 2 * kMaxName> raw{};
    if (!len || *len <= 0 || *len > kMaxName) return {};
    auto used = std::span(raw).first(static_cast<std::size_t>(*len) * 2);
    return m_.read(*text, used) ? utf16leToUtf8(used) : std::string{};
  }
  return {};
}

std::optional<Party> GameReader::party(const HostState& host) const {
  constexpr std::int32_t kMaxMembers = 10;
  auto team = m_.u32(host.host + off::host::team);
  if (!team) return std::nullopt;
  if (!*team) return Party{};
  if (m_.u32(*team) != off::team::vtable) return std::nullopt;
  auto leader = m_.u32(*team + off::team::leader), data = m_.u32(*team + off::team::members);
  auto count = m_.get<std::int32_t>(*team + off::team::member_count);
  if (!leader || !data || !count || *count < 0 || *count > kMaxMembers) return std::nullopt;
  Party out{*leader, {}};
  for (std::int32_t i = 0; i < *count; ++i) {
    auto member = m_.u32(*data + 4 * static_cast<std::uint32_t>(i));
    if (!member || !*member || m_.u32(*member) != off::team_member::vtable) return std::nullopt;
    auto id = m_.u32(*member + off::team_member::id);
    if (!id) return std::nullopt;
    out.members.push_back({*id, playerName(*id)});
  }
  return out;
}

std::optional<std::vector<PartyInvite>> GameReader::partyInvites() const {
  namespace q = off::ui_question;
  constexpr std::uint32_t kEntry = 0x1c, kMaxWaiting = 64;
  static constexpr std::array<char, 17> kInvite{"Game_InviteGroup"};
  auto data = m_.u32(off::globals::ui_questions), count = m_.u32(off::globals::ui_question_count);
  if (!data || !count || *count > kMaxWaiting) return std::nullopt;
  std::vector<PartyInvite> out;
  for (std::uint32_t i = 0; i < *count; ++i) {
    const std::uint32_t at = *data + kEntry * i;
    auto name = m_.u32(at + q::name);
    if (!name || !*name || m_.get<std::array<char, 17>>(*name) != kInvite) continue;
    auto from = m_.u32(at + q::data), sequence = m_.u32(at + q::data2);
    if (!from || !sequence) return std::nullopt;
    out.push_back({*from, *sequence});
  }
  return out;
}

std::optional<int> GameReader::money(const HostState& host) const {
  auto m = m_.get<std::int32_t>(host.host + off::host::money);
  if (!m || *m < 0) return std::nullopt;
  return m;
}

std::optional<std::vector<std::uint16_t>> GameReader::waypoints(const HostState& host) const {
  auto data = m_.u32(host.host + off::host::waypoints);
  auto count = m_.get<std::int32_t>(host.host + off::host::waypoint_count);
  if (!data || !count || *count < 0 || *count > 1024) return std::nullopt;
  std::vector<std::uint16_t> ids(static_cast<std::size_t>(*count));
  if (ids.empty()) return ids;
  if (!*data || !m_.read(*data, std::as_writable_bytes(std::span(ids)))) return std::nullopt;
  return ids;
}

std::optional<std::vector<Skill>> GameReader::skills(const HostState& host) const {
  return skillArray(host.host + off::host::skills, host.host + off::host::skill_count);
}

std::optional<std::vector<Skill>> GameReader::allSkills(const HostState& host) const {
  auto all = skills(host),
       passive = skillArray(host.host + off::host::passive_skills, host.host + off::host::passive_skill_count);
  if (!all || !passive) return std::nullopt;
  all->insert(all->end(), passive->begin(), passive->end());
  return all;
}

std::optional<std::vector<int>> GameReader::effects(const HostState& host) const {
  constexpr std::uint32_t kStride = 0x12;
  auto data = m_.u32(host.host + off::host::effects);
  auto count = m_.get<std::int32_t>(host.host + off::host::effect_count);
  if (!data || !count || *count < 0 || *count > 128) return std::nullopt;
  std::vector<int> out;
  for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(*count); ++i) {
    auto id = m_.get<std::uint16_t>(*data + i * kStride);
    if (!id) return std::nullopt;
    out.push_back(*id);
  }
  return out;
}

std::optional<std::vector<Skill>> GameReader::skillArray(std::uint32_t dataAt, std::uint32_t countAt) const {
  auto data = m_.u32(dataAt);
  auto count = m_.get<std::int32_t>(countAt);
  if (!data || !count || *count < 0 || *count > 256) return std::nullopt;
  std::vector<Skill> out;
  if (*count == 0) return out;
  std::vector<std::uint32_t> ptrs(static_cast<std::size_t>(*count));
  if (!m_.read(*data, std::as_writable_bytes(std::span(ptrs)))) return std::nullopt;
  for (auto p : ptrs) {
    if (!p || m_.u32(p) != off::skill::vtable) return std::nullopt;
    auto id = m_.get<std::int32_t>(p + off::skill::id);
    auto level = m_.get<std::int32_t>(p + off::skill::level);
    auto cd = m_.get<std::int32_t>(p + off::skill::cooldown);
    auto cdMax = m_.get<std::int32_t>(p + off::skill::cooldown_max);
    if (!id || !level || !cd || !cdMax) return std::nullopt;
    out.push_back(Skill{*id, *level, *cd, *cdMax});
  }
  return out;
}

std::optional<std::vector<Monster>> GameReader::monsters(const HostState& h) const {
  auto man = m_.u32(h.world + off::world::npc_manager);
  if (!man || !*man || m_.u32(*man) != off::npc_manager::vtable) return std::nullopt;
  auto buckets = m_.u32(*man + off::npc_manager::buckets);
  auto count = m_.u32(*man + off::npc_manager::bucket_count);
  if (!buckets || !count || *count < 1 || *count > 4096) return std::nullopt;
  std::vector<std::uint32_t> heads(*count);
  if (!m_.read(*buckets, std::as_writable_bytes(std::span(heads)))) return std::nullopt;
  std::vector<Monster> out;
  std::unordered_set<std::uint32_t> seen;
  for (auto node : heads) {
    while (node) {
      if (!seen.insert(node).second || seen.size() > 8192) return std::nullopt;  // changed mid-walk
      auto next = m_.u32(node + off::hash_node::next);
      auto obj = m_.u32(node + off::hash_node::object);
      auto key = m_.u32(node + off::hash_node::key);
      if (!next || !obj || !key) return std::nullopt;
      node = *next;
      if (!*obj || m_.u32(*obj) != off::npc::vtable) continue;
      auto id = m_.u32(*obj + off::npc::id);
      auto tid = m_.u32(*obj + off::npc::tid);
      auto level = m_.get<std::int32_t>(*obj + off::npc::level);
      auto hp = m_.get<std::int32_t>(*obj + off::npc::cur_hp);
      auto maxHp = m_.get<std::int32_t>(*obj + off::npc::max_hp);
      auto target = m_.u32(*obj + off::npc::target);
      auto flags = m_.u32(*obj + off::npc::unselectable);
      auto pos = m_.vec3(*obj + off::world_object::position);
      if (!id || !tid || !level || !hp || !maxHp || !target || !flags || !pos || *id != *key) continue;
      if (std::isnan(pos->x) || std::isnan(pos->z)) continue;  // dying object
      out.push_back(Monster{*id, *tid, *level, *hp, *maxHp, *target, (*flags & 0x80u) == 0, *pos});
    }
  }
  return out;
}

std::optional<std::vector<ServiceNpc>> GameReader::serviceNpcs(const HostState& h) const {
  auto man = m_.u32(h.world + off::world::npc_manager);
  if (!man || !*man || m_.u32(*man) != off::npc_manager::vtable) return std::nullopt;
  auto buckets = m_.u32(*man + off::npc_manager::buckets);
  auto count = m_.u32(*man + off::npc_manager::bucket_count);
  if (!buckets || !count || *count < 1 || *count > 4096) return std::nullopt;
  std::vector<std::uint32_t> heads(*count);
  if (!m_.read(*buckets, std::as_writable_bytes(std::span(heads)))) return std::nullopt;
  std::vector<ServiceNpc> out;
  std::unordered_set<std::uint32_t> seen;
  for (auto node : heads) {
    while (node) {
      if (!seen.insert(node).second || seen.size() > 8192) return std::nullopt;
      auto next = m_.u32(node + off::hash_node::next);
      auto obj = m_.u32(node + off::hash_node::object);
      auto key = m_.u32(node + off::hash_node::key);
      if (!next || !obj || !key) return std::nullopt;
      node = *next;
      if (!*obj || m_.u32(*obj) != off::npc_server::vtable) continue;
      auto id = m_.u32(*obj + off::npc::id);
      auto tid = m_.u32(*obj + off::npc::tid);
      auto pos = m_.vec3(*obj + off::world_object::position);
      if (!id || !tid || !pos || *id != *key) continue;
      out.push_back(ServiceNpc{*id, *tid, *pos});
    }
  }
  return out;
}

}  // namespace tcg::game
