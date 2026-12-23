#include "apps/daemon/daemon.h"

#include <atomic>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>

namespace {
std::atomic<bool> gStop{false};
void onSignal(int) { gStop = true; }

void usage() {
  std::cerr << "usage: tcgd --account N [--config FILE] [--root DIR] [--hours H] [--observe] [--no-route] [--no-solver] "
               "[--keep-client]\n"
               "  --observe   read-only: attach to the running Client, never launch/command/answer\n";
}
}  // namespace

int main(int argc, char** argv) {
  std::filesystem::path root = std::filesystem::current_path();
  std::filesystem::path configFile;
  int account = 1;
  bool noSolver = false;
  tcg::daemon::Options o;
  o.version = TCG_VERSION;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        usage();
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--account")
      account = std::stoi(next());
    else if (a == "--config")
      configFile = next();
    else if (a == "--root")
      root = next();
    else if (a == "--hours")
      o.hours = std::stod(next());
    else if (a == "--keep-client")
      o.keepClient = true;
    else if (a == "--observe")
      o.observe = true;
    else if (a == "--no-route")
      o.startRoute = false;
    else if (a == "--no-solver")
      noSolver = true;
    else if (a == "-h" || a == "--help") {
      usage();
      return 0;
    } else {
      usage();
      return 2;
    }
  }
  if (configFile.empty()) configFile = root / "config" / "accounts" / (std::to_string(account) + ".toml");
  try {
    o.account = tcg::config::loadAccount(configFile, root);
  } catch (const std::exception& e) {
    std::cerr << "config error: " << e.what() << "\n";
    return 2;
  }
  if (!o.observe && !noSolver) {
    o.solverCommand = {"node",      (root / "ai/packages/captcha/src/main.ts").string(),
                       "--account", std::to_string(o.account.id),
                       "--root",    root.string()};
    o.solverCwd = (root / "ai").string();
    for (auto [role, pkg] : {std::pair{"navigator-advisor", "navigator"}, std::pair{"quest-planner", "quest-planner"}})
      o.aiWorkers.push_back({role,
                             {"node", (root / "ai/packages" / pkg / "src/main.ts").string(), "--account",
                              std::to_string(o.account.id), "--root", root.string()}});
  }
  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);
  std::signal(SIGPIPE, SIG_IGN);
  try {
    return tcg::daemon::run(o, gStop);
  } catch (const std::exception& e) {
    std::cerr << "fatal: " << e.what() << "\n";
    return 1;
  }
}
