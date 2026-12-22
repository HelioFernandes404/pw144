#include "fakes.h"
#include "features/npc_service.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::NpcRequest;
using features::NpcService;

namespace {
struct Rig {
  platform::FakeClock clock;
  test::FakeExecutor exec;
  NpcService npc{{}, exec, clock};
  // Stands still until the hello goes out.
  void greet() {
    REQUIRE(npc.greet({1, 0, 1}, 7) == NpcService::Greet::Settling);
    clock.advance(1000);
    REQUIRE(npc.greet({1, 0, 1}, 7) == NpcService::Greet::Greeted);
  }
};
}  // namespace

TEST_CASE("npc service: a step while settling starts the wait over") {
  Rig r;
  CHECK(r.npc.greet({1, 0, 1}, 7) == NpcService::Greet::Settling);
  r.clock.advance(900);
  CHECK(r.npc.greet({2, 0, 1}, 7) == NpcService::Greet::Settling);
  r.clock.advance(900);
  CHECK(r.npc.greet({2, 0, 1}, 7) == NpcService::Greet::Settling);
  r.npc.moving();
  r.clock.advance(5000);
  CHECK(r.npc.greet({2, 0, 1}, 7) == NpcService::Greet::Settling);
  CHECK(r.exec.log.empty());
}

TEST_CASE("npc service: hello, gap, service; silence is retried once, then refused; dialog closed once each") {
  Rig r;
  const NpcRequest buy{NpcRequest::Kind::Buy, 14311, 2, 3};
  for (auto expected : {NpcService::Reply::Retry, NpcService::Reply::Refused}) {
    r.greet();
    CHECK(r.npc.send(buy) == NpcService::Send::Waiting);
    r.clock.advance(1500);
    CHECK(r.npc.send(buy) == NpcService::Send::Sent);
    CHECK(r.exec.last() == "buy 14311 2 3");
    CHECK(r.npc.overdue() == NpcService::Reply::Waiting);
    r.clock.advance(6001);
    CHECK(r.npc.overdue() == expected);
    CHECK(r.exec.last() == "command Win_NPC IDCANCEL");
  }
  r.npc.close();
  CHECK(r.exec.count("command") == 2);
  r.npc.reset();  // a new service has its tries back
  r.greet();
  r.npc.close();
  CHECK(r.exec.count("command") == 3);
}

TEST_CASE("nearest NPC: by tid, nearest first, within range") {
  std::vector<game::ServiceNpc> list(3);
  list[0].id = 1, list[0].tid = 5, list[0].position = {10, 0, 0};
  list[1].id = 2, list[1].tid = 5, list[1].position = {4, 0, 0};
  list[2].id = 3, list[2].tid = 6, list[2].position = {1, 0, 0};
  auto* n = features::nearestNpc(list, 5, {0, 0, 0}, 15);
  REQUIRE(n);
  CHECK(n->id == 2);
  CHECK_FALSE(features::nearestNpc(list, 5, {0, 0, 0}, 3));
  CHECK_FALSE(features::nearestNpc(std::nullopt, 5, {0, 0, 0}, 15));
}
