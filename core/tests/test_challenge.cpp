#include "fakes.h"
#include "features/challenge.h"

#include <unistd.h>
#include <catch_amalgamated.hpp>
#include <filesystem>
#include <fstream>

using namespace tcg;

namespace {
struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  test::FakeSolver solver;
  features::ChallengeCoordinator c{{}, exec, solver, bus, clock};
  void tick(bool visible, std::int64_t ms = 250) {
    clock.advance(ms);
    c.tick(visible);
  }
};
}  // namespace

TEST_CASE("parses the EC.log challenge line") {
  auto o = features::ChallengeCoordinator::parseOpened(
      "TC144 captchamina: challenge 3, image 256x64 (fmt) control ok 256x64 at (672,421) shown 1");
  REQUIRE(o);
  CHECK(o->number == 3);
  CHECK(o->imageSize == std::array<int, 2>{256, 64});
  CHECK(o->imageRect == std::array<int, 4>{672, 421, 256, 64});
}

TEST_CASE("solves through SetItemText then OnCommand after 1.5 s") {
  Rig r;
  r.c.onLogLines({"TC144 captchamina: challenge 1, image 256x64 control ok 256x64 at (100,200) shown 1"});
  r.tick(true);
  r.tick(true, 800);
  REQUIRE(r.solver.requests.size() == 1);
  auto req = r.solver.requests[0];
  CHECK(req["dialog_rect"] == nlohmann::json::array({68, 142, 320, 340}));
  r.c.onAnswer(req["challenge_id"], 1, "ma 32n", "opus", 900);
  CHECK(r.exec.last() == "settext Win_TC144CaptchaMina DEFAULT_Edt_Resposta MA32N");
  r.tick(true, 300);  // 1.1 s open
  r.tick(true, 300);  // 1.4 s open: still too early
  CHECK(r.exec.count("command") == 0);
  r.tick(true, 300);
  CHECK(r.exec.last() == "command Win_TC144CaptchaMina confirmar");
  r.tick(false);
  auto closed = r.bus.named("challenge.closed");
  REQUIRE(closed.size() == 1);
  CHECK(closed[0].fields["outcome"] == "solved");
}

TEST_CASE("retries while the dialog stays open, gives up after max attempts") {
  Rig r;
  r.tick(true);
  for (int i = 0; i < 10; ++i) {
    r.tick(true, 1000);
    if (!r.solver.requests.empty() && r.solver.requests.size() > static_cast<std::size_t>(i)) {
      auto& q = r.solver.requests.back();
      r.c.onError(q["challenge_id"], q["attempt"], "opus", "refused");
    }
  }
  CHECK(r.solver.requests.size() == 4);
  r.tick(false);
  CHECK(r.bus.named("challenge.closed")[0].fields["outcome"] == "closed");
}

TEST_CASE("stale answers are ignored") {
  Rig r;
  r.tick(true);
  r.tick(true, 800);
  r.c.onAnswer("other", 1, "ABCDE", "opus", 1);
  CHECK(r.exec.log.empty());
}

TEST_CASE("challenge image logged before the dialog is placed uses the last placed position") {
  tcg::platform::FakeClock clock;
  test::FakeExecutor exec;
  test::FakeSolver solver;
  tcg::observability::RecordingBus bus;
  tcg::features::ChallengeConfig cfg;
  cfg.imageAt = {300, 400};
  tcg::features::ChallengeCoordinator c(cfg, exec, solver, bus, clock, true);
  c.onLogLines({"TC144 captchamina: challenge 3, image 256x64, control ok 256x64 at (32,58) shown 1"});
  CHECK(c.imageRect()[0] == 300);
  CHECK(c.imageRect()[1] == 400);
  c.onLogLines({"TC144 captchamina: challenge 4, image 256x64, control ok 256x64 at (331,399) shown 1"});
  c.onLogLines({"TC144 captchamina: challenge 5, image 256x64, control ok 256x64 at (32,58) shown 1"});
  CHECK(c.imageRect()[0] == 331);
  CHECK(c.imageRect()[1] == 399);
}

namespace {
struct PpmExecutor : test::FakeExecutor {
  bool write = true;
  bool supportsChallengeImage() const override { return true; }
  bool challengeImage(const std::string& path, int width, int height) override {
    log.push_back("image " + path + " " + std::to_string(width) + "x" + std::to_string(height));
    if (write) std::ofstream(path, std::ios::binary) << "P6\n256 64\n255\n";
    return true;
  }
};
std::filesystem::path tempDir(const char* name) {
  auto dir = std::filesystem::temp_directory_path() / ("tcg-test-" + std::to_string(::getpid()) + "-" + name);
  std::filesystem::remove_all(dir);
  return dir;
}
}  // namespace

TEST_CASE("passes the payload Challenge image path to the solver") {
  auto dir = tempDir("challenge");
  platform::FakeClock clock;
  PpmExecutor exec;
  test::FakeSolver solver;
  observability::RecordingBus bus;
  features::ChallengeConfig cfg;
  cfg.imageDir = dir;
  features::ChallengeCoordinator c(cfg, exec, solver, bus, clock);
  c.onLogLines({"TC144 captchamina: challenge 1, image 256x64 control ok 256x64 at (100,200) shown 1"});
  c.tick(true);
  clock.advance(800);
  c.tick(true);
  CHECK(exec.last().find("image ") == 0);
  REQUIRE(solver.requests.empty());  // waits for the PPM file to appear
  clock.advance(20);
  c.tick(true);
  REQUIRE(solver.requests.size() == 1);
  auto req = solver.requests[0];
  REQUIRE(req.contains("image_path"));
  CHECK(std::filesystem::exists(req["image_path"].get<std::string>()));
  c.onAnswer(req["challenge_id"], 1, "AB12C", "sonnet", 10);
  CHECK(exec.last() == "settext Win_TC144CaptchaMina DEFAULT_Edt_Resposta AB12C");
  std::filesystem::remove_all(dir);
}

TEST_CASE("falls back to the screenshot when the payload image does not appear") {
  auto dir = tempDir("missing");
  platform::FakeClock clock;
  PpmExecutor exec;
  exec.write = false;
  test::FakeSolver solver;
  observability::RecordingBus bus;
  features::ChallengeConfig cfg;
  cfg.imageDir = dir;
  cfg.imageTimeoutMs = 100;
  features::ChallengeCoordinator c(cfg, exec, solver, bus, clock);
  c.onLogLines({"TC144 captchamina: challenge 1, image 256x64 control ok 256x64 at (100,200) shown 1"});
  c.tick(true);
  clock.advance(800);
  c.tick(true);
  clock.advance(20);
  c.tick(true);
  CHECK(solver.requests.empty());
  clock.advance(100);
  c.tick(true);
  REQUIRE(solver.requests.size() == 1);
  CHECK_FALSE(solver.requests[0].contains("image_path"));
  CHECK(solver.requests[0].contains("image_rect"));
  std::filesystem::remove_all(dir);
}
