#include "fakes.h"
#include "features/session.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using State = features::SessionSupervisor::State;

namespace {
struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeClient client;
  features::SessionConfig cfg;
  std::unique_ptr<features::SessionSupervisor> s;
  explicit Rig(bool observe = false) { s = std::make_unique<features::SessionSupervisor>(cfg, client, bus, clock, observe); }
  void tick(std::vector<std::string> lines = {}, bool exec = true, std::int64_t ms = 1000) {
    clock.advance(ms);
    s->tick(lines, exec);
  }
};
}  // namespace

TEST_CASE("launches, clicks Escolher, reaches the world") {
  Rig r;
  r.tick();
  CHECK(r.client.launches == 1);
  CHECK(r.s->state() == State::LoggingIn);
  r.tick({}, true, 41000);
  CHECK(r.client.clicks == 1);
  r.tick({"... SetServerTime ..."});
  CHECK(r.s->state() == State::InWorld);
  CHECK_FALSE(r.s->ready());
  r.tick({}, true, 16000);
  CHECK(r.s->ready());
  CHECK(r.bus.named("session.in_world").size() == 1);
}

TEST_CASE("adopts a Client already running") {
  Rig r;
  r.client.pid = 42;
  r.tick();
  CHECK(r.client.launches == 0);
  CHECK(r.s->ready());
}

TEST_CASE("disconnect marker relogs and records restore") {
  Rig r;
  r.client.pid = 42;
  r.tick();
  r.tick({"CECGameSession::OnLinkBroken(x)"});
  CHECK(r.bus.named("session.disconnected").size() == 1);
  CHECK(r.client.launches == 1);
  r.tick({"DoOvertimeCheck(bStart=false, iCheckID=1"});
  CHECK(r.s->state() == State::InWorld);
  CHECK(r.bus.named("session.restored").size() == 1);
}

TEST_CASE("login timeout backs off 60, 120, 300, 600, 600") {
  Rig r;
  r.tick();
  std::vector<std::int64_t> waits;
  for (int i = 0; i < 5; ++i) {
    r.tick({}, true, 241000);
    REQUIRE(r.s->state() == State::Backoff);
    waits.push_back(r.bus.named("session.relogin_failed").back().fields["retry_in_s"]);
    r.tick({}, true, waits.back() * 1000);
    REQUIRE(r.s->state() == State::LoggingIn);
  }
  CHECK(waits == std::vector<std::int64_t>{60, 120, 300, 600, 600});
}

TEST_CASE("a refused login retries after the backoff, not at the timeout") {
  Rig r;
  r.tick();
  r.tick({"CECGameSession::OutputLinkSevError(iRetCode=9)"});  // leftover of the previous Client
  CHECK(r.s->state() == State::LoggingIn);
  r.tick({"[..] <!> Build version 2457"});
  r.s->setLoginStage("connecting");
  r.tick({"CECGameSession::OutputLinkSevError(iRetCode=10)"});
  CHECK(r.s->state() == State::Backoff);
  auto e = r.bus.named("session.relogin_failed").back();
  CHECK(e.fields["stage"] == "connecting");
  CHECK(e.fields["reason"].get<std::string>().find("iRetCode=10") != std::string::npos);
}

TEST_CASE("client exit and stale executor are drops") {
  Rig r;
  r.client.pid = 42;
  r.tick();
  r.client.pid.reset();
  r.client.startsProcess = false;
  r.tick();
  CHECK(r.bus.named("client.exited").size() == 1);

  Rig s;
  s.client.pid = 7;
  s.tick();
  s.tick({}, false, 121000);
  CHECK(s.bus.named("bridge.stale").size() == 1);
}

TEST_CASE("observe mode never launches") {
  Rig r(true);
  r.tick();
  r.tick({"OnLinkBroken"});
  CHECK(r.client.launches == 0);
  CHECK(r.client.closes == 0);
}
