#pragma once
// The Daemon socket (docs/protocol/socket.md): hello, status, the reads and debug commands every
// mode has, the AIs' answers; the rest goes to the activity that owns it.
#include "apps/daemon/activity.h"
#include "apps/daemon/commands/commands.h"
#include "features/challenge.h"
#include "features/session.h"
#include "platform/unix_socket.h"

#include <functional>

namespace tcg::daemon {

class ControlServer {
 public:
  using StatusFn = std::function<nlohmann::json()>;
  ControlServer(platform::UnixServer& server, const Services& s, features::SessionSupervisor& session,
                features::ChallengeCoordinator& challenge, Activity& activity, StatusFn status);
  ControlServer(const ControlServer&) = delete;  // the table refers to this
  ControlServer& operator=(const ControlServer&) = delete;

  // Answers what arrived (waits at most waitMs), then forgets the clients that left.
  void serve(const World& w, int waitMs);

 private:
  void addOwnCommands();
  Reply hello(const Command& c);
  nlohmann::json questList(const World& w) const;

  platform::UnixServer& server_;
  Services s_;
  features::SessionSupervisor& session_;
  features::ChallengeCoordinator& challenge_;
  Activity& activity_;
  StatusFn status_;
  CommandTable table_;
};

}  // namespace tcg::daemon
