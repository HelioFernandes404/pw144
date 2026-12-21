#pragma once
// The AI processes on the Daemon socket: the Challenge solver and the advisor AIs (ADR 0009).
// Keeps them alive, knows which socket client is which role, sends them requests.
#include "apps/daemon/daemon.h"
#include "features/challenge.h"
#include "observability/event_bus.h"
#include "platform/clock.h"
#include "platform/unix_socket.h"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace tcg::daemon {

class AiHub {
 public:
  AiHub(const Options& o, platform::UnixServer& server, observability::EventBus& bus, const platform::Clock& clock);

  features::SolverLink& solver() { return solver_; }
  bool solverAvailable() const { return solver_.available(); }
  const std::string& solverName() const { return solver_.name(); }
  bool isSolver(int client) const { return client >= 0 && client == solver_.client(); }

  // A hello from `client` with this role; false when the role is none of ours.
  bool attach(int client, const std::string& role, const std::string& name);
  // Socket clients that closed; returns the advisor roles that went away.
  std::vector<std::string> detach(const std::vector<int>& closed);
  // Restarts the solver and the advisors that are not connected (at most every 30 s).
  void supervise();
  void shutdown();

  bool available(const std::string& role) const;
  bool isFrom(const std::string& role, int client) const;
  bool send(const std::string& role, const nlohmann::json& message);

 private:
  class SocketSolver final : public features::SolverLink {
   public:
    explicit SocketSolver(platform::UnixServer& server) : server_(server) {}
    bool available() const override { return client_ >= 0; }
    void requestSolve(const nlohmann::json& req) override {
      if (client_ >= 0) server_.send(client_, req.dump());
    }
    platform::UnixServer& server_;
    int client_ = -1;
    std::string name_;
    int client() const { return client_; }
    const std::string& name() const { return name_; }
  };
  struct Link {
    std::string role;
    std::vector<std::string> command;
    int client = -1;
    std::string name;
    int pid = 0;
    std::int64_t spawnMs = -1'000'000;
  };
  const Link* find(const std::string& role) const;

  const Options& o_;
  platform::UnixServer& server_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  SocketSolver solver_;
  std::vector<Link> links_;
  int solverPid_ = 0;
  std::int64_t solverSpawnMs_ = 0;
};

}  // namespace tcg::daemon
