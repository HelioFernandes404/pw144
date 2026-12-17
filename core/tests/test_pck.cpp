#include "game/pck.h"

#include <catch_amalgamated.hpp>
#include <cstring>
#include <filesystem>

using namespace tcg;

namespace {
std::vector<std::byte> bytes(const std::string& s) {
  std::vector<std::byte> b(s.size());
  std::memcpy(b.data(), s.data(), s.size());
  return b;
}
}  // namespace

// Uses the real archives when present (read only); copies go to /tmp.
TEST_CASE("replace keeps old entries and adds/overrides new ones") {
  std::filesystem::path original = std::filesystem::path(TCG_SOURCE_DIR) / "The Classic PW 1.4.4" / "configs.pck";
  if (!std::filesystem::exists(original)) original = "/home/helio/The Classic Games/The Classic PW 1.4.4/configs.pck";
  if (!std::filesystem::exists(original)) SKIP("original configs.pck not available");
  game::Pck pck(original);
  REQUIRE(pck.entries().size() > 10);
  auto* cfg = pck.find("configs\\element_client.cfg");
  REQUIRE(cfg);
  auto out = std::filesystem::temp_directory_path() / "tcg-test-configs.pck";
  pck.replace(out, {{"configs\\element_client.cfg", bytes("hello")}, {"configs\\tcg_new.txt", bytes("new file")}});
  game::Pck again(out);
  CHECK(again.entries().size() == pck.entries().size() + 1);
  CHECK(again.read(*again.find("configs\\element_client.cfg")) == bytes("hello"));
  CHECK(again.read(*again.find("configs\\tcg_new.txt")) == bytes("new file"));
  // an untouched entry still reads identically
  auto& e0 = pck.entries()[0];
  if (game::toLower(e0.path) != "configs\\element_client.cfg")
    CHECK(again.read(*again.find(game::toLower(e0.path))) == pck.read(e0));
  CHECK(std::filesystem::file_size(out) > std::filesystem::file_size(original));
  std::filesystem::remove(out);
}
