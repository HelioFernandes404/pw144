#include "fakes.h"
#include "features/client_exit.h"
#include "features/session.h"

#include <catch_amalgamated.hpp>

using namespace tcg;

namespace {
struct Exit {
  platform::FakeClock clock;
  test::FakeExecutor exec;
  int endsAfter = 4;  // looks until the process is gone; -1: never
  int pauses = 0;
  bool run() {
    return features::exitByWindow(exec, clock,
                                  {[this] { return endsAfter < 0 || pauses < endsAfter; },
                                   [this] {
                                     ++pauses;
                                     clock.advance(200);
                                   }});
  }
};
}  // namespace

TEST_CASE("exit window: confirmed once, waits for the process to end") {
  Exit x;
  x.exec.state = features::ExecutorState{};
  CHECK(x.run());
  CHECK(x.pauses == 4);
  CHECK(x.exec.count("command Win_Message2 confirm") == 1);
}

TEST_CASE("exit window: gives up after the wait, at once without an executor or a window") {
  Exit x;
  x.endsAfter = -1;
  x.exec.state = features::ExecutorState{};
  CHECK_FALSE(x.run());
  CHECK(x.pauses == features::kExitWaitMs / 200);

  Exit hung;
  hung.exec.state.reset();
  CHECK_FALSE(hung.run());
  CHECK(hung.pauses == 0);
  CHECK(hung.exec.log.empty());

  Exit noWindow;
  noWindow.endsAfter = -1;
  noWindow.exec.state = features::ExecutorState{};
  noWindow.exec.state->lastError = "command: no dialog Win_Message2";
  CHECK_FALSE(noWindow.run());
  CHECK(noWindow.pauses == 1);
}

namespace {
struct Session {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeClient client;
  features::SessionSupervisor s{{}, client, bus, clock, false};
  Session() {
    client.pid = 42;
    tick();
  }
  void tick(std::vector<std::string> lines = {}, bool exec = true, std::int64_t ms = 1000) {
    clock.advance(ms);
    s.tick(lines, exec);
  }
};
}  // namespace

TEST_CASE("session: a requested relog leaves by the exit window, a lost connection does not") {
  Session a;
  a.s.requestRelog("cli");
  CHECK(a.client.exits == 1);
  CHECK(a.client.launches == 1);
  REQUIRE(a.bus.named("client.exit").size() == 1);
  CHECK(a.bus.named("client.exit")[0].fields["clean"] == true);

  Session b;
  b.tick({"OnLinkBroken"});
  CHECK(b.client.exits == 0);
  CHECK(b.client.launches == 1);
}

TEST_CASE("session: leaving is not tried on a hung Client or outside the world; a refusal falls back to closing") {
  Session hung;
  hung.tick({}, false, 6000);
  CHECK_FALSE(hung.s.leave());
  CHECK(hung.client.exits == 0);

  Session refused;
  refused.client.exitWorks = false;
  refused.s.requestRelog("cli");
  CHECK(refused.client.exits == 1);
  CHECK(refused.client.closes == 1);
  CHECK(refused.client.launches == 1);
  CHECK_FALSE(refused.s.leave());  // logging in now
  CHECK(refused.client.exits == 1);
}
