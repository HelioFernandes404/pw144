#pragma once
// Pure C2S packet builders (no Windows, no Client memory): unit-tested by core/tests/test_packets.cpp.
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace tcg::payload {

// C2S 0x16 "set status points" (re/notes/combat-natives.md §7): {u16 0x16, i32 vit, int, str, agi}.
// Returns false (and leaves out untouched) unless every value is >= 0, the sum is >= 1 and the sum
// fits in the unspent points the host has right now.
inline bool buildStatusPoints(int vit, int intel, int str, int agi, int unspent, std::array<unsigned char, 18>& out) {
  if (vit < 0 || intel < 0 || str < 0 || agi < 0) return false;
  long long sum = static_cast<long long>(vit) + intel + str + agi;
  if (sum < 1 || sum > unspent) return false;
  std::array<unsigned char, 18> b{};
  const std::uint16_t op = 0x16;
  const std::int32_t v[4] = {vit, intel, str, agi};
  std::memcpy(b.data(), &op, 2);
  std::memcpy(b.data() + 2, v, 16);  // the Client and the server are little-endian i386
  out = b;
  return true;
}

// C2S 0x5a accelerated flight {u16 0x5a, i32 on} (0x57c066; re/notes/flight-accel.md).
inline std::array<unsigned char, 6> buildRushFly(bool on) { return {0x5a, 0, static_cast<unsigned char>(on ? 1 : 0), 0, 0, 0}; }

// C2S 0x23 NPC hello {u16 0x23, u32 npc id} (0x51ef00; re/notes/quests.md). Opens the NPC
// service session the accept/return services below need.
inline std::array<unsigned char, 6> buildNpcHello(std::uint32_t npcId) {
  std::array<unsigned char, 6> b{0x23, 0};
  std::memcpy(b.data() + 2, &npcId, 4);
  return b;
}

// C2S 0x25 NPC service {u16 0x25, u32 type, u32 len, u32 data[n]}.
template <std::size_t N>
inline std::array<unsigned char, 10 + 4 * N> buildNpcService(std::uint32_t type, const std::array<std::uint32_t, N>& data) {
  std::array<unsigned char, 10 + 4 * N> b{0x25, 0};
  const std::uint32_t len = 4 * N;
  std::memcpy(b.data() + 2, &type, 4);
  std::memcpy(b.data() + 6, &len, 4);
  std::memcpy(b.data() + 10, data.data(), len);
  return b;
}

// Accept task: service 7 {task, storage 0, refresh item 0} (0x681b10).
inline std::array<unsigned char, 22> buildTaskAccept(std::uint32_t task) { return buildNpcService<3>(7, {task, 0, 0}); }

// Return (deliver) task: service 6 {task, award choice} (0x5aad10).
inline std::array<unsigned char, 18> buildTaskReturn(std::uint32_t task, std::uint32_t choice) {
  return buildNpcService<2>(6, {task, choice});
}

// Finish a task that needs no NPC and take reward `choice`: task notify 0x31 {u32 length, u8 0x12, u16 task, u8 choice}
// (0x5aae60 through 0x91e620; re/notes/quest-awards.md).
inline std::array<unsigned char, 10> buildTaskFinish(std::uint16_t task, std::uint8_t choice) {
  return {0x31, 0, 4, 0, 0, 0, 0x12, static_cast<unsigned char>(task & 0xff), static_cast<unsigned char>(task >> 8), choice};
}

// Learn skill `skill` or its next level: service 9 {skill id} (0x7c54b0; re/notes/skills.md).
inline std::array<unsigned char, 14> buildLearnSkill(std::uint32_t skill) { return buildNpcService<1>(9, {skill}); }

// Buy one item of the event shop, paid with Gold Evento: C2S 0x7a {u16 op, u32 count 1, u32 tid, u32 record of gshop1.data,
// u32 price slot} (0x58d700; re/notes/event-shop.md).
inline std::array<unsigned char, 18> buildEventBuy(std::uint32_t tid, std::uint32_t record, std::uint32_t priceSlot) {
  std::array<unsigned char, 18> b{0x7a, 0, 1};
  const std::uint32_t v[3] = {tid, record, priceSlot};
  std::memcpy(b.data() + 6, v, 12);
  return b;
}

// Hatch the pet egg `tid` of main pack slot `slot`: service 0x1c {u32 slot, u32 tid} (0x69fda0; re/notes/pet.md).
inline std::array<unsigned char, 18> buildPetHatch(std::uint32_t slot, std::uint32_t tid) {
  return buildNpcService<2>(0x1c, {slot, tid});
}

// Teleport to entry `index` of the NPC's NPC_TRANSMIT_SERVICE target list (GP_NPCSEV_TRANSMIT = 5).
inline std::array<unsigned char, 14> buildTransmit(std::uint32_t index) { return buildNpcService<1>(5, {index}); }

// Open the bank of the greeted NPC, with no password: service 15 {u32 length, password} (0x681b80; re/notes/bank.md).
inline std::array<unsigned char, 14> buildBankOpen() { return buildNpcService<1>(15, {0}); }

// Move `count` of a pile to another main pack slot, onto a pile of the same item too: C2S 0x0d {u8 from, u8 to, u32 count}
// (0x8c8d90)
inline std::array<unsigned char, 8> buildBagMove(std::uint8_t from, std::uint8_t to, std::uint8_t count) {
  return {0x0d, 0, from, to, count, 0, 0, 0};
}

// Swap a bank slot with a main pack slot: C2S 0x3a {u8 where, u8 bank slot, u8 pack slot} (0x8c9390); where 3 =
// the first bank (Win_Storage), 4 = Win_Storage1...
inline std::array<unsigned char, 5> buildBankSwap(std::uint8_t where, std::uint8_t bankSlot, std::uint8_t packSlot) {
  return {0x3a, 0, where, bankSlot, packSlot};
}

// Sell to the open player booth (its wanted list): service 0x15 (0x507ef0; re/notes/booth.md)
// {u32 booth crc (host+0xf78), u32 0, u32 0, u32 n, n x {u32 tid, u16 booth slot, u16 pack slot, u32 count}}.
struct BoothSellEntry {
  std::uint32_t tid = 0;
  std::uint16_t boothSlot = 0;
  std::uint16_t packSlot = 0;
  std::uint32_t count = 0;
};
inline std::vector<unsigned char> buildBoothTrade(std::uint32_t service, std::uint32_t crc,
                                                  const std::vector<BoothSellEntry>& items) {
  std::vector<unsigned char> b(10 + 16 + 12 * items.size());
  const std::uint16_t op = 0x25;
  const std::uint32_t len = static_cast<std::uint32_t>(16 + 12 * items.size()), n = static_cast<std::uint32_t>(items.size());
  std::memcpy(b.data(), &op, 2);
  std::memcpy(b.data() + 2, &service, 4);
  std::memcpy(b.data() + 6, &len, 4);
  std::memcpy(b.data() + 10, &crc, 4);
  std::memcpy(b.data() + 22, &n, 4);
  for (std::size_t i = 0; i < items.size(); ++i) {
    unsigned char* e = b.data() + 26 + 12 * i;
    std::memcpy(e, &items[i].tid, 4);
    std::memcpy(e + 4, &items[i].boothSlot, 2);
    std::memcpy(e + 6, &items[i].packSlot, 2);
    std::memcpy(e + 8, &items[i].count, 4);
  }
  return b;
}
// C2S 0x2a: ends the action under way, a gather among them (0x4e5550; re/notes/action-manager.md).
inline std::array<unsigned char, 2> buildCancelAction() { return {0x2a, 0}; }

// C2S 0x2b: count element stones of a pack slot into the flyer worn (0x65c417; re/notes/flight-accel.md).
inline std::array<unsigned char, 7> buildFlyFuel(std::uint8_t packSlot, std::uint32_t count) {
  std::array<unsigned char, 7> b{0x2b, 0, packSlot};
  std::memcpy(b.data() + 3, &count, 4);
  return b;
}

inline std::vector<unsigned char> buildBoothSell(std::uint32_t crc, const std::vector<BoothSellEntry>& items) {
  return buildBoothTrade(0x15, crc, items);
}

// Buy from the open player booth (its sale list): service 0x13 (0x507c00), the same layout with pack slot 0. The
// fourth u32 is how many money bills to use: 0, gold only.
inline std::vector<unsigned char> buildBoothBuy(std::uint32_t crc, std::uint32_t tid, std::uint16_t boothSlot,
                                                std::uint32_t count) {
  return buildBoothTrade(0x13, crc, {{tid, boothSlot, 0, count}});
}

// Sell to the NPC being talked to (0x507880): service 2, {u32 n, n x {u32 tid, u32 pack slot, u32 count, u32 price}}; price
// is the item's own (+0x1c).
inline std::vector<unsigned char> buildNpcSell(std::uint32_t tid, std::uint32_t slot, std::uint32_t count, std::uint32_t price) {
  const std::uint32_t data[] = {2, 4 + 16, 1, tid, slot, count, price};
  std::vector<unsigned char> b(2 + sizeof data);
  b[0] = 0x25;
  std::memcpy(b.data() + 2, data, sizeof data);
  return b;
}

// Teleport stone (0x5ed400): use one item of the main pack and go to an activated waypoint. u16 0x6d, u8 pack 0, u8 count
// 1, u16 slot, u32 item, u32 waypoint id.
inline std::vector<unsigned char> buildStoneTeleport(std::uint16_t slot, std::uint32_t tid, std::uint32_t waypoint) {
  std::vector<unsigned char> b(14);
  b[0] = 0x6d;
  b[3] = 1;
  std::memcpy(b.data() + 4, &slot, 2);
  std::memcpy(b.data() + 6, &tid, 4);
  std::memcpy(b.data() + 10, &waypoint, 4);
  return b;
}

// PvP (PK) mode: what the buttons Game_PVPOpen and Game_PVPClose send (0x7ccc7d, 0x7cccd9). The Client offers it from level 30.
inline std::array<unsigned char, 2> buildPvp(bool on) { return {static_cast<unsigned char>(on ? 0x52 : 0x53), 0}; }

// Party (re/notes/party.md): invite a player 0x1b {u32 id} (0x4e3010); accept 0x1c {u32 inviter, u32 sequence}
// (0x7cc0ee); leave 0x1e (0x712e90).
inline std::array<unsigned char, 6> buildTeamInvite(std::uint32_t player) {
  std::array<unsigned char, 6> b{0x1b, 0};
  std::memcpy(b.data() + 2, &player, 4);
  return b;
}
inline std::array<unsigned char, 10> buildTeamAgree(std::uint32_t inviter, std::uint32_t sequence) {
  std::array<unsigned char, 10> b{0x1c, 0};
  std::memcpy(b.data() + 2, &inviter, 4);
  std::memcpy(b.data() + 6, &sequence, 4);
  return b;
}
inline std::array<unsigned char, 2> buildTeamLeave() { return {0x1e, 0}; }

}  // namespace tcg::payload
