#pragma once
// What the Daemon asks the Client to do. v0.1: the Lua Bridge (files); v0.2: the Payload (TCP).
#include "platform/memory.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tcg::features {

struct ExecutorState {
  std::int64_t epochS = 0;        // when the executor last reported
  bool challengeVisible = false;  // Challenge dialog open in the Client
  std::uint64_t lastDone = 0;     // last command sequence executed
  std::string lastError;
  std::string lastResult;  // text result of the last command that returns one (probe)
};

class ActionExecutor {
 public:
  virtual ~ActionExecutor() = default;
  // Latest report from inside the Client; nullopt when the executor is not alive.
  virtual std::optional<ExecutorState> poll() = 0;
  virtual void moveTo(const platform::Vec3& destination) = 0;
  virtual void gather(std::uint32_t mineId) = 0;
  virtual void stop() = 0;
  virtual void setItemText(const std::string& dialog, const std::string& item, const std::string& text) = 0;
  virtual void dialogCommand(const std::string& dialog, const std::string& command) = 0;
  // White-box Challenge image: dump the Challenge texture as PPM to `path` (Payload only).
  virtual bool supportsChallengeImage() const { return false; }
  virtual bool challengeImage(const std::string& /*path*/, int /*width*/, int /*height*/) { return false; }
  // Asks the server for the map Mine list of a world rect (C2S 1120). False when unsupported.
  virtual bool requestMapMines(int /*xMin*/, int /*zMin*/, int /*xMax*/, int /*zMax*/) { return false; }
  // Asks the server to revive the dead character in town. False when unsupported.
  virtual bool reviveInTown() { return false; }
  // Combat (Payload only; re/notes/combat-natives.md). False when unsupported or not ready.
  virtual bool selectTarget(std::uint32_t /*id*/) { return false; }
  virtual bool normalAttack() { return false; }
  virtual bool castSkill(int /*skill*/) { return false; }
  virtual bool jump() { return false; }  // native jump (ECMSG 0x121, re/notes/movement.md)
  // Flight (re/notes/flight.md): wing takeoff/land (ECMSG 0x170 sub 0x60/0x61) and a held
  // movement input (ECMSG 0xdd: 0..7 = directions, 8 = up, 9 = down; -1 releases).
  virtual bool takeoff() { return false; }
  virtual bool land() { return false; }
  virtual bool holdInput(int /*sub*/) { return false; }
  // In flight: a straight 3D line to the point, height included (moveTo keeps the current height).
  virtual bool flyTo(const platform::Vec3& /*destination*/) { return false; }
  // Ends the gather under way (C2S 0x2a, re/notes/action-manager.md): stop() ends only a walk.
  virtual bool cancelGather() { return false; }
  // Accelerated flight on or off (re/notes/flight-accel.md); burns the flyer's charge while on.
  virtual bool rushFly(bool /*on*/) { return false; }
  virtual bool useItem(int /*slot*/) { return false; }
  virtual bool sit(bool /*down*/) { return false; }
  // Ride the pet of a corral slot, or get off (re/notes/pet.md). The host's `riding` tells the outcome.
  virtual bool mount(int /*slot*/) { return false; }
  virtual bool dismount() { return false; }
  // Spend attribute points (C2S 0x16); the server checks the unspent count.
  virtual bool addStatusPoints(int /*vit*/, int /*intel*/, int /*str*/, int /*agi*/) { return false; }
  // Market search (TC144 busca): mode 1 selling, 2 buying; results land in the Client's memory.
  virtual bool marketSearch(int /*mode*/, const std::vector<std::uint32_t>& /*tids*/) { return false; }
  // Walk to an item on the ground and pick it up (Pickup mode 0).
  virtual bool pickup(std::uint32_t /*itemId*/) { return false; }
  // Quests (re/notes/quests.md): NPC hello opens the service session; accept / return a task
  // at that NPC. False when unsupported.
  virtual bool npcHello(std::uint32_t /*npcId*/) { return false; }
  virtual bool taskAccept(std::uint32_t /*task*/) { return false; }
  virtual bool taskReturn(std::uint32_t /*task*/, std::uint32_t /*choice*/) { return false; }
  // Learn a skill, or its next level, from the trainer greeted with npcHello (re/notes/skills.md).
  virtual bool learnSkill(int /*skill*/) { return false; }
  // Hatch the pet egg `tid` of bag slot `slot` at the pet NPC greeted with npcHello (re/notes/pet.md).
  virtual bool hatchPet(int /*slot*/, std::uint32_t /*tid*/) { return false; }
  // Buy `count` of item `tid` from the NPC shop entry `index` (0-based) after npcHello.
  virtual bool npcBuy(std::uint32_t /*tid*/, int /*index*/, int /*count*/) { return false; }
  // Buy from the open booth: its crc, the item, its slot in the booth, how many.
  virtual bool boothBuy(std::uint32_t /*crc*/, std::uint32_t /*tid*/, int /*slot*/, int /*count*/) { return false; }
  // Sell to the open player booth: crc = its booth crc, entries {tid, booth slot, pack slot, count}.
  virtual bool boothSell(std::uint32_t /*crc*/, const std::vector<std::array<std::uint32_t, 4>>& /*entries*/) { return false; }
  // Element stones of a pack slot into the flyer worn.
  virtual bool flyFuel(int /*packSlot*/, int /*count*/) { return false; }
  // Teleport at the NPC greeted with npcHello: index into its transmit list (re/notes/quests.md).
  virtual bool transmit(int /*index*/) { return false; }
  // Debug: a raw executor command (Payload verb line). False when unsupported.
  virtual bool raw(const std::string& /*verbAndArgs*/) { return false; }
};

inline constexpr const char* kChallengeDialog = "Win_TC144CaptchaMina";
inline constexpr const char* kChallengeEdit = "DEFAULT_Edt_Resposta";
inline constexpr const char* kChallengeConfirm = "confirmar";

}  // namespace tcg::features
