#include "features/bridge.h"
#include "platform/files.h"

#include <unistd.h>
#include <catch_amalgamated.hpp>
#include <filesystem>

using namespace tcg;

TEST_CASE("bridge writes numbered commands and drops acked ones") {
  auto dir = std::filesystem::temp_directory_path() / ("tcg-bridge-" + std::to_string(::getpid()));
  std::filesystem::create_directories(dir);
  platform::FakeClock clock;
  features::BridgeExecutor b(dir, clock);
  b.moveTo({1.5f, 0, -2.25f});
  b.gather(0xc0101801u);
  auto cmd = *platform::readFile(dir / "bridge.cmd");
  CHECK(cmd.rfind("v1\n", 0) == 0);
  CHECK(cmd.find("\tmoveto\t1.50\t-2.25\t0.00\n") != std::string::npos);
  CHECK(cmd.find("\tgather\t-1072687103\n") != std::string::npos);  // signed for Lua

  auto firstSeq = cmd.substr(3, cmd.find('\t') - 3);
  platform::atomicWrite(dir / "bridge.state", "v1\t" + std::to_string(clock.epochMs() / 1000) + "\t0\t" + firstSeq + "\t\n");
  auto st = b.poll();
  REQUIRE(st);
  CHECK_FALSE(st->challengeVisible);
  cmd = *platform::readFile(dir / "bridge.cmd");
  CHECK(cmd.find("moveto") == std::string::npos);
  CHECK(cmd.find("gather") != std::string::npos);

  platform::atomicWrite(dir / "bridge.state", "v1\t12");  // partial write: last good state kept
  CHECK(b.poll());
  clock.advance(10'000);
  CHECK_FALSE(b.poll());  // stale report
  std::filesystem::remove_all(dir);
}

TEST_CASE("bridge state parser rejects garbage") {
  CHECK_FALSE(features::BridgeExecutor::parseState(""));
  CHECK_FALSE(features::BridgeExecutor::parseState("v0\t1\t0\t0"));
  auto s = features::BridgeExecutor::parseState("v1\t100\t1\t55\tboom");
  REQUIRE(s);
  CHECK(s->challengeVisible);
  CHECK(s->lastDone == 55u);
  CHECK(s->lastError == "boom");
}
