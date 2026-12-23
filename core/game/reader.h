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

// Movement state of the host (re/notes/movement.md).
struct Motion {
  int mode = 0;  // 0 ground, 3 airborne, 4 sliding
  int env = 0;   // 0 ground, 1 water, 2 air
  float groundHeight = 0;
};

// Accelerated flight (re/notes/flight-accel.md).
struct RushFly {
  bool flying = false, on = false;
  float speedMps = 0;
  int cooldownMs = 0;                // until it can be switched on again
  int chargeMs = 0, chargeMaxS = 0;  // of the flyer worn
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

struct OtherPlayer {
  std::uint32_t id = 0;
  Vec3 position;
  std::uint32_t target = 0;  // id of what it has selected
};

struct GroundItem {
  std::uint32_t id = 0, tid = 0;  // tid = item id (elements.data)
  Vec3 position;
};

struct Vitals {
  int hp = 0, maxHp = 0, mp = 0, maxMp = 0;
  bool dead = false;
  bool sitting = false;  // meditating (host state bit 5)
};

struct InventorySpace {
  int capacity = 0;
  int free = 0;
};

struct ServiceNpc {
  std::uint32_t id = 0, tid = 0;
  Vec3 position;
};

struct InventoryItem {
  int slot = 0;
  std::uint32_t tid = 0;
  int count = 0;
};

// A player booth opened with the NPC hello on its owner (re/notes/booth.md).
struct BoothItem {
  int slot = 0;  // the booth's slot (origin), numbered across both lists
  std::uint32_t tid = 0;
  int count = 0;
  int price = 0;  // per unit
};
struct Booth {
  std::vector<BoothItem> selling;  // what it sells
  std::vector<BoothItem> buying;   // what it buys ("Itens Desejados")
};

// re/notes/combat-natives.md
struct Character {
  std::uint32_t id = 0;
  int level = 0, exp = 0, unspentPoints = 0;
  int vit = 0, intel = 0, str = 0, agi = 0;
  std::uint32_t selectedTarget = 0;  // 0 none
};

struct Skill {
  int id = 0, level = 0;
  int cooldownMs = 0, cooldownMaxMs = 0;  // remaining / total
};

struct Monster {
  std::uint32_t id = 0, tid = 0;
  int level = 0;
  int hp = 0, maxHp = 0;     // 0 until selected: the server sends HP for the selected target only
  std::uint32_t target = 0;  // who it attacks; 0 (never selected) or kNoTarget when none
  bool selectable = false;   // host_select_target refuses while false
  Vec3 position;
  static constexpr std::uint32_t kNoTarget = 0xffffffffu;
  bool hasTarget() const { return target != 0 && target != kNoTarget; }
};

class GameReader {
 public:
  explicit GameReader(const platform::Memory& memory) : m_(memory) {}

  std::optional<HostState> host() const;
  std::optional<Motion> motion(const HostState& h) const;
  std::optional<RushFly> rushFly(const HostState& h) const;  // nullopt: no flyer worn, or unreadable
  std::optional<ActionState> action(const HostState& host) const;
  // nullopt when the table is unreadable or changed mid-walk.
  std::optional<std::vector<Mine>> mines(const HostState& host) const;
  // re/notes/host-vitals-inventory.md
  std::optional<Vitals> vitals(const HostState& host) const;
  std::optional<InventorySpace> inventory(const HostState& host) const;
  // Other players in view (re/notes/players.md).
  std::optional<std::vector<OtherPlayer>> players(const HostState& host) const;
  // Items lying on the ground (matter objects with the ground-item flag).
  std::optional<std::vector<GroundItem>> groundItems(const HostState& host) const;
  // Occupied slots of the main pack.
  std::optional<std::vector<InventoryItem>> items(const HostState& host) const;
  // Quest items (the separate task pack); slots are that pack's.
  std::optional<std::vector<InventoryItem>> taskItems(const HostState& host) const;
  // The last player booth opened (npchello on its owner); empty lists when none.
  std::optional<Booth> otherBooth(const HostState& host) const;
  // crc of that booth, sent back when selling to it.
  std::optional<std::uint32_t> boothCrc(const HostState& host) const;
  std::optional<Character> character(const HostState& host) const;
  // Money in the bag (host +0x5a0) and the activated teleport waypoints (re/notes/quests.md).
  std::optional<int> money(const HostState& host) const;
  std::optional<std::vector<std::uint16_t>> waypoints(const HostState& host) const;
  std::optional<std::vector<Skill>> skills(const HostState& host) const;
  // Monsters (CECMonster) in the NPC manager; service NPCs are skipped.
  std::optional<std::vector<Monster>> monsters(const HostState& host) const;
  // Service NPCs (CECNPCServer) in the NPC manager: quest givers, shops, transport.
  std::optional<std::vector<ServiceNpc>> serviceNpcs(const HostState& host) const;

 private:
  std::optional<std::vector<InventoryItem>> packItems(std::uint32_t packPtr) const;
  const platform::Memory& m_;
};

double distance2d(const Vec3& a, const Vec3& b);
double distance3d(const Vec3& a, const Vec3& b);

}  // namespace tcg::game
