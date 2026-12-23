#include "apps/daemon/client_control.h"

#include "features/client_exit.h"
#include "platform/desktop.h"
#include "platform/files.h"
#include "platform/process.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <stdexcept>
#include <thread>

namespace tcg::daemon {

namespace fs = std::filesystem;

int WineClient::launch() {
  auto user = platform::keyringLookup(c_.keyringApp, "usuario");
  auto pass = platform::keyringLookup(c_.keyringApp, "senha");
  if (!user || !pass) throw std::runtime_error("credentials missing in keyring (app " + c_.keyringApp + ")");
  fs::create_directories(c_.runDir);
  // EC.log is rewritten by every Client start; Wine double-forks, the Daemon (subreaper)
  // stays the Client's ancestor so /proc/<pid>/mem is readable under ptrace_scope=1.
  platform::SpawnOptions o;
  o.argv = {"wine",         "ELEMENTCLIENT.EXE", "startbypatcher",  "user:" + *user,
            "pwd:" + *pass, "area:" + c_.area,   "role:" + c_.role, "console:1"};
  // No vsync wait: on a hidden workspace the compositor stops frame callbacks and a blocking
  // present would stall the Client's game loop (the character then walks at ~0.5 m/s).
  o.env = {{"WINEPREFIX", c_.wineprefix.string()},
           {"WINEDEBUG", "-all"},
           {"DXVK_CONFIG", "d3d9.presentInterval = 0; d3d9.maxFrameRate = 60; dxgi.syncInterval = 0; dxgi.maxFrameRate = 60"}};
  if (c_.executor == config::AccountConfig::Executor::Payload) {
    o.env.emplace_back("WINEDLLOVERRIDES", "version=n,b");
    o.env.emplace_back("TCG_PAYLOAD_PORT", std::to_string(c_.payloadPort));
  }
  o.cwd = c_.copy.string();
  o.logPath = (c_.runDir / "client.out").string();
  launcher_ = platform::spawn(o);
  return launcher_;
}

std::optional<int> WineClient::clientPid() {
  std::error_code ec;
  for (auto& e : fs::directory_iterator("/proc", ec)) {
    auto name = e.path().filename().string();
    if (name.empty() || !std::all_of(name.begin(), name.end(), ::isdigit)) continue;
    int pid = std::stoi(name);
    if (platform::readComm(pid) != "ELEMENTCLIENT.E" || !platform::alive(pid)) continue;
    std::error_code ec2;
    auto cwd = fs::read_symlink(e.path() / "cwd", ec2);
    if (!ec2 && fs::equivalent(cwd, c_.copy, ec2)) return pid;
  }
  return std::nullopt;
}

bool WineClient::exitClient() {
  auto pause = [this] {
    if (onWait_) onWait_();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    platform::reapChildren();
  };
  return features::exitByWindow(exec_, clock_, {[this] { return clientPid().has_value(); }, pause});
}

void WineClient::closeClient() {
  for (int round = 0; round < 25; ++round) {
    auto pid = clientPid();
    if (!pid) break;
    platform::terminate(*pid, round >= 20);
    std::this_thread::sleep_for(std::chrono::seconds(1));
    platform::reapChildren();
  }
  if (launcher_ > 0) {
    ::kill(-launcher_, SIGTERM);  // launcher's session (wine start.exe)
    launcher_ = 0;
  }
  platform::reapChildren();
}

void WineClient::clickChoose() {
  if (c_.executor == config::AccountConfig::Executor::Payload) return;
  platform::clickWindow(c_.windowClass, c_.chooseX, c_.chooseY);
}

}  // namespace tcg::daemon
