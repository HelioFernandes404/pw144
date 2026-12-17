#include "platform/dump.h"

#include <catch_amalgamated.hpp>
#include <filesystem>
#include <unistd.h>

TEST_CASE("image dump roundtrip keeps every region") {
  tcg::platform::ImageMemory m;
  m.add(0x400000, std::vector<std::byte>(4096, std::byte{7}));
  m.add(0x10a7000, std::vector<std::byte>(100, std::byte{9}));
  m.put<std::uint32_t>(0x10a7010, 0x12345678);
  auto path = std::filesystem::temp_directory_path() / ("tcg-dump-" + std::to_string(::getpid()) + ".zst");
  auto st = tcg::platform::writeImageDump(m, path);
  CHECK(st.regions == 2);
  CHECK(st.fileBytes < st.rawBytes);
  auto back = tcg::platform::loadDump(path);
  CHECK(back.regionCount() == 2);
  CHECK(back.u32(0x10a7010) == 0x12345678u);
  CHECK(back.totalBytes() == 4196);
  std::filesystem::remove(path);
}

TEST_CASE("process dump of self is loadable") {
  auto path = std::filesystem::temp_directory_path() / ("tcg-self-" + std::to_string(::getpid()) + ".zst");
  auto st = tcg::platform::writeProcessDump(::getpid(), path, 1);
  CHECK(st.regions > 3);
  auto img = tcg::platform::loadDump(path);
  CHECK(img.regionCount() == st.regions);
  std::filesystem::remove(path);
}
