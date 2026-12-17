#pragma once
// Typed view of the Client's state read from memory (white-box). All addresses come from the
// generated offsets (re/symbols.toml). Every getter returns nullopt instead of trusting a bad
// pointer: a vtable mismatch means "not in world" or "layout changed".
#include "game/catalog.h"
#include "platform/memory.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace tcg::game {

using platform::Vec3;

struct HostState {
  std::uint32_t host = 0;
  std::uint32_t world = 0;
  Vec3 position;
};

enum class ActionKind { Idle, Moving, Gathering, Busy };

struct ActionState {
  ActionKind kind = ActionKind::Idle;
  std::uint32_t gatherTid = 0;  // tid of the Mine being gathered, when kind == Gathering
};

struct Mine {
  std::uint32_t id = 0;  // changes when the server respawns the Mine
  std::uint32_t tid = 0;
  Vec3 position;
  const MineInfo* info = nullptr;  // never null for values returned by mines()
};

struct Vitals {
  int hp = 0, maxHp = 0, mp = 0, maxMp = 0;
  bool dead = false;
};

struct InventorySpace {
  int capacity = 0;
  int free = 0;
};

class GameReader {
 public:
  explicit GameReader(const platform::Memory& memory) : m_(memory) {}

  std::optional<HostState> host() const;
  std::optional<ActionState> action(const HostState& host) const;
  // nullopt when the table is unreadable or changed mid-walk.
  std::optional<std::vector<Mine>> mines(const HostState& host) const;
  // re/notes/host-vitals-inventory.md
  std::optional<Vitals> vitals(const HostState& host) const;
  std::optional<InventorySpace> inventory(const HostState& host) const;

 private:
  const platform::Memory& m_;
};

double distance2d(const Vec3& a, const Vec3& b);
double distance3d(const Vec3& a, const Vec3& b);

}  // namespace tcg::game
