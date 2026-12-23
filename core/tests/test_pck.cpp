#include "game/pck.h"

#include <unistd.h>
#include <catch_amalgamated.hpp>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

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
  if (!std::filesystem::exists(original)) original = "/home/helio/pw144/The Classic PW 1.4.4/configs.pck";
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

TEST_CASE("a pck cut short is refused, never read past its end") {
  std::filesystem::path original = std::filesystem::path(TCG_SOURCE_DIR) / "The Classic PW 1.4.4" / "configs.pck";
  if (!std::filesystem::exists(original)) SKIP("original configs.pck not available");
  std::ifstream in(original, std::ios::binary);
  std::string all((std::istreambuf_iterator<char>(in)), {});
  auto cut = std::filesystem::temp_directory_path() / ("tcg-cut-" + std::to_string(::getpid()) + ".pck");
  for (std::size_t gone : {std::size_t{1}, std::size_t{100}, std::size_t{5000}}) {  // from before the trailer
    auto keep = all.size() - 272;
    std::ofstream(cut, std::ios::binary) << all.substr(0, keep - gone) << all.substr(keep);
    CHECK_THROWS(game::Pck(cut));
  }
  std::filesystem::remove(cut);
}
