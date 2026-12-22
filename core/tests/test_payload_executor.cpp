#include "features/payload_executor.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <catch_amalgamated.hpp>
#include <cstring>
#include <thread>

using namespace tcg;

namespace {
struct Peer {
  int fd;
  explicit Peer(std::uint16_t port) {
    fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    REQUIRE(::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
  }
  ~Peer() { ::close(fd); }
  void send(std::uint8_t type, const std::string& body) {
    auto f = platform::encodeFrame(type, body);
    REQUIRE(::send(fd, f.data(), f.size(), 0) == static_cast<ssize_t>(f.size()));
  }
  platform::Frame recv() {
    std::uint32_t len = 0;
    REQUIRE(::recv(fd, &len, 4, MSG_WAITALL) == 4);
    std::string body(len, '\0');
    REQUIRE(::recv(fd, body.data(), len, MSG_WAITALL) == static_cast<ssize_t>(len));
    return {static_cast<std::uint8_t>(body[0]), body.substr(1)};
  }
};
void settle() { std::this_thread::sleep_for(std::chrono::milliseconds(30)); }
}  // namespace

TEST_CASE("payload executor: hello, readiness gate, commands") {
  platform::FakeClock clock;
  const std::uint16_t port = static_cast<std::uint16_t>(47300 + (::getpid() % 500));
  features::PayloadExecutor exec(port, clock);
  CHECK_FALSE(exec.poll());
  Peer p(port);
  p.send(features::kPayloadHello, "tcg-payload\t1\t300\t0.2.0");
  p.send(features::kPayloadState, "0\t0\t0\tverify: not code");
  settle();
  CHECK_FALSE(exec.poll());  // connected but build not verified: not an executor
  CHECK(exec.helloSeen());
  p.send(features::kPayloadState, "1\t1\t0\t");
  settle();
  auto st = exec.poll();
  REQUIRE(st);
  CHECK(st->challengeVisible);
  exec.setItemText("Win_TC144CaptchaMina", "DEFAULT_Edt_Resposta", "AB\t12");
  auto f = p.recv();
  CHECK(f.type == features::kPayloadCommand);
  CHECK(f.body.find("\tsettext\tWin_TC144CaptchaMina\tDEFAULT_Edt_Resposta\tAB 12") != std::string::npos);
  CHECK(exec.challengeImage("/tmp/challenge.ppm", 256, 64));
  auto img = p.recv();
  CHECK(img.type == features::kPayloadCommand);
  CHECK(img.body.find("\tcaptcha\t/tmp/challenge.ppm\t256\t64") != std::string::npos);
  clock.advance(6000);
  CHECK_FALSE(exec.poll());  // stale
}

TEST_CASE("payload executor rejects a wrong protocol") {
  platform::FakeClock clock;
  const std::uint16_t port = static_cast<std::uint16_t>(47900 + (::getpid() % 90));
  features::PayloadExecutor exec(port, clock);
  Peer p(port);
  p.send(features::kPayloadHello, "tcg-payload\t9\t1\tx");
  p.send(features::kPayloadState, "1\t0\t0\t");
  settle();
  CHECK_FALSE(exec.poll());
}

TEST_CASE("payload executor: state carries the last command's text result (probe)") {
  auto st = tcg::features::PayloadExecutor::parseState("1\t0\t42\t\t1 236.509 1.000 0.000");
  REQUIRE(st);
  CHECK(st->first);
  CHECK(st->second.lastDone == 42);
  CHECK(st->second.lastError.empty());
  CHECK(st->second.lastResult == "1 236.509 1.000 0.000");
  auto old = tcg::features::PayloadExecutor::parseState("1\t0\t7\tjump: not in world");
  REQUIRE(old);
  CHECK(old->second.lastResult.empty());
}
