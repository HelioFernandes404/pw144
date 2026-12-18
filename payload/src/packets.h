#pragma once
// Pure C2S packet builders (no Windows, no Client memory): unit-tested by core/tests/test_packets.cpp.
#include <array>
#include <cstdint>
#include <cstring>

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

}  // namespace tcg::payload
