#include "apps/daemon/daemon.h"

#include "apps/daemon/activity.h"
#include "apps/daemon/ai_hub.h"
#include "apps/daemon/client_control.h"
#include "apps/daemon/control_server.h"
#include "apps/daemon/daemon_bus.h"
#include "apps/daemon/gather_activity.h"
#include "apps/daemon/level_activity.h"
#include "apps/daemon/tk_activity.h"
#include "apps/daemon/world.h"
#include "features/bridge.h"
#include "features/challenge.h"
#include "features/host_monitor.h"
#include "features/login.h"
#include "features/payload_executor.h"
#include "features/session.h"
#include "observability/event_log.h"
#include "platform/files.h"
#include "platform/process.h"
#include "platform/unix_socket.h"

#include <unistd.h>
#include <cstdlib>

#include <iostream>
#include <memory>

namespace tcg::daemon {

using nlohmann::json;
namespace ev = tcg::events;

namespace {

std::vector<std::string> splitLines(const std::string& chunk, std::string& carry) {
  std::vector<std::string> out;
  carry += chunk;
  std::size_t pos;
  while ((pos = carry.find('\n')) != std::string::npos) {
    std::string line = carry.substr(0, pos);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    out.push_back(std::move(line));
    carry.erase(0, pos + 1);
  }
  if (carry.size() > 65536) carry.clear();
  return out;
}

std::unique_ptr<Activity> makeActivity(const Services& s) {
  switch (s.acc.mode) {
    case config::AccountConfig::Mode::Tk: return std::make_unique<TkActivity>(s);
    case config::AccountConfig::Mode::Farm: return std::make_unique<LevelActivity>(s);
    default: return std::make_unique<GatherActivity>(s);
  }
}

json minesJson(const std::vector<game::Mine>& mines) {
  json out = json::array();
  for (const auto& m : mines)
    out.push_back({{"id", m.id}, {"tid", m.tid}, {"name", m.info->name}, {"pos", {m.position.x, m.position.y, m.position.z}}});
  return out;
}

// The state every 10 s, and old files away every hour.
class LogKeeper {
 public:
  LogKeeper(observability::EventLog& log, const platform::Clock& clock)
      : log_(log), clock_(clock), nextPruneMs_(clock.monoMs() + 3600'000) {}
  void tick(const World& world, const std::function<json()>& status) {
    if (clock_.monoMs() >= nextSnapshotMs_) {
      auto s = status();
      if (world.view.mines) s["mines"] = minesJson(*world.view.mines);
      log_.snapshot(s);
      nextSnapshotMs_ = clock_.monoMs() + 10'000;
    }
    if (clock_.monoMs() >= nextPruneMs_) {
      log_.pruneOldLogs();
      nextPruneMs_ = clock_.monoMs() + 3600'000;
    }
  }

 private:
  observability::EventLog& log_;
  const platform::Clock& clock_;
  std::int64_t nextSnapshotMs_ = 0, nextPruneMs_;
};

std::unique_ptr<features::PayloadExecutor> makePayload(const Options& o, const platform::Clock& clock) {
  if (o.account.executor != config::AccountConfig::Executor::Payload || o.observe) return nullptr;
  return std::make_unique<features::PayloadExecutor>(o.account.payloadPort, clock);
}

}  // namespace

int run(const Options& o, const std::atomic<bool>& stop) {
  const auto& acc = o.account;
  platform::SystemClock clock;
  if (!o.observe && !platform::enableSubreaper()) std::cerr << "warning: PR_SET_CHILD_SUBREAPER failed\n";

  observability::EventLog log({acc.runDir, acc.id, acc.retentionDays, 120'000, acc.incidentCapBytes, 10 * 60'000, true}, clock);
  DaemonBus bus(log);
  Incidents incidents(log);
  installCommonIncidentHooks(bus, incidents);
  platform::UnixServer server(acc.socketPath);
  AiHub ai(o, server, bus, clock);

  // How the Daemon acts on the Client: the Payload, the Lua Bridge, or nothing (observe).
  features::BridgeExecutor bridge(acc.logsDir(), clock);
  auto payload = makePayload(o, clock);
  NullExecutor nullExec(bridge);
  features::ActionExecutor& exec = o.observe ? static_cast<features::ActionExecutor&>(nullExec)
                                   : payload ? static_cast<features::ActionExecutor&>(*payload)
                                             : static_cast<features::ActionExecutor&>(bridge);
  WineClient wine(acc, exec, clock);
  PassiveClient passive(wine);
  features::ClientControl& control = o.observe ? static_cast<features::ClientControl&>(passive) : wine;

  // What every mode has: the session, the Challenge, revive/inventory watch.
  features::SessionSupervisor session(acc.session, control, bus, clock, o.observe);
  features::LoginDriver login(acc.role, exec, bus, clock);
  features::ChallengeCoordinator challenge(acc.challenge, exec, ai.solver(), bus, clock, !o.observe);
  features::HostMonitor hostMonitor({}, exec, bus, clock);

  auto watch = std::make_unique<TickWatch>(log, stop, [] { std::_Exit(1); });
  wine.onWait([&] { watch->tick(); });
  Services services{acc, o.observe, o.startRoute && !o.observe, exec, bus, incidents, ai, clock, watch.get()};
  auto activity = makeActivity(services);

  World world;
  auto status = [&] {
    json j = {{"account", acc.id},
              {"version", o.version},
              {"mode", o.observe ? "observe" : "active"},
              {"activity", activity->name()},
              {"session", session.status()},
              {"host", hostMonitor.status()},
              {"challenge", challenge.status()},
              {"executor", payload ? "payload" : "bridge"},
              {"solver", ai.solverAvailable() ? ai.solverName() : ""}};
    world.describe(j);
    activity->describe(j);
    return j;
  };
  ControlServer control_server(server, services, session, challenge, *activity, status);

  bus.emit(ev::DaemonStarted{o.version, static_cast<std::int64_t>(::getpid()), o.hours});
  const auto endMs = o.hours > 0 ? clock.monoMs() + static_cast<std::int64_t>(o.hours * 3600'000) : INT64_MAX;
  platform::FileTail ecTail(acc.logsDir() / "EC.log", false);
  std::string ecCarry;
  LogKeeper logs(log, clock);

  while (!stop && clock.monoMs() < endMs) {
    platform::reapChildren();
    watch->tick();
    watch->phase("socket");
    control_server.serve(world, acc.tickMs);  // the pace: one tick (~6 ms of reading the Client) per tickMs at most
    ai.supervise();

    watch->phase("session");
    // Client signals, then memory.
    auto ecLines = splitLines(ecTail.readNew(), ecCarry);
    world.exec = exec.poll();
    session.tick(ecLines, world.exec.has_value());
    if (payload) {
      login.tick(session.state() == features::SessionSupervisor::State::LoggingIn, world.exec);
      session.setLoginStage(login.stage());
    }
    challenge.onLogLines(ecLines);
    auto pid = session.pid();
    incidents.setClientPid(pid);
    challenge.setClientPid(pid);
    watch->phase("memory");
    world.refresh(pid, clock);

    // What every mode does, then the activity.
    watch->phase("challenge");
    challenge.tick(world.exec && world.exec->challengeVisible);
    TickState t{session.ready() && world.exec.has_value(), challenge.active(), &hostMonitor};
    if (t.ready) hostMonitor.tick(world.vitals, world.inventory);
    if (hostMonitor.takeRelogRequest()) session.requestRelog("still dead after revive attempts");
    watch->phase("activity");
    activity->tick(world, t);
    if (activity->takeRelogRequest()) session.requestRelog("stuck on the Route");
    watch->phase("log");

    logs.tick(world, status);
  }
  watch->tick();
  watch->phase("shutdown");
  activity->shutdown();
  if (!o.keepClient && session.leave()) control.closeClient();  // what Wine leaves behind; a Client that stays is not killed
  ai.shutdown();
  bus.emit(ev::DaemonStopped{stop ? "signal" : "time_limit"});
  return 0;
}

}  // namespace tcg::daemon
