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

// Teleport to entry `index` of the NPC's NPC_TRANSMIT_SERVICE target list (GP_NPCSEV_TRANSMIT = 5).
inline std::array<unsigned char, 14> buildTransmit(std::uint32_t index) { return buildNpcService<1>(5, {index}); }

// Sell to the open player booth (its wanted list): service 0x15 (0x507ef0; re/notes/booth.md)
// {u32 booth crc (host+0xf78), u32 0, u32 0, u32 n, n x {u32 tid, u16 booth slot, u16 pack slot, u32 count}}.
struct BoothSellEntry {
  std::uint32_t tid = 0;
  std::uint16_t boothSlot = 0;
  std::uint16_t packSlot = 0;
  std::uint32_t count = 0;
};
inline std::vector<unsigned char> buildBoothDeal(std::uint32_t service, std::uint32_t crc,
                                                 const std::vector<BoothSellEntry>& items) {
  std::vector<unsigned char> b(10 + 16 + 12 * items.size());
  const std::uint16_t op = 0x25;
  const std::uint32_t type = service, len = static_cast<std::uint32_t>(16 + 12 * items.size()),
                      n = static_cast<std::uint32_t>(items.size());
  std::memcpy(b.data(), &op, 2);
  std::memcpy(b.data() + 2, &type, 4);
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
inline std::vector<unsigned char> buildBoothSell(std::uint32_t crc, const std::vector<BoothSellEntry>& items) {
  return buildBoothDeal(0x15, crc, items);
}
// Buy from the open booth: service 0x13 (0x507c00), the same shape; the pack slot is always 0.
inline std::vector<unsigned char> buildBoothBuy(std::uint32_t crc, std::uint32_t tid, std::uint16_t boothSlot,
                                                std::uint32_t count) {
  return buildBoothDeal(0x13, crc, {{tid, boothSlot, 0, count}});
}

// C2S 0x2a: ends the action under way, a gather among them (0x4e5550; re/notes/action-manager.md).
inline std::array<unsigned char, 2> buildCancelAction() { return {0x2a, 0}; }

// C2S 0x2b: count element stones of a pack slot into the flyer worn (0x65c417; re/notes/flight-accel.md).
inline std::array<unsigned char, 7> buildFlyFuel(std::uint8_t packSlot, std::uint32_t count) {
  std::array<unsigned char, 7> b{0x2b, 0, packSlot};
  std::memcpy(b.data() + 3, &count, 4);
  return b;
}

}  // namespace tcg::payload
