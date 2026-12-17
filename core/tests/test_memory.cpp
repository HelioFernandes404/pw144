#include "platform/memory.h"

#include <unistd.h>
#include <catch_amalgamated.hpp>

using tcg::platform::ImageMemory;

TEST_CASE("ImageMemory reads within and across regions") {
  ImageMemory m;
  m.add(0x1000, std::vector<std::byte>(16, std::byte{1}));
  m.add(0x1010, std::vector<std::byte>(16, std::byte{2}));
  m.put<std::uint32_t>(0x1004, 0xdeadbeef);
  CHECK(m.u32(0x1004) == 0xdeadbeefu);
  auto cross = m.get<std::uint32_t>(0x100e);  // 2 bytes from each region
  REQUIRE(cross);
  CHECK(*cross == 0x02020101u);
  CHECK_FALSE(m.u32(0x101e));  // runs past the end
  CHECK_FALSE(m.u32(0x0ffe));  // starts before the first region
}

TEST_CASE("ProcMemory reads its own process") {
  static std::uint32_t marker = 0x5a5a1234;
  tcg::platform::ProcMemory m(::getpid());
  REQUIRE(m.ok());
  auto addr = reinterpret_cast<std::uintptr_t>(&marker);
  if (addr <= 0xffffffffu)
    CHECK(m.u32(static_cast<std::uint32_t>(addr)) == marker);
  else
    SUCCEED("64-bit address space: 32-bit reader cannot address this variable");
}
