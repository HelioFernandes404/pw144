#pragma once
// tcgd: one Daemon per Account (ADR 0004). Single owner of the Account's state: supervises the
// session, reads the Client's memory, drives Route/Gathering and Challenge, serves
// run/account-N.sock (docs/protocol/socket.md) and writes observability (ADR 0007).
#include "config/config.h"

#include <atomic>

namespace tcg::daemon {

struct Options {
  config::AccountConfig account;
  double hours = 0;            // 0 = forever
  bool observe = false;        // read-only: never launches, commands or answers
  bool startRoute = true;
  std::string version;
};

int run(const Options& options, const std::atomic<bool>& stopFlag);

}  // namespace tcg::daemon
