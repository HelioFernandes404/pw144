#pragma once
// Native Client calls (re/notes/native-calls.md). Call ONLY on the Client's UI thread.
#include <cstdint>
#include <string>
#include <vector>

#include "packets.h"

namespace tcg::payload {

// Checks code bytes and globals of build 2457 before any call is allowed.
bool verifyBuild(std::string& why);

bool moveTo(float x, float z, float y, std::string& error);
bool gather(int mineId, std::string& error);
bool pickup(int itemId, std::string& error);  // ground item (Pickup mode 0)
bool stopMove(std::string& error);
// Combat (thiscall on host): select target id, normal attack / skill on the selected target,
// use the item in main-pack slot.
bool selectTarget(int id, std::string& error);
bool normalAttack(std::string& error);
bool castSkill(int skill, std::string& error);
bool useItem(int slot, std::string& error);
// Ride the pet of a corral slot / get off it, as the pet shortcut does (re/notes/pet.md).
bool mount(int slot, std::string& error);
bool dismount(std::string& error);
// C2S 0x16: spend attribute points (validated against host unspent points first).
bool sit(bool down, std::string& error);
// Accelerated flight on or off (C2S 0x5a), only while flying and not already so.
bool rushFly(bool on, std::string& error);
bool reviveInTown(std::string& error);
// Quests (re/notes/quests.md): NPC hello, then accept / return a task at that NPC.
// Party packets (re/notes/party.md).
bool teamInvite(std::uint32_t player, std::string& error);
bool teamAgree(std::uint32_t inviter, std::uint32_t sequence, std::string& error);
bool teamLeave(std::string& error);
bool npcHello(std::uint32_t npcId, std::string& error);
bool taskAccept(std::uint32_t task, std::string& error);
// Learn a skill, or its next level, at the trainer greeted with npcHello. Asks the Client's own check
// first: the error then is "cannot learn: <reason>".
bool learnSkill(std::uint32_t skill, std::string& error);
bool eventBuy(std::uint32_t tid, std::uint32_t record, std::uint32_t priceSlot, std::string& error);
bool taskReturn(std::uint32_t task, std::uint32_t choice, std::string& error);
// Finishes a task that needs no NPC (an item started it), taking the 0-based reward `choice`.
bool taskFinish(std::uint32_t task, std::uint32_t choice, std::string& error);
// Hatch the egg of a main pack slot at the pet NPC greeted with npcHello.
bool petHatch(int slot, std::uint32_t tid, std::string& error);
bool transmit(std::uint32_t index, std::string& error);
// The greeted banker's bank: open it (no password), swap one of its slots with a main pack slot.
bool bankOpen(std::string& error);
bool bankSwap(int where, int bankSlot, int packSlot, std::string& error);
bool bagMove(int from, int to, int count, std::string& error);  // part of a pile to another slot of the main bag
bool marketSearch(int mode, const std::vector<std::uint32_t>& tids,
                  std::string& error);  // C2S 0x04, only while dead  // meditate (C2S 0x2e) / stand (0x2f)
bool setStatusPoints(int vit, int intel, int str, int agi, std::string& error);
bool setItemText(const char* dialog, const char* item, const char* utf8Text, std::string& error);
bool dialogCommand(const char* dialog, const char* command, std::string& error);
bool dialogVisible(const char* dialog);
// White-box Challenge image capture: read the A3DTexture pixels of Img_Captcha and write a PPM
// (P6 RGB) file at `path` (a Unix path is mapped to Wine Z:\...). No screen/focus needed.
bool challengeImage(const char* path, int width, int height, std::string& error);
// Read-only: which login screen is up (docs/protocol/payload.md, "loginstate"). `role` = the
// character to look for in the list ("" = none).
bool loginState(const char* role, std::string& result, std::string& error);
// Native jump (ECMSG 0x121, as the space bar posts it) and a downward ground/water probe at (x, y, z).
bool jump(std::string& error);
// Takeoff / land: the Client's own flight toggle (host_cmd_fly: use-item of equip slot 12); the
// server confirms with S2C 0x3c/0x3d (re/notes/flight.md). Flight state is host state bit 0x10.
bool fly(std::string& error);
// In flight: a straight 3D line to the point, height included (moveTo keeps the current height).
bool flyTo(float x, float z, float y, std::string& error);
bool land(std::string& error);
// Movement/joystick input: ECMSG 0xdd, sub-code 0..7 = 8-way direction, 8 = up (0x10), 9 = down (0x20).
// The handler ORs the bits into host+0xaf8 and starts the keyboard-move work.
bool input(int sub, std::string& error);
bool probe(float x, float y, float z, std::string& result, std::string& error);
// C2S 1120: ask the server for the map Mine list of a world rect (re/notes/map-materials.md).
bool requestMapMines(int xMin, int zMin, int xMax, int zMax, std::string& error);
// NPC shop buy: C2S 0x25 service type 1 with one entry {item tid, 0-based sell-list index, count}.
// Matches 0x507560 (re/notes/tk.md). The NPC service session must already be open (npcHello).
bool npcBuy(std::uint32_t tid, int index, int count, std::string& error);
// Sell to the open player booth (re/notes/booth.md); crc = host+0xf78.
bool boothSell(std::uint32_t crc, const std::vector<BoothSellEntry>& items, std::string& error);
// Buy from the open player booth.
bool boothBuy(std::uint32_t crc, std::uint32_t tid, int boothSlot, int count, std::string& error);
// Sell one stack of the main pack to the NPC greeted before (npcHello); the caller checks what is in the slot.
bool npcSell(std::uint32_t tid, int slot, int count, int price, std::string& error);
bool pvpMode(bool on, std::string& error);
// Teleport stone in pack slot `slot` to an activated waypoint (re/notes/quest-awards.md).
bool stoneTeleport(int slot, std::uint32_t tid, std::uint32_t waypoint, std::string& error);
// End the gather under way.
bool cancelGather(std::string& error);
// Put count element stones of a pack slot into the flyer worn.
bool flyFuel(int packSlot, std::uint32_t count, std::string& error);

}  // namespace tcg::payload
