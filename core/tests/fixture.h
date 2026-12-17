#pragma once
// Builds a synthetic Client memory image matching re/symbols.toml (build 2457 layout).
#include "game/offsets.h"
#include "platform/memory.h"

#include <cstdint>
#include <vector>

namespace tcg::test {

namespace off = tcg::offsets;

struct MineSpec {
  std::uint32_t id, tid;
  float x, y, z;
};

class WorldFixture {
 public:
  static constexpr std::uint32_t kGame = 0x2000000, kPm = 0x2001000, kHost = 0x2002000, kWorld = 0x2004000, kAm = 0x2005000,
                                 kMan = 0x2006000, kBuckets = 0x2007000, kActions = 0x2008000, kNodes = 0x2100000,
                                 kObjects = 0x2200000;

  platform::ImageMemory mem;

  WorldFixture() {
    zero(off::globals::game & ~0xfffu, 0x1000);
    for (auto base : {kGame, kPm, kHost, kWorld, kAm, kMan, kBuckets, kActions}) zero(base, 0x2000);
    zero(kNodes, 0x10000);
    zero(kObjects, 0x80000);
    mem.put<std::uint32_t>(off::globals::game, kGame);
    mem.put<std::uint32_t>(kGame + off::game::player_manager, kPm);
    mem.put<std::uint32_t>(kPm + off::player_manager::host, kHost);
    mem.put<std::uint32_t>(kPm + off::player_manager::world, kWorld);
    mem.put<std::uint32_t>(kHost, off::host::vtable);
    mem.put<std::uint32_t>(kHost + off::host::action_manager, kAm);
    mem.put<std::uint32_t>(kAm, off::action_manager::vtable);
    mem.put<std::uint32_t>(kWorld + off::world::matter_manager, kMan);
    mem.put<std::uint32_t>(kMan, off::object_manager::vtable);
    mem.put<std::uint32_t>(kMan + off::object_manager::buckets, kBuckets);
    mem.put<std::uint32_t>(kMan + off::object_manager::bucket_count, 16);
    setPosition(0, 0, 0);
    setAction(off::constants::action_id::idle, false);
  }

  void zero(std::uint64_t base, std::size_t n) { mem.add(base, std::vector<std::byte>(n)); }

  void setPosition(float x, float y, float z) {
    mem.put<float>(kHost + off::host::position, x);
    mem.put<float>(kHost + off::host::position + 4, y);
    mem.put<float>(kHost + off::host::position + 8, z);
  }

  // Single action in group 0.
  void setAction(std::uint32_t id, bool gathering, std::uint32_t tid = 0) {
    mem.put<std::uint32_t>(kAm + off::action_manager::active_group, 0);
    mem.put<std::uint32_t>(kAm + off::action_manager::groups, kActions);
    mem.put<std::uint32_t>(kAm + off::action_manager::group_counts, 1);
    std::uint32_t obj = kActions + 0x100;
    mem.put<std::uint32_t>(kActions, obj);
    mem.put<std::uint32_t>(obj + off::action::id, id);
    mem.put<std::uint8_t>(obj + off::action::gather_active, gathering ? 1 : 0);
    mem.put<std::uint32_t>(obj + off::action::gather_tid, tid);
  }

  void setMines(const std::vector<MineSpec>& mines) {
    for (std::uint32_t b = 0; b < 16; ++b) mem.put<std::uint32_t>(kBuckets + 4 * b, 0);
    std::uint32_t i = 0;
    for (auto& m : mines) {
      std::uint32_t node = kNodes + i * 0x20, obj = kObjects + i * 0x400;
      std::uint32_t bucket = m.id % 16;
      std::uint32_t head = *mem.u32(kBuckets + 4 * bucket);
      mem.put<std::uint32_t>(node + off::hash_node::next, head);
      mem.put<std::uint32_t>(node + off::hash_node::object, obj);
      mem.put<std::uint32_t>(node + off::hash_node::key, m.id);
      mem.put<std::uint32_t>(kBuckets + 4 * bucket, node);
      mem.put<std::uint32_t>(obj + off::world_object::kind, off::constants::object_kind::matter);
      mem.put<std::uint32_t>(obj + off::matter::id, m.id);
      mem.put<std::uint32_t>(obj + off::matter::tid, m.tid);
      mem.put<std::uint8_t>(obj + off::matter::mine_flag, 2);
      mem.put<float>(obj + off::world_object::position, m.x);
      mem.put<float>(obj + off::world_object::position + 4, m.y);
      mem.put<float>(obj + off::world_object::position + 8, m.z);
      ++i;
    }
  }
};

}  // namespace tcg::test
