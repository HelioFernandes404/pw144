#include "apps/daemon/ai_hub.h"

#include "observability/events.h"
#include "platform/process.h"

#include <iostream>

namespace tcg::daemon {

namespace ev = tcg::events;
constexpr int kSocketProtocol = 1;

AiHub::AiHub(const Options& o, platform::UnixServer& server, observability::EventBus& bus, const platform::Clock& clock)
    : o_(o), server_(server), bus_(bus), clock_(clock), solver_(server) {
  for (const auto& w : o.aiWorkers) links_.push_back(Link{w.role, w.command, -1, {}, 0, -1'000'000});
}

bool AiHub::attach(int client, const std::string& role, const std::string& name) {
  if (role == "challenge-solver") {
    solver_.client_ = client;
    solver_.name_ = name.empty() ? "solver" : name;
    bus_.emit(ev::SolverConnected{kSocketProtocol, solver_.name_});
    return true;
  }
  for (auto& l : links_)
    if (l.role == role) {
      l.client = client;
      l.name = name.empty() ? role : name;
      bus_.emit(ev::AiConnected{l.role, l.name});
      return true;
    }
  return false;
}

std::vector<std::string> AiHub::detach(const std::vector<int>& closed) {
  std::vector<std::string> gone;
  for (int c : closed) {
    if (c == solver_.client_) {
      solver_.client_ = -1;
      bus_.emit(ev::SolverDisconnected{solver_.name_});
    }
    for (auto& l : links_)
      if (l.client == c) {
        l.client = -1;
        bus_.emit(ev::AiDisconnected{l.role});
        gone.push_back(l.role);
      }
  }
  return gone;
}

void AiHub::supervise() {
  for (auto& l : links_)
    if (l.client < 0 && clock_.monoMs() - l.spawnMs > 30'000 && (l.pid == 0 || !platform::alive(l.pid))) {
      try {
        l.pid = platform::spawn({l.command, {}, o_.solverCwd, (o_.account.runDir / (l.role + ".out")).string(), true});
      } catch (const std::exception& e) {
        std::cerr << l.role << " spawn failed: " << e.what() << "\n";
      }
      l.spawnMs = clock_.monoMs();
    }
  if (!o_.solverCommand.empty() && !solver_.available() && clock_.monoMs() - solverSpawnMs_ > 30'000 &&
      (solverPid_ == 0 || !platform::alive(solverPid_))) {
    try {
      solverPid_ = platform::spawn({o_.solverCommand, {}, o_.solverCwd, (o_.account.runDir / "solver.out").string(), true});
    } catch (const std::exception& e) {
      std::cerr << "solver spawn failed: " << e.what() << "\n";
    }
    solverSpawnMs_ = clock_.monoMs();
  }
}

void AiHub::shutdown() {
  if (solverPid_ > 0) platform::terminate(solverPid_);
  for (auto& l : links_)
    if (l.pid > 0) platform::terminate(l.pid);
}

const AiHub::Link* AiHub::find(const std::string& role) const {
  for (const auto& l : links_)
    if (l.role == role) return &l;
  return nullptr;
}

bool AiHub::available(const std::string& role) const {
  const auto* l = find(role);
  return l && l->client >= 0;
}

bool AiHub::isFrom(const std::string& role, int client) const {
  const auto* l = find(role);
  return l && l->client >= 0 && l->client == client;
}

bool AiHub::send(const std::string& role, const nlohmann::json& message) {
  const auto* l = find(role);
  return l && l->client >= 0 && server_.send(l->client, message.dump());
}

}  // namespace tcg::daemon
