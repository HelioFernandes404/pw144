#include "fakes.h"
#include "features/login.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::decideLogin;
using features::LoginView;

namespace {
struct RawExecutor : test::FakeExecutor {
  bool raw(const std::string& v) override { return log.push_back("raw " + v), true; }
};
LoginView characters(int roles, int selected, int wanted = -1, int page = 0) {
  LoginView v;
  v.loginUi = v.characterList = v.rolesReady = true;
  v.roles = roles;
  v.selectedRole = selected;
  v.wantedRole = wanted;
  v.rolePage = page;
  return v;
}
}  // namespace

TEST_CASE("login state result is parsed; anything else is ignored") {
  auto v = LoginView::parse("login 1 1 0 12 3 0 0 0 0 0 0 -1 0 -1 0");
  REQUIRE(v);
  CHECK((v->loginUi && v->serverList && !v->characterList));
  CHECK((v->serverCur == 0 && v->serverCount == 12 && v->savedServer == 3 && v->selectedRole == -1));
  REQUIRE(LoginView::parse("login 0"));
  CHECK_FALSE(LoginView::parse("login 0")->loginUi);
  CHECK_FALSE(LoginView::parse(""));
  CHECK_FALSE(LoginView::parse("login 1 1 0"));
  CHECK_FALSE(LoginView::parse("1 12.000 0.990 0.000"));  // a probe's result
}

TEST_CASE("server list: confirm needs a selected line, else the saved server") {
  LoginView v;
  v.loginUi = v.serverList = true;
  v.serverCount = 5;
  v.serverCur = 0;
  CHECK(decideLogin(v, "").command == "confirm");
  v.serverCur = -1;
  v.savedServer = 2;
  CHECK(decideLogin(v, "").command == "IDCANCEL");
  v.savedServer = -1;
  CHECK(decideLogin(v, "").dialog.empty());
}

TEST_CASE("character list: enters without a configured role, selects a configured one, never a wrong one") {
  CHECK(decideLogin(characters(2, 1), "").command == "confirm");
  CHECK(decideLogin(characters(2, -1), "").command == "char1");
  CHECK(decideLogin(characters(3, 0, 2), "Heliox").command == "char3");
  CHECK(decideLogin(characters(10, 9, 1, 8), "Heliox").command == "char-6");  // other page: atol(-6) + 8 - 1 = 1
  CHECK(decideLogin(characters(3, 2, 2), "Heliox").command == "confirm");
  auto missing = decideLogin(characters(3, 0), "Heliox");
  CHECK((missing.stage == "role_not_found" && missing.dialog.empty()));
}

TEST_CASE("character list: closes the password hint first, waits for the roles and the world") {
  auto v = characters(1, 0);
  v.passwordHint = true;
  CHECK(decideLogin(v, "").dialog == "Win_PwdHint");
  v.passwordHint = false;
  v.rolesReady = false;
  CHECK(decideLogin(v, "").dialog.empty());
  v.rolesReady = v.entering = true;
  CHECK(decideLogin(v, "").dialog.empty());
}

TEST_CASE("driver: holds, acts, retries, reports each stage once, idle outside the login") {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  RawExecutor exec;
  features::LoginDriver d("Heliox", exec, bus, clock);
  features::ExecutorState st;
  st.lastResult = "login 1 1 0 5 0 0 0 0 0 0 0 -1 0 -1 0";
  auto run = [&](int ms) {
    for (int t = 0; t < ms; t += 100) {
      clock.advance(100);
      d.tick(true, st);
    }
  };
  d.tick(false, st);
  CHECK(exec.log.empty());
  run(900);
  CHECK(exec.count("raw loginstate\tHeliox") == 2);
  CHECK(exec.count("command") == 0);
  run(400);
  CHECK(exec.count("command Win_LoginServerList confirm") == 1);
  run(5000);
  CHECK(exec.count("command Win_LoginServerList confirm") == 2);
  st.lastResult = "login 1 0 0 5 0 0 1 0 0 0 0 -1 0 -1 0";
  run(8000);
  CHECK(exec.count("command") == 2);
  CHECK(d.stage() == "connecting");
  CHECK(bus.named("session.login_stage").size() == 2);
}
