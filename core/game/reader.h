#pragma once
// Typed view of the Client's state read from memory (white-box). All addresses come from the
// generated offsets (re/symbols.toml). Every getter returns nullopt instead of trusting a bad
// pointer: a vtable mismatch means "not in world" or "layout changed".
#include "game/catalog.h"
#include "platform/memory.h"

#include <cstdint>
#include <optional>
#include <string>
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
  std::uint32_t equipMask = 0;  // bit n: worn in equipment slot n; 0: not worn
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

// The first mount of the corral (re/notes/pet.md).
struct Mount {
  int slot = 0;
  std::uint32_t species = 0;
  std::string name;
  int loyalty = 0, level = 0;
  int hunger = 0;       // 0 fed; higher is hungrier
  bool alive = true;    // a dead one cannot be summoned
  bool ridden = false;  // the character is on it now
  int foodCooldownMs = 0;
};

// Where hatched pets live (re/notes/pet.md, Hatching).
struct PetCorral {
  int capacity = 0;        // open slots
  std::vector<int> taken;  // slots with a pet
};
// A pet egg of the bag: what the Client's hatch dialog asks for.
struct PetEgg {
  std::uint32_t species = 0;
  int level = 0;  // of the character
  std::uint32_t classMask = 0;
  int cost = 0;
};

// re/notes/combat-natives.md
struct Character {
  std::uint32_t id = 0;
  int level = 0, exp = 0, unspentPoints = 0;
  int vit = 0, intel = 0, str = 0, agi = 0;
  std::uint32_t selectedTarget = 0;  // 0 none
  int classId = -1;                  // game::className
  int spirit = 0, cultivation = 0;   // what skills cost and ask for
};

// The party (re/notes/party.md); leader 0 and no members without one. The members include the character.
struct PartyMember {
  std::uint32_t id = 0;
  std::string name;  // empty until the Client knows it
};
struct Party {
  std::uint32_t leader = 0;
  std::vector<PartyMember> members;
};
// A party invite waiting for an answer; the Client drops it after 20 s.
struct PartyInvite {
  std::uint32_t from = 0, sequence = 0;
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

// What the Client's move work is doing (re/notes/movement.md).
struct MoveOrder {
  // Straight: a click on the ground, or an auto path that found no route.
  enum Kind { Straight = 0, Line3d = 1, Direction = 2, Keys = 3, AutoPath = 5 };
  int kind = 0;
  Vec3 to;  // meaningless for Direction and Keys
};

inline constexpr int kFlightSlot = 12;
inline constexpr int kMpAmuletSlot = 21;
inline constexpr int kHpAmuletSlot = 20;  // live 2026-12-23: 27070 Amuleto de Platina; 21 is the MP one

class GameReader {
 public:
  explicit GameReader(const platform::Memory& memory) : m_(memory) {}

  std::optional<HostState> host() const;
  std::optional<Motion> motion(const HostState& h) const;
  std::optional<RushFly> rushFly(const HostState& h) const;  // nullopt: no flyer worn, or unreadable
  // nullopt: no mount, or unreadable.
  std::optional<Mount> mount(const HostState& host) const;
  std::optional<PetCorral> petCorral(const HostState& host) const;
  // Nullopt when that bag slot holds no pet egg.
  std::optional<PetEgg> petEgg(const HostState& host, int bagSlot) const;
  // Metres per second in the air; nullopt: unreadable or not a speed.
  std::optional<float> flySpeed(const HostState& host) const;
  std::optional<ActionState> action(const HostState& host) const;
  // The move work in progress; nullopt: not walking.
  std::optional<MoveOrder> moveOrder(const HostState& host) const;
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
  // What is worn, by equipment slot (kFlightSlot: wings, sword...).
  std::optional<std::vector<InventoryItem>> equipment(const HostState& host) const;
  // Quest items (the separate task pack); slots are that pack's.
  std::optional<std::vector<InventoryItem>> taskItems(const HostState& host) const;
  // The last player booth opened (npchello on its owner); empty lists when none.
  std::optional<Booth> otherBooth(const HostState& host) const;
  // crc of that booth, sent back when selling to it.
  std::optional<std::uint32_t> boothCrc(const HostState& host) const;
  std::optional<Character> character(const HostState& host) const;
  std::optional<Party> party(const HostState& host) const;
  std::optional<std::vector<PartyInvite>> partyInvites() const;
  // A player's name, if the Client has seen it.
  std::string playerName(std::uint32_t id) const;
  // Money in the bag (host +0x5a0) and the activated teleport waypoints (re/notes/quests.md).
  std::optional<int> money(const HostState& host) const;
  std::optional<std::vector<std::uint16_t>> waypoints(const HostState& host) const;
  std::optional<std::vector<Skill>> skills(const HostState& host) const;
  // The passive ones too.
  std::optional<std::vector<Skill>> allSkills(const HostState& host) const;
  // Ids of the buffs and curses on the character (configs/buff_str.txt).
  std::optional<std::vector<int>> effects(const HostState& host) const;
  // Monsters (CECMonster) in the NPC manager; service NPCs are skipped.
  std::optional<std::vector<Monster>> monsters(const HostState& host) const;
  // Service NPCs (CECNPCServer) in the NPC manager: quest givers, shops, transport.
  std::optional<std::vector<ServiceNpc>> serviceNpcs(const HostState& host) const;

 private:
  std::optional<std::vector<InventoryItem>> packItems(std::uint32_t packPtr) const;
  std::optional<std::vector<Skill>> skillArray(std::uint32_t dataAt, std::uint32_t countAt) const;
  const platform::Memory& m_;
};

double distance2d(const Vec3& a, const Vec3& b);
double distance3d(const Vec3& a, const Vec3& b);

}  // namespace tcg::game
