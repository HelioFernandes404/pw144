#pragma once
// tcgd: one Daemon per Account (ADR 0004). Single owner of the Account's state: supervises the
// session, reads the Client's memory, drives Route/Gathering and Challenge, serves
// run/account-N.sock (docs/protocol/socket.md) and writes observability (ADR 0007).
#include "config/config.h"

#include <atomic>
#include <string>
#include <vector>

namespace tcg::daemon {

struct Options {
  config::AccountConfig account;
  double hours = 0;         // 0 = forever
  bool keepClient = false;  // leave the game open when the Daemon ends
  bool observe = false;     // read-only: never launches, commands or answers
  bool startRoute = true;
  std::string version;
  // Challenge solver started and kept alive by the Daemon (empty = run it yourself).
  std::vector<std::string> solverCommand;
  std::string solverCwd;
  // Advisor AIs (ADR 0009), also kept alive by the Daemon: role -> command.
  struct AiWorker {
    std::string role;
    std::vector<std::string> command;
  };
  std::vector<AiWorker> aiWorkers;
};

int run(const Options& options, const std::atomic<bool>& stopFlag);

}  // namespace tcg::daemon
