#include "game/client_prep.h"
#include "game/navigator_blob.h"
#include "game/offsets.h"

#include <catch_amalgamated.hpp>
#include <fstream>

using namespace tcg;

TEST_CASE("navigator blob fits the MoveTo body exactly") {
  CHECK(embedded::kNavigatorPatch.size() == offsets::patches::navigator_size);
}

TEST_CASE("patching the original executable is deterministic") {
  std::filesystem::path exe = "/home/helio/The Classic Games/The Classic PW 1.4.4/ELEMENTCLIENT.EXE";
  if (!std::filesystem::exists(exe)) SKIP("original executable not available");
  std::ifstream in(exe, std::ios::binary);
  std::vector<char> raw((std::istreambuf_iterator<char>(in)), {});
  std::vector<std::byte> original(raw.size());
  std::memcpy(original.data(), raw.data(), raw.size());
  REQUIRE(game::sha256Hex(original) == offsets::kClientSha256);
  auto a = game::patchExecutable(original);
  auto b = game::patchExecutable(original);
  CHECK(a == b);
  CHECK(a != original);
  CHECK(a.size() == original.size());
  CHECK_THROWS(game::patchExecutable(a));  // refuses anything but build 2457
}
