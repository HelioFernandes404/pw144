#include "apps/daemon/daemon.h"

#include "features/bridge.h"
#include "features/challenge.h"
#include "features/farm.h"
#include "features/gathering.h"
#include "features/host_monitor.h"
#include "features/hunting_grounds.h"
#include "features/navigator.h"
#include "features/payload_executor.h"
#include "features/questing.h"
#include "features/session.h"
#include "features/tk.h"
#include "game/map_mines.h"
#include "game/market.h"
#include "game/mobs.h"
#include "game/movemap.h"
#include "game/quests.h"
#include "game/reader.h"
#include "game/teleports.h"
#include "game/terrain.h"
#include "game/weapons.h"
#include "observability/event_log.h"
#include "platform/desktop.h"
#include "platform/files.h"
#include "platform/memory.h"
#include "platform/process.h"
#include "platform/unix_socket.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <thread>

namespace tcg::daemon {

namespace fs = std::filesystem;
namespace ev = tcg::events;
using nlohmann::json;

namespace {

constexpr int kSocketProtocol = 1;

// ------------------------------------------------------------------ Client control
class WineClient final : public features::ClientControl {
 public:
  explicit WineClient(const config::AccountConfig& c) : c_(c) {}

  int launch() override {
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

  std::optional<int> clientPid() override {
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

  void closeClient() override {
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

  // Payload: the server list's own "confirm" command (works on a hidden workspace). Bridge:
  // the Lua Bridge is not loaded before login, so the pre-existing synthetic click remains.
  void clickChoose() override {
    if (native_) {
      native_->dialogCommand("Win_LoginServerList", "confirm");
      // "Lembre-se: troque sua senha" (CDlgPwdHint) on the character list blocks the autologin's
      // Enter; its IDCANCEL/IDOK both just close it (command map 0x43f9b0; re/notes/login-dialogs.md).
      native_->dialogCommand("Win_PwdHint", "IDCANCEL");
    } else
      platform::clickWindow(c_.windowClass, c_.chooseX, c_.chooseY);
  }
  void useNative(features::ActionExecutor* exec) { native_ = exec; }

 private:
  features::ActionExecutor* native_ = nullptr;
  const config::AccountConfig& c_;
  int launcher_ = 0;
};

// Observe mode: never touches the Client.
class PassiveClient final : public features::ClientControl {
 public:
  explicit PassiveClient(WineClient& finder) : finder_(finder) {}
  int launch() override { return 0; }
  std::optional<int> clientPid() override { return finder_.clientPid(); }
  void closeClient() override {}
  void clickChoose() override {}

 private:
  WineClient& finder_;
};

class NullExecutor final : public features::ActionExecutor {
 public:
  explicit NullExecutor(features::ActionExecutor& reader) : reader_(reader) {}
  std::optional<features::ExecutorState> poll() override { return reader_.poll(); }
  void moveTo(const platform::Vec3&) override {}
  void gather(std::uint32_t) override {}
  void stop() override {}
  void setItemText(const std::string&, const std::string&, const std::string&) override {}
  void dialogCommand(const std::string&, const std::string&) override {}

 private:
  features::ActionExecutor& reader_;
};

// ------------------------------------------------------------------ bus with incident hooks
class DaemonBus final : public observability::EventBus {
 public:
  using Hook = std::function<void(std::string_view, const json&)>;
  DaemonBus(observability::EventLog& log) : log_(log) {}
  void publish(std::string_view name, std::string_view component, json fields) override {
    json copy = fields;
    log_.publish(name, component, std::move(fields));
    if (hook_) hook_(name, copy);
  }
  void setHook(Hook h) { hook_ = std::move(h); }

 private:
  observability::EventLog& log_;
  Hook hook_;
};

// ------------------------------------------------------------------ solver link over the socket
class SocketSolver final : public features::SolverLink {
 public:
  explicit SocketSolver(platform::UnixServer& server) : server_(server) {}
  bool available() const override { return client_ >= 0; }
  void requestSolve(const json& req) override {
    if (client_ >= 0) server_.send(client_, req.dump());
  }
  void attach(int client, std::string name) {
    client_ = client;
    name_ = std::move(name);
  }
  bool detach(int client) {
    if (client != client_) return false;
    client_ = -1;
    return true;
  }
  int client() const { return client_; }
  const std::string& name() const { return name_; }

 private:
  platform::UnixServer& server_;
  int client_ = -1;
  std::string name_;
};

// An advisor AI process on the socket (ADR 0009).
struct AiLink {
  std::string role;
  std::vector<std::string> command;
  int client = -1;
  std::string name;
  int pid = 0;
  std::int64_t spawnMs = -1'000'000;
  bool available() const { return client >= 0; }
};

// What the Navigator advisor sees: structured facts and a text map around the character, north up,
// 4 m cells: '.' walkable, '#' wall/steep, '~' water, 'H' hazard, '@' character, 'G' goal ('g' on
// the edge toward a goal outside the map), '?' unknown.
json navSituationJson(const features::NavSituation& s, game::MoveMap* moves, game::Terrain* terrain, float water) {
  constexpr int kHalf = 20;
  constexpr float kCell = 4;
  const auto& p = s.position;
  float gdx = s.destination.x - p.x, gdz = s.destination.z - p.z;
  float gl = std::max(std::abs(gdx), std::abs(gdz));
  int gc = kHalf, gr = kHalf;
  bool goalIn = gl <= kHalf * kCell;
  float k = goalIn ? 1.0F / kCell : static_cast<float>(kHalf) / std::max(gl, 1.0F);
  gc += static_cast<int>(std::lround(gdx * k));
  gr -= static_cast<int>(std::lround(gdz * k));
  json rows = json::array();
  for (int r = -kHalf; r <= kHalf; ++r) {
    std::string row;
    for (int c = -kHalf; c <= kHalf; ++c) {
      float x = p.x + static_cast<float>(c) * kCell, z = p.z - static_cast<float>(r) * kCell;
      char ch = '?';
      auto h = terrain ? terrain->height(x, z) : std::nullopt;
      if (h && *h < water - 0.3F)
        ch = '~';
      else if (auto w = moves ? moves->walkable(x, z) : std::nullopt)
        ch = *w ? '.' : '#';
      else if (h) {
        float steep = 0;
        for (auto [dx, dz] : {std::pair{kCell, 0.0F}, {-kCell, 0.0F}, {0.0F, kCell}, {0.0F, -kCell}})
          if (auto n = terrain->height(x + dx, z + dz)) steep = std::max(steep, std::abs(*n - *h));
        ch = steep > 2.8F ? '#' : '.';
      }
      for (const auto& hz : s.hazards)
        if (std::hypot(hz.x - x, hz.z - z) < hz.r) ch = 'H';
      if (r == 0 && c == 0)
        ch = '@';
      else if (r + kHalf == gr && c + kHalf == gc)
        ch = goalIn ? 'G' : 'g';
      row += ch;
    }
    rows.push_back(row);
  }
  json hz = json::array();
  for (const auto& h : s.hazards) hz.push_back({h.x, h.z, h.r});
  auto ground = terrain ? terrain->height(p.x, p.z) : std::nullopt;
  return {{"purpose", s.purpose},
          {"position", {p.x, p.y, p.z}},
          {"ground_height", ground ? json(*ground) : json(nullptr)},
          {"water_level", water},
          {"destination", {s.destination.x, s.destination.z}},
          {"attempts", s.attempts},
          {"signal", s.signal},
          {"recall_ready", s.recallReady},
          {"hazards", hz},
          {"map", {{"cell_m", kCell}, {"north_up", true}, {"rows", rows}}}};
}

// Perfect World class ids (the Client's profession enum; PT-BR names on The Classic).
std::string className(int cls) {
  static const char* names[] = {"blademaster (Guerreiro)", "wizard (Mago)",       "psychic (Místico)",
                                "venomancer (Feiticeira)", "barbarian (Bárbaro)", "assassin (Mercenário)",
                                "archer (Arqueiro)",       "cleric (Sacerdote)"};
  return cls >= 0 && cls < 8 ? names[cls] : "unknown";
}

std::filesystem::path hazardsPath(const config::AccountConfig& acc) {
  return acc.runDir.parent_path() / "shared" / "hazards-world.json";
}

// A learned hazard expires after a day: a false one (a bug, a player in the way) must not block
// a street for every Account forever; a real one is learned again on the next trip.
constexpr std::int64_t kHazardTtlS = 24 * 3600;

std::int64_t unixNow() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::vector<game::Hazard> loadHazards(const std::filesystem::path& path) {
  std::vector<game::Hazard> out;
  auto now = unixNow();
  if (std::ifstream in(path); in) {
    auto j = json::parse(in, nullptr, false);
    if (j.is_array())
      for (const auto& h : j) {
        if (!h.is_array() || h.size() < 3) continue;
        std::int64_t seen = h.size() >= 4 ? h[3].get<std::int64_t>() : now;
        if (now - seen > kHazardTtlS) continue;
        out.push_back({h[0].get<float>(), h[1].get<float>(), h[2].get<float>(), seen});
      }
  }
  return out;
}

// Merges ours into the shared file (other Accounts write it too).
void saveHazards(const std::filesystem::path& path, const std::vector<game::Hazard>& ours) {
  auto all = loadHazards(path);
  auto now = unixNow();
  for (auto h : ours) {
    if (h.seenS == 0) h.seenS = now;
    if (now - h.seenS > kHazardTtlS) continue;
    if (std::none_of(all.begin(), all.end(), [&](const game::Hazard& o) { return std::hypot(o.x - h.x, o.z - h.z) < 1; }))
      all.push_back(h);
  }
  json j = json::array();
  for (const auto& h : all) j.push_back({h.x, h.z, h.r, h.seenS});
  std::filesystem::create_directories(path.parent_path());
  auto tmp = path;
  tmp += ".tmp";
  std::ofstream(tmp) << j.dump();
  std::filesystem::rename(tmp, path);
}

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

}  // namespace

int run(const Options& o, const std::atomic<bool>& stop) {
  const auto& acc = o.account;
  platform::SystemClock clock;
  if (!o.observe && !platform::enableSubreaper()) std::cerr << "warning: PR_SET_CHILD_SUBREAPER failed\n";

  observability::EventLog log({acc.runDir, acc.id, acc.retentionDays, 120'000, acc.incidentCapBytes, 10 * 60'000, true}, clock);
  DaemonBus bus(log);
  platform::UnixServer server(acc.socketPath);
  SocketSolver solver(server);

  features::BridgeExecutor bridge(acc.logsDir(), clock);
  std::unique_ptr<features::PayloadExecutor> payload;
  if (acc.executor == config::AccountConfig::Executor::Payload && !o.observe)
    payload = std::make_unique<features::PayloadExecutor>(acc.payloadPort, clock);
  NullExecutor nullExec(bridge);
  features::ActionExecutor& exec = o.observe ? static_cast<features::ActionExecutor&>(nullExec)
                                   : payload ? static_cast<features::ActionExecutor&>(*payload)
                                             : static_cast<features::ActionExecutor&>(bridge);

  WineClient wine(acc);
  if (payload) wine.useNative(payload.get());
  PassiveClient passive(wine);
  features::ClientControl& control = o.observe ? static_cast<features::ClientControl&>(passive) : wine;

  features::SessionSupervisor session(acc.session, control, bus, clock, o.observe);
  features::GatheringEngine gathering(acc.route, exec, bus, clock);
  features::HostMonitor hostMonitor({}, exec, bus, clock);
  // farmMode: the level infrastructure (data, Navigator, Auto Farm), for Auto Farm/Quest and TK.
  const bool tkMode = acc.mode == config::AccountConfig::Mode::Tk;
  const bool levelMode = acc.mode == config::AccountConfig::Mode::Farm;  // Auto Farm / Auto Quest commands
  const bool farmMode = levelMode || tkMode;
  std::unordered_map<std::uint32_t, game::MonsterTemplate> templates;
  auto farmConfig = acc.farm;
  features::QuestConfig questConfig;
  std::shared_ptr<game::MoveMap> moves;
  std::shared_ptr<game::Terrain> terrain;
  std::unordered_map<std::uint32_t, game::MonsterTemplate> monsterInfo;
  constexpr float kWaterLevel = 216;  // sea surface around the start islands (live probe); per map later
  features::NavConfig navConfig;
  navConfig.allowFly = true;  // long trips without a good teleport route take off (re/notes/flight.md)
  if (tkMode) {               // TK flies first: up, straight, down (docs/design/phase-0.8-tk.md)
    navConfig.flyMinWalkM = acc.tk.flyMinM;
    navConfig.flyAltitudeM = acc.tk.flyAltitudeM;
  } else if (!farmMode && acc.route.flyMinM > 0) {  // Route by air: up, straight, down to each Mine
    navConfig.flyMinWalkM = acc.route.flyMinM;
    navConfig.flyAltitudeM = acc.route.flyAltitudeM;
  }
  game::TeleportNetwork teleports;  // far trips go through teleporters (re/notes/quests.md)
  if (farmMode) {
    try {
      teleports = game::loadTeleportNetwork(acc.skillTable.parent_path() / "teleporters.json",
                                            acc.original / "maps" / "world" / "world_targets.txt");
      if (!teleports.empty()) navConfig.teleports = &teleports;
    } catch (const std::exception& e) {
      std::cerr << "warning: no teleports: " << e.what() << "\n";
    }
    auto mobData = game::loadMobData(acc.original);
    questConfig.catalog = game::loadTaskFile(acc.original / "data" / "tasks.data");
    // TK is its own activity (features/tk.h): Auto Quest leaves its Tasks alone.
    questConfig.excludedRoots = features::tkRoots();

    moves = std::make_shared<game::MoveMap>(acc.original / "maps" / "world" / "movemap");
    terrain = std::make_shared<game::Terrain>(acc.original / "maps" / "world");
    // Movemap (buildings included) when both ends share an island, else the terrain (swims to beaches).
    // Islands a swim was planned between: one landing serves every point of both islands.
    struct Crossing {
      float ax, az, bx, bz;
      bool ok;
    };
    auto crossings = std::make_shared<std::vector<Crossing>>();
    navConfig.plan = [moves, terrain, crossings](float ax, float az, float bx, float bz, const std::vector<game::Hazard>& avoid) {
      std::vector<features::NavLeg> legs;
      game::TerrainRouteOptions opt;
      opt.waterLevel = kWaterLevel;
      opt.walkable = [moves](float x, float z) { return moves->land(x, z); };
      // Terrain first: the movemap alone climbs slopes the character slides on.
      for (const auto& l : terrain->route(ax, az, bx, bz, opt, avoid)) legs.push_back({l.x, l.z, l.swim});
      if (legs.empty() && moves->connected(ax, az, bx, bz).value_or(false))
        for (auto [x, z] : moves->route(ax, az, bx, bz, avoid)) legs.push_back({x, z, false});
      if (legs.empty()) {
        auto add = [&](float tx, float tz) {
          for (float margin : {150.0F, 800.0F}) {  // a detour along the coast needs the wide search
            opt.marginM = margin;
            for (const auto& l : terrain->route(ax, az, tx, tz, opt, avoid)) legs.push_back({l.x, l.z, l.swim});
            if (!legs.empty()) return;
          }
        };
        add(bx, bz);
        for (const auto& c : *crossings) {
          if (!legs.empty()) break;
          if (!c.ok || !moves->connected(c.bx, c.bz, bx, bz).value_or(false)) continue;
          auto rest = moves->route(c.bx, c.bz, bx, bz, avoid);
          if (rest.empty()) continue;
          add(c.bx, c.bz);
          if (!legs.empty())
            for (auto [x, z] : rest) legs.push_back({x, z, false});
        }
      }
      return legs;
    };
    questConfig.crossable = [moves, crossings, plan = navConfig.plan](const features::QuestPoint& a,
                                                                      const features::QuestPoint& b) {
      for (const auto& c : *crossings) {
        if (std::hypot(a.x - c.ax, a.z - c.az) > 30 && !moves->connected(a.x, a.z, c.ax, c.az).value_or(false)) continue;
        if (c.ok ? moves->connected(b.x, b.z, c.bx, c.bz).value_or(false) : std::hypot(b.x - c.bx, b.z - c.bz) < 100) return c.ok;
      }
      bool ok = !plan(a.x, a.z, b.x, b.z, {}).empty();
      crossings->push_back({a.x, a.z, b.x, b.z, ok});
      return ok;
    };
    // Same island on the movemap. Outside the movemap regions (about 1/3 of the world has one)
    // nothing is known yet: let walking decide (docs/design/phase-0.5-navigation.md).
    questConfig.reachable = [moves](const features::QuestPoint& a, const features::QuestPoint& b) {
      // Off the walkable ground of a known region: only a planned trip gets out (crossable).
      return moves->connected(a.x, a.z, b.x, b.z).value_or(!moves->covers(a.x, a.z));
    };
    farmConfig.reachable = [moves](float ax, float az, float bx, float bz) {
      return moves->connected(ax, az, bx, bz).value_or(!moves->covers(ax, az));
    };
    for (const auto& s : mobData.spawns) {
      if (s.map != "world") continue;
      questConfig.npcSpawns[s.tid].push_back({s.x, s.y, s.z});  // NPCs and monsters share coord_data
      questConfig.mobSpawns[s.tid].push_back({s.x, s.y, s.z});
    }
    farmConfig.route = [plan = navConfig.plan](float ax, float az, float bx, float bz) {
      std::vector<std::pair<float, float>> out;
      for (const auto& l : plan(ax, az, bx, bz, {})) out.emplace_back(l.x, l.z);
      return out;
    };
    features::GroundFilter gf;  // candidates around the configured ground (one island)
    gf.xMin = acc.farm.x - farmConfig.groundMaxDistM - 200;
    gf.xMax = acc.farm.x + farmConfig.groundMaxDistM + 200;
    gf.zMin = acc.farm.z - farmConfig.groundMaxDistM - 200;
    gf.zMax = acc.farm.z + farmConfig.groundMaxDistM + 200;
    for (const auto& g : features::buildHuntingGrounds(mobData, gf))
      if (!g.aggressive && !g.elite && !g.single)
        farmConfig.grounds.push_back({g.x, g.z, g.radius, g.level, static_cast<int>(g.points.size()), g.name});
    questConfig.monsterRank = game::rankMonsters(mobData.monsters);
    for (auto& t : mobData.monsters) monsterInfo.emplace(t.tid, t);
    for (auto& t : mobData.monsters) questConfig.monsterLevel[t.tid] = t.level;
    for (auto& t : mobData.monsters) templates.emplace(t.tid, t);
    farmConfig.weapons = game::loadDaggers(acc.original);
    farmConfig.arcaneArmor = game::loadArcaneArmor(acc.original);
    farmConfig.classId = -1;  // from the learned skills (below), before any rotation or points
    farmConfig.skillTable = game::loadSkillTable(acc.skillTable);
  }
  features::Navigator nav(navConfig, exec, bus, clock);
  if (farmMode) farmConfig.nav = &nav;
  features::FarmEngine farm(farmConfig, std::move(templates), exec, bus, clock);
  nav.setHazards(loadHazards(hazardsPath(acc)));
  if (farmMode) questConfig.nav = &nav;
  auto tkConfig = acc.tk;
  tkConfig.npcSpawns = questConfig.npcSpawns;
  tkConfig.mobSpawns = questConfig.mobSpawns;
  if (tkMode) tkConfig.nav = &nav;
  if (!farmMode && !tkMode && acc.route.flyMinM > 0) gathering.setNavigator(&nav);
  features::TkEngine tk(std::move(tkConfig), exec, bus, clock);
  std::optional<features::HuntRequest> tkHunt;
  std::vector<AiLink> ai;
  for (const auto& w : o.aiWorkers) ai.push_back(AiLink{w.role, w.command, -1, {}, 0, -1'000'000});
  auto aiLink = [&](const std::string& role) -> AiLink* {
    for (auto& l : ai)
      if (l.role == role) return &l;
    return nullptr;
  };
  int adviceId = 0, planId = 0;
  std::string lastPlanSig;
  int classId = -1;  // from the learned skills, once
  const auto trapsPath = acc.runDir / "traps.json";
  if (std::ifstream in(trapsPath); in) {
    auto j = json::parse(in, nullptr, false);
    if (j.is_array())
      for (const auto& t : j)
        if (t.is_array() && t.size() == 3) farm.addTrap({t[0].get<float>(), t[1].get<float>(), t[2].get<float>()});
  }
  std::size_t trapCount = farm.traps().size();
  features::QuestEngine quest(std::move(questConfig), exec, bus, clock);
  const auto ranks = farmMode ? quest.monsterRanks() : std::unordered_map<std::uint32_t, game::MonsterRank>{};
  auto rankName = [&](std::uint32_t tid) -> std::string {
    auto it = ranks.find(tid);
    if (it == ranks.end()) return "unknown";
    return it->second == game::MonsterRank::Boss ? "boss" : it->second == game::MonsterRank::Elite ? "elite" : "normal";
  };
  // Distance from the character to the nearest coord_data spawn of an NPC or monster (-1: none).
  auto questSpawnDistance = [&](std::uint32_t tid, const platform::Vec3& from) -> double {
    return quest.spawnDistance(tid, from);
  };
  const auto questSkipsPath = acc.runDir / "quest-skips.json";
  if (std::ifstream in(questSkipsPath); in) quest.restoreSkips(json::parse(in, nullptr, false));
  int questRefusals = 0;
  std::int64_t factsTriedMs = -60'000;
  std::optional<features::HuntRequest> questHunt;
  features::ChallengeCoordinator challenge(acc.challenge, exec, solver, bus, clock, !o.observe);

  // Incident triggers (ADR 0007).
  int failStreak = 0;
  std::int64_t lastGatherMs = clock.monoMs();
  std::optional<int> pidForDump;
  bus.setHook([&](std::string_view name, const json& f) {
    auto dumpPid = pidForDump.value_or(0);
    if (name == ev::HostDied::kName) {
      log.recordIncident("death", "the character died", dumpPid);
      platform::notify("tcg: character died", "reviving in town, Incident recorded");
    } else if (name == ev::TkStopped::kName) {
      auto reason = f.value("reason", "");
      if (reason != "stopped" && reason != "tier_exit" && reason != "max_cycles" && reason != "no_money")  // need a look
        log.recordIncident("tk_" + reason.substr(0, reason.find(':')), reason, dumpPid);
      platform::notify("tcg: TK stopped", reason);
    } else if (name == ev::FarmStopped::kName && f.value("reason", "").rfind("died_", 0) == 0) {
      platform::notify("tcg: Auto Farm stopped", f.value("reason", ""));
    } else if (name == ev::InventoryFull::kName) {
      log.recordIncident("inventory_full", "no free inventory slot", dumpPid);
      platform::notify("tcg: inventory full", "Route stopped until slots are freed");
    } else if (name == ev::InventoryLow::kName) {
      platform::notify("tcg: inventory almost full", std::to_string(f.value("free", 0)) + " free slot(s)");
    } else if (name == ev::SessionDisconnected::kName) {
      log.recordIncident("disconnect", f.value("reason", ""), 0);  // Client already gone or going
      platform::notify("tcg: disconnected", f.value("reason", ""));
    } else if (name == ev::SessionRestored::kName) {
      platform::notify("tcg: back in world", "after " + std::to_string(f.value("attempts", 0)) + " attempt(s)");
    } else if (name == ev::GatheringGathered::kName) {
      failStreak = 0;
      lastGatherMs = clock.monoMs();
    } else if (name == ev::GatheringFailed::kName && f.value("failures", 0) > 0) {
      if (++failStreak >= 5) {
        log.recordIncident("repeated_failures", f.value("reason", ""), dumpPid);
        failStreak = 0;
      }
    } else if (name == ev::ChallengeClosed::kName && f.value("outcome", "") != "solved") {
      log.recordIncident("challenge_failed", f.value("outcome", ""), dumpPid);
      platform::notify("tcg: Challenge not solved", f.value("outcome", ""));
    } else if (name == ev::ChallengePunished::kName) {
      log.recordIncident("challenge_punished", f.value("detail", ""), dumpPid);
      platform::notify("tcg: punished", f.value("detail", ""));
    }
  });

  bus.emit(ev::DaemonStarted{o.version, static_cast<std::int64_t>(::getpid()), o.hours});
  const auto endMs = o.hours > 0 ? clock.monoMs() + static_cast<std::int64_t>(o.hours * 3600'000) : INT64_MAX;

  platform::FileTail ecTail(acc.logsDir() / "EC.log", false);
  std::string ecCarry;
  std::unique_ptr<platform::ProcMemory> memory;
  std::optional<features::ExecutorState> execState;
  features::WorldView view;
  std::optional<game::Vitals> vitals;
  std::optional<game::Character> character;
  std::optional<game::InventorySpace> inventory;
  // Map Mine list: rect of the Route Area (or waypoints) plus a margin, refreshed by the executor.
  std::array<int, 4> mapRect{0, 0, 0, 0};
  {
    double x0 = 1e9, z0 = 1e9, x1 = -1e9, z1 = -1e9;
    auto grow = [&](double x, double z) {
      x0 = std::min(x0, x), z0 = std::min(z0, z), x1 = std::max(x1, x), z1 = std::max(z1, z);
    };
    for (auto& p : acc.route.area) grow(p.x, p.z);
    for (auto& w : acc.route.waypoints)
      grow(w.x - acc.route.radiusM, w.z - acc.route.radiusM), grow(w.x + acc.route.radiusM, w.z + acc.route.radiusM);
    mapRect = {int(std::floor(x0)) - 50, int(std::floor(z0)) - 50, int(std::ceil(x1)) + 50, int(std::ceil(z1)) + 50};
  }
  std::int64_t lastMapRequestMs = -1'000'000, lastMapSentOkMs = -1'000'000;
  std::int64_t nextSnapshotMs = 0, nextPruneMs = clock.monoMs() + 3600'000, memoryWarnMs = 0;
  bool routeWanted = !farmMode && o.startRoute && !o.observe;
  bool levelWanted = levelMode && o.startRoute && !o.observe;
  bool tkWanted = tkMode && o.startRoute && !o.observe;
  bool questWanted = false;
  bool memoryOk = false;
  int solverPid = 0;
  std::int64_t solverSpawnMs = 0;

  auto statusJson = [&] {
    json j = {{"account", acc.id},
              {"version", o.version},
              {"mode", o.observe ? "observe" : "active"},
              {"session", session.status()},
              {"gathering", gathering.status()},
              {"activity", tkMode     ? "tk"
                           : farmMode ? "farm"
                                      : "gather"},
              {"tk", tk.status()},
              {"farm", farm.status()},
              {"quest", quest.status()},
              {"host", hostMonitor.status()},
              {"challenge", challenge.status()},
              {"memory_ok", memoryOk},
              {"executor", payload ? "payload" : "bridge"},
              {"executor_alive", execState.has_value()},
              {"executor_last",
               execState ? json{{"seq", execState->lastDone}, {"error", execState->lastError}, {"result", execState->lastResult}}
                         : json()},
              {"solver", solver.available() ? solver.name() : ""}};
    if (view.host) j["position"] = {view.host->position.x, view.host->position.y, view.host->position.z};
    if (view.action) j["action"] = static_cast<int>(view.action->kind);
    if (view.mines) j["mines_visible"] = view.mines->size();
    if (character)
      j["character"] = {{"level", character->level},
                        {"exp", character->exp},
                        {"points", character->unspentPoints},
                        {"vit", character->vit},
                        {"int", character->intel},
                        {"str", character->str},
                        {"agi", character->agi},
                        {"target", character->selectedTarget}};
    if (view.host) j["pointers"] = {{"host", view.host->host}, {"world", view.host->world}};
    if (vitals)
      j["vitals"] = {
          {"hp", vitals->hp}, {"max_hp", vitals->maxHp}, {"mp", vitals->mp}, {"max_mp", vitals->maxMp}, {"dead", vitals->dead}};
    if (inventory) j["inventory"] = {{"capacity", inventory->capacity}, {"free", inventory->free}};
    j["map_mines"] = view.mapList ? static_cast<long>(view.mapList->size()) : -1;
    // For the Route UI (scripts/route-ui): flight state, the Navigator, other players in view.
    if (view.motion)
      j["motion"] = {{"mode", view.motion->mode}, {"env", view.motion->env}, {"ground", view.motion->groundHeight}};
    j["nav"] = {{"status", static_cast<int>(nav.status())},
                {"purpose", nav.purpose()},
                {"flying", nav.flying()},
                {"dest", {nav.destination().x, nav.destination().z}}};
    if (memory && memory->ok() && view.host)
      if (auto ps = game::GameReader(*memory).players(*view.host)) {
        json pl = json::array();
        for (auto& p : *ps) pl.push_back({p.position.x, p.position.z});
        j["players"] = std::move(pl);
      }
    return j;
  };

  while (!stop && clock.monoMs() < endMs) {
    platform::reapChildren();
    // -------- socket
    for (auto& msg : server.poll(250)) {
      json req;
      try {
        req = json::parse(msg.line);
      } catch (...) {
        server.send(msg.client, json{{"type", "error"}, {"error", "invalid json"}}.dump());
        continue;
      }
      auto type = req.value("type", "");
      if (type == "hello") {
        json reply = {{"type", "hello"}, {"protocol", kSocketProtocol}, {"account", acc.id}};
        if (req.value("protocol", 0) != kSocketProtocol) {
          reply["error"] = "protocol mismatch";
          server.send(msg.client, reply.dump());
          server.close(msg.client);
          continue;
        }
        if (req.value("role", "") == "challenge-solver") {
          solver.attach(msg.client, req.value("name", "solver"));
          bus.emit(ev::SolverConnected{kSocketProtocol, solver.name()});
        } else if (auto* l = aiLink(req.value("role", ""))) {
          l->client = msg.client;
          l->name = req.value("name", l->role);
          bus.emit(ev::AiConnected{l->role, l->name});
        }
        server.send(msg.client, reply.dump());
      } else if (type == "status") {
        server.send(msg.client, json{{"type", "status"}, {"status", statusJson()}}.dump());
      } else if (type == "map.mines") {
        json out{{"type", "map.mines"}, {"host_mono_ms", clock.monoMs()}};
        auto mm = memory && memory->ok() ? game::readMapMines(*memory, view.host ? view.host->world : 0) : std::nullopt;
        if (!mm) {
          out["error"] = "memory not readable";
        } else {
          json list = json::array();
          for (auto& e : mm->mines) list.push_back({e.x, e.z, e.tid, e.deadlineMs});
          out.update({{"valid", mm->valid},
                      {"world_id", mm->worldId},
                      {"current_world", mm->currentWorld},
                      {"last_frame_ms", mm->lastFrameMs},
                      {"last_request_ms", mm->lastRequestMs},
                      {"count", mm->mines.size()},
                      {"mines", list}});
        }
        server.send(msg.client, out.dump());
      } else if (type == "map.request") {
        bool sent =
            exec.requestMapMines(req.value("x_min", 0), req.value("z_min", 0), req.value("x_max", 0), req.value("z_max", 0));
        server.send(msg.client, json{{"type", "map.request"}, {"sent", sent}}.dump());
      } else if (type == "market.search") {  // TC144 busca: results read with market.results
        std::vector<std::uint32_t> tids;
        for (auto& t : req.value("tids", json::array())) tids.push_back(t.get<std::uint32_t>());
        bool sent = view.host.has_value() && exec.marketSearch(req.value("mode", 2), tids);
        server.send(msg.client, json{{"type", "market.search"}, {"sent", sent}}.dump());
      } else if (type == "market.results") {
        json out{{"type", "market.results"}};
        auto r = memory ? game::readMarketResults(*memory) : std::nullopt;
        if (!r) {
          out["error"] = "memory not readable";
        } else {
          std::vector<std::uint32_t> tids;
          for (auto& t : req.value("tids", json::array())) tids.push_back(t.get<std::uint32_t>());
          json list = json::array();
          for (auto& offer : game::bestOffers(r->offers, r->mode, tids))
            list.push_back({{"price", offer.price},
                            {"units", offer.units},
                            {"shop", offer.shop},
                            {"owner", offer.owner},
                            {"tid", offer.tid},
                            {"x", offer.x},
                            {"z", offer.z},
                            {"map", {std::lround(offer.x / 10 + 400), std::lround(offer.z / 10 + 550)}}});
          out.update({{"mode", r->mode}, {"state", r->state}, {"seq", r->seq}, {"offers", list}});
        }
        server.send(msg.client, out.dump());
      } else if (type == "quest.list") {  // active tasks with objectives, finished ids
        json out{{"type", "quest.list"}};
        auto active = memory && view.host ? game::readActiveQuests(*memory, view.host->host) : std::nullopt;
        auto finished = memory && view.host ? game::readFinishedQuests(*memory, view.host->host) : std::nullopt;
        if (!active) {
          out["error"] = "unreadable";
        } else {
          out["active"] = json::array();
          for (auto& q : *active) {
            json mons = json::array();
            for (auto& mw : q.monsters)
              mons.push_back({{"tid", mw.tid},
                              {"wanted", mw.wanted},
                              {"killed", mw.killed},
                              {"drop_item", mw.dropItem},
                              {"drop_wanted", mw.dropWanted}});
            out["active"].push_back({{"id", q.id},
                                     {"name", q.name},
                                     {"parent", q.parent},
                                     {"child", q.child},
                                     {"method", q.method},
                                     {"giver_npc", q.giverNpc},
                                     {"deliver_npc", q.deliverNpc},
                                     {"level", {q.levelMin, q.levelMax}},
                                     {"monsters", mons}});
          }
          if (finished) out["finished"] = *finished;
          features::QuestView qv{view.host, character, active, finished, std::nullopt, std::nullopt, std::nullopt};
          out["rejected"] = quest.rejections(qv);
          out["npcs"] = json::array();
          if (qv.npcs)
            for (const auto& n : *qv.npcs)
              if (game::distance2d(n.position, view.host->position) < 40)
                out["npcs"].push_back({{"nid", n.id}, {"tid", n.tid}, {"x", n.position.x}, {"z", n.position.z}});
          out["candidates"] = json::array();
          for (const auto* t : quest.candidates(qv))
            out["candidates"].push_back({{"id", t->id},
                                         {"name", t->name},
                                         {"method", t->method},
                                         {"level", {t->levelMin, t->levelMax}},
                                         {"exp", t->exp},
                                         {"gold", t->gold},
                                         {"giver_npc", t->giverNpc},
                                         {"monsters", t->monsterTids}});
          out["facts_loaded"] = quest.factsLoaded();
        }
        server.send(msg.client, out.dump());
      } else if (type == "move.to") {  // debug: only with the Route stopped (tcg route-stop)
        bool ok = !routeWanted && view.host.has_value();
        if (ok) exec.moveTo({req.value("x", 0.0F), req.value("y", view.host->position.y), req.value("z", 0.0F)});
        server.send(msg.client, json{{"type", "move.to"}, {"sent", ok}}.dump());
      } else if (type == "payload.cmd") {  // debug: raw Payload verb, Route stopped only
        bool sent = !routeWanted && !levelWanted && !questWanted && exec.raw(req.value("line", std::string{}));
        server.send(msg.client, json{{"type", "payload.cmd"}, {"sent", sent}}.dump());
      } else if (type == "mem.read") {  // debug: raw read for live RE (tcg peek)
        auto addr = req.value("addr", std::uint32_t{0});
        auto len = std::min<std::size_t>(req.value("len", std::size_t{64}), 4096);
        std::vector<std::byte> buf(len);
        json r{{"type", "mem.read"}, {"addr", addr}};
        if (memory && memory->read(addr, buf)) {
          static constexpr char kHex[] = "0123456789abcdef";
          std::string hex;
          for (auto b : buf) {
            auto v = std::to_integer<unsigned>(b);
            hex += kHex[v >> 4];
            hex += kHex[v & 15];
          }
          r["hex"] = hex;
          if (view.host) r["host"] = view.host->host;
        } else {
          r["error"] = "unreadable";
        }
        server.send(msg.client, r.dump());
      } else if (type == "relog") {
        session.requestRelog("cli");
        server.send(msg.client, json{{"type", "ok"}}.dump());
      } else if (type == "quest.start" || type == "quest.stop") {  // Auto Quest drives Auto Farm
        questWanted = type == "quest.start" && levelMode && !o.observe;
        if (questWanted) {
          levelWanted = false;
          farm.stop("quest_started");
        } else {
          quest.stop();
          farm.stop("quest_stopped");
          farm.setTargets({});
          questHunt.reset();
        }
        server.send(msg.client,
                    json{{"type", levelMode ? "ok" : "error"}, {"error", levelMode ? "" : "mode is not farm"}}.dump());
      } else if (type == "farm.start" || type == "farm.stop") {
        levelWanted = type == "farm.start" && levelMode && !o.observe;
        if (levelWanted && req.value("here", false) && view.host) {
          farm.stop("ground_moved");
          farm.setGround(view.host->position.x, view.host->position.z);
        }
        if (!levelWanted) farm.stop();
        server.send(msg.client,
                    json{{"type", levelMode ? "ok" : "error"}, {"error", levelMode ? "" : "mode is not farm"}}.dump());
      } else if (type == "tk.start" || type == "tk.stop") {  // TK drives Auto Farm for its kills
        tkWanted = type == "tk.start" && tkMode && !o.observe;
        if (!tkWanted) {
          tk.stop();
          farm.stop("tk_stopped");
          farm.setTargets({});
          tkHunt.reset();
        }
        server.send(msg.client, json{{"type", tkMode ? "ok" : "error"}, {"error", tkMode ? "" : "mode is not tk"}}.dump());
      } else if (type == "route.start" || type == "route.stop") {
        if (farmMode && type == "route.start") {
          server.send(msg.client, json{{"type", "error"}, {"error", "mode is level"}}.dump());
          continue;
        }
        routeWanted = type == "route.start" && !o.observe;
        if (!routeWanted) gathering.stop();
        server.send(msg.client, json{{"type", "ok"}}.dump());
      } else if (type == "route.layers") {
        // Trails and avoid zones drawn on the Route UI (already saved to the profile by it).
        features::AirLayers air;
        auto lines = [&](const char* key, std::size_t minimum, auto& out) {
          if (!req.contains(key) || !req[key].is_array()) return true;
          for (auto& line : req[key]) {
            if (!line.is_array() || line.size() < minimum) return false;
            auto& line_out = out.emplace_back();
            for (auto& p : line) {
              if (!p.is_array() || p.size() < 2 || p.size() > 3) return false;
              for (auto& v : p)
                if (!v.is_number()) return false;
              if constexpr (std::is_same_v<std::decay_t<decltype(line_out[0])>, features::AirPoint>)
                line_out.push_back({p[0].get<double>(), p[1].get<double>(), p.size() == 3 ? p[2].get<double>() : 0.0});
              else
                line_out.push_back({p[0].get<double>(), p[1].get<double>()});
            }
          }
          return true;
        };
        if (!lines("trails", 2, air.trails) || !lines("avoid", 3, air.avoid)) {
          server.send(msg.client, json{{"type", "error"}, {"error", "trails/avoid: lists of [x, z] points"}}.dump());
          continue;
        }
        gathering.setAirLayers(std::move(air));
        if (req.contains("waypoints") && req["waypoints"].is_array() && req["waypoints"].size() >= 2) {
          std::vector<platform::Vec3> wps;
          for (auto& p : req["waypoints"])
            if (p.is_array() && p.size() == 2 && p[0].is_number() && p[1].is_number())
              wps.push_back({p[0].get<float>(), 0.0f, p[1].get<float>()});
          if (wps.size() >= 2) gathering.setWaypoints(std::move(wps));
        }
        server.send(msg.client, json{{"type", "ok"}}.dump());
      } else if (type == "challenge.answer" && msg.client == solver.client()) {
        challenge.onAnswer(req.value("challenge_id", ""), req.value("attempt", 0), req.value("code", ""), req.value("model", ""),
                           req.value("latency_ms", std::int64_t{0}));
      } else if (type == "challenge.error" && msg.client == solver.client()) {
        challenge.onError(req.value("challenge_id", ""), req.value("attempt", 0), req.value("model", ""), req.value("error", ""));
      } else if (auto* nl = aiLink("navigator-advisor"); type == "nav.advice" && nl && msg.client == nl->client) {
        if (req.value("id", 0) == adviceId && view.host) {
          features::NavAdvice a{req.value("action", ""), req.value("x", 0.0F), req.value("z", 0.0F), req.value("r", 0.0F),
                                req.value("ms", std::int64_t{0})};
          std::optional<game::Motion> motion;
          if (memory && memory->ok()) motion = game::GameReader(*memory).motion(*view.host);
          std::string why;
          nav.applyAdvice(a, {view.host->position, motion}, why);
        }
      } else if (auto* ql = aiLink("quest-planner"); type == "quest.plan" && ql && msg.client == ql->client) {
        if (req.value("id", 0) == planId) {
          std::vector<std::uint32_t> order;
          for (const auto& id : req.value("order", json::array()))
            if (id.is_number_unsigned()) order.push_back(id.get<std::uint32_t>());
          quest.setPlan(order);
          bus.emit(ev::QuestPlanReceived{planId, static_cast<int>(order.size()), order.empty() ? 0U : order.front(),
                                         req.value("why", std::string{}).substr(0, 300)});
        }
      } else if (type == "event") {
        // Solver/app events go to the single log, but only if declared in events.toml.
        auto name = req.value("event", "");
        if (!observability::isKnownEvent(name)) {
          server.send(msg.client, json{{"type", "error"}, {"error", "unknown event " + name}}.dump());
          continue;
        }
        bus.publish(name, req.value("component", "ai"), req.value("fields", json::object()));
      } else {
        server.send(msg.client, json{{"type", "error"}, {"error", "unknown type " + type}}.dump());
      }
    }
    for (int c : server.takeClosed()) {
      if (solver.detach(c)) bus.emit(ev::SolverDisconnected{solver.name()});
      for (auto& l : ai)
        if (l.client == c) {
          l.client = -1;
          bus.emit(ev::AiDisconnected{l.role});
          if (l.role == "quest-planner") quest.clearPlan(), lastPlanSig.clear();  // back to the nearest task
        }
    }
    for (auto& l : ai)
      if (!l.available() && clock.monoMs() - l.spawnMs > 30'000 && (l.pid == 0 || !platform::alive(l.pid))) {
        try {
          l.pid = platform::spawn({l.command, {}, o.solverCwd, (acc.runDir / (l.role + ".out")).string(), true});
        } catch (const std::exception& e) {
          std::cerr << l.role << " spawn failed: " << e.what() << "\n";
        }
        l.spawnMs = clock.monoMs();
      }

    // -------- solver supervision
    if (!o.solverCommand.empty() && !solver.available() && clock.monoMs() - solverSpawnMs > 30'000 &&
        (solverPid == 0 || !platform::alive(solverPid))) {
      try {
        solverPid = platform::spawn({o.solverCommand, {}, o.solverCwd, (acc.runDir / "solver.out").string(), true});
      } catch (const std::exception& e) {
        std::cerr << "solver spawn failed: " << e.what() << "\n";
      }
      solverSpawnMs = clock.monoMs();
    }

    // -------- Client signals
    auto ecLines = splitLines(ecTail.readNew(), ecCarry);
    execState = exec.poll();
    session.tick(ecLines, execState.has_value());
    challenge.onLogLines(ecLines);

    // -------- memory
    auto pid = session.pid();
    pidForDump = pid;
    if (pid && (!memory || memory->pid() != *pid)) memory = std::make_unique<platform::ProcMemory>(*pid);
    if (!pid) memory.reset();
    view = {};
    vitals.reset();
    character.reset();
    inventory.reset();
    memoryOk = false;
    if (memory && memory->ok()) {
      game::GameReader reader(*memory);
      view.host = reader.host();
      if (view.host) {
        view.action = reader.action(*view.host);
        view.mines = reader.mines(*view.host);
        view.motion = reader.motion(*view.host);
        vitals = reader.vitals(*view.host);
        if (vitals) view.hp = vitals->hp;
        character = reader.character(*view.host);
        inventory = reader.inventory(*view.host);
        memoryOk = true;
        auto now = clock.monoMs();
        if (!farmMode && execState && now - lastMapRequestMs >= acc.route.mapRefreshMs) {
          lastMapRequestMs = now;
          if (exec.requestMapMines(mapRect[0], mapRect[1], mapRect[2], mapRect[3])) lastMapSentOkMs = now;
        }
        if (auto mm = game::readMapMines(*memory, view.host->world); mm && mm->valid && mm->worldId == mm->currentWorld) {
          // Fresh = we keep asking for it, or the world map was open recently (Lua Bridge).
          auto nowClient = static_cast<std::int32_t>(now);
          bool fresh = now - lastMapSentOkMs <= 2 * acc.route.mapRefreshMs + 30'000 ||
                       static_cast<std::int32_t>(nowClient - mm->lastFrameMs) <= 120'000;
          if (fresh) {
            std::vector<features::MapCandidate> list;
            list.reserve(mm->mines.size());
            for (auto& e : mm->mines) {
              const auto* info = game::findMine(e.tid);
              if (!info) continue;
              std::int64_t rem = e.deadlineMs == 0 ? 0 : static_cast<std::int32_t>(e.deadlineMs - nowClient);
              list.push_back({e.x, e.z, e.tid, info, rem});
            }
            view.mapList = std::move(list);
          }
        }
      }
    } else if (memory && clock.monoMs() > memoryWarnMs) {
      std::cerr << "memory of pid " << memory->pid() << " not readable (errno " << memory->error()
                << "); is the Client a descendant of tcgd or ptrace_scope=0?\n";
      memoryWarnMs = clock.monoMs() + 600'000;
      memory.reset();
    }

    // -------- features
    bool visible = execState && execState->challengeVisible;
    challenge.tick(visible);
    bool ready = session.ready() && execState.has_value();
    if (routeWanted && ready && gathering.phase() == features::GatheringEngine::Phase::Stopped) gathering.start();
    if (ready) hostMonitor.tick(vitals, inventory);
    if (hostMonitor.takeRelogRequest()) session.requestRelog("still dead after revive attempts");
    gathering.setPaused(!ready || challenge.active() || hostMonitor.blocksRoute());
    gathering.tick(view);
    if (questWanted && ready && quest.phase() == features::QuestEngine::Phase::Stopped) quest.start();
    quest.setPaused(!ready || challenge.active());
    if (farmMode && ready && !quest.factsLoaded() && memory && memory->ok() && view.host &&
        clock.monoMs() - factsTriedMs > 30'000) {
      // Templates are static: read once the Client has loaded them (most tasks found).
      factsTriedMs = clock.monoMs();
      int found = game::fillTaskFacts(*memory, quest.catalog());
      if (found * 2 > static_cast<int>(quest.catalog().size())) {
        quest.setFactsLoaded();
        bus.emit(ev::QuestFactsLoaded{static_cast<int>(quest.catalog().size()), found});
      }
    }
    // Teleports: the Navigator plans with the live waypoints, money and level, and needs the
    // teleporter's NPC id when it stands there.
    if (farmMode && nav.wantsTeleportContext() && memory && memory->ok() && view.host) {
      game::GameReader reader(*memory);
      features::TeleportContext ctx;
      auto wps = reader.waypoints(*view.host);
      auto money = reader.money(*view.host);
      if (wps && money && character) {
        ctx.valid = true;
        ctx.limits.activated = std::move(*wps);
        ctx.limits.money = *money;
        ctx.limits.level = character->level;
        if (nav.wantsNpcs())
          if (auto npcs = reader.serviceNpcs(*view.host)) ctx.npcs = std::move(*npcs);
      }
      nav.setTeleportContext(std::move(ctx));
    }
    if (farmMode && classId < 0 && memory && memory->ok() && view.host) {
      game::GameReader reader(*memory);
      if (auto sk = reader.skills(*view.host)) {
        std::vector<int> ids;
        for (const auto& s : *sk) ids.push_back(s.id);
        classId = game::classOf(ids, farmConfig.skillTable);
        if (classId >= 0) farm.setClassId(classId);
      }
    }
    if (questWanted && quest.phase() != features::QuestEngine::Phase::Stopped && memory && memory->ok() && view.host) {
      game::GameReader reader(*memory);
      features::QuestView qv{view.host,
                             character,
                             game::readActiveQuests(*memory, view.host->host),
                             game::readFinishedQuests(*memory, view.host->host),
                             reader.serviceNpcs(*view.host),
                             reader.items(*view.host),
                             reader.motion(*view.host)};
      if (auto t = reader.taskItems(*view.host); t && qv.items) qv.items->insert(qv.items->end(), t->begin(), t->end());
      quest.tick(qv);
      // Quest Planner: asked again whenever the candidate list changes (ADR 0009).
      if (auto* ql = aiLink("quest-planner");
          ql && ql->available() && quest.factsLoaded() && character && qv.active && qv.finished) {
        auto cands = quest.candidates(qv);
        std::string sig = std::to_string(character->level) + ":";
        for (const auto* t : cands) sig += std::to_string(t->id) + ",";
        for (const auto& q : *qv.active) sig += "a" + std::to_string(q.id);
        if (sig != lastPlanSig && !cands.empty()) {
          lastPlanSig = sig;
          json list = json::array();
          for (const auto* t : cands) {
            json mons = json::array();
            for (auto tid : t->monsterTids) {
              auto it = monsterInfo.find(tid);
              auto spawn = questSpawnDistance(tid, view.host->position);
              mons.push_back({{"tid", tid},
                              {"name", it != monsterInfo.end() ? it->second.name : ""},
                              {"level", it != monsterInfo.end() ? it->second.level : 0},
                              {"hp", it != monsterInfo.end() ? it->second.hp : 0},
                              {"exp", it != monsterInfo.end() ? it->second.exp : 0},
                              {"rank", rankName(tid)},
                              {"spawn_distance_m", spawn}});
            }
            list.push_back({{"id", t->id},
                            {"name", t->name},
                            {"method", t->method == 1   ? "kill"
                                       : t->method == 3 ? "talk"
                                       : t->method == 0 ? "steps"
                                       : t->method == 2 ? "hand_over"
                                                        : std::to_string(t->method)},
                            {"level", {t->levelMin, t->levelMax}},
                            {"exp", t->exp},
                            {"gold", t->gold},
                            {"giver_distance_m", questSpawnDistance(t->giverNpc, view.host->position)},
                            {"deliver_distance_m", questSpawnDistance(t->deliverNpc, view.host->position)},
                            {"monsters", mons}});
          }
          json active = json::array();
          for (const auto& q : *qv.active) active.push_back({{"id", q.id}, {"name", q.name}});
          server.send(ql->client, json{{"type", "quest.plan_request"},
                                       {"id", ++planId},
                                       {"character", {{"level", character->level}, {"class", className(classId)}}},
                                       {"candidates", list},
                                       {"active", active},
                                       {"refusals", quest.refusalHistory()}}
                                      .dump());
          quest.planRequested();
          bus.emit(ev::QuestPlanRequested{planId, static_cast<int>(cands.size()), character->level});
        }
      }
      if (quest.refusals() != questRefusals) {
        questRefusals = quest.refusals();
        std::ofstream(questSkipsPath) << quest.skips().dump();
      }
      auto h = quest.hunt();
      if (h && (!questHunt || !(*questHunt == *h))) {
        farm.stop("quest_target");
        farm.setTargets(h->tids);
        farm.setGround(h->x, h->z);
        questHunt = h;
      } else if (!h && questHunt) {
        farm.stop("quest_objective_done");
        farm.setTargets({});
        questHunt.reset();
      }
    }
    // -------- TK (deterministic; no AI in its flow)
    if (tkWanted && ready && !tk.running()) tk.start(character ? character->level : 0);
    tk.setPaused(!ready || challenge.active());
    if (tk.running() && memory && memory->ok() && view.host) {
      game::GameReader reader(*memory);
      features::TkView tv{view.host,
                          character,
                          vitals && vitals->dead,
                          reader.money(*view.host),
                          game::readActiveQuests(*memory, view.host->host),
                          reader.items(*view.host),
                          reader.serviceNpcs(*view.host),
                          reader.motion(*view.host)};
      if (auto t = reader.taskItems(*view.host); t && tv.items) tv.items->insert(tv.items->end(), t->begin(), t->end());
      tk.tick(tv);
      if (!tk.running()) tkWanted = false;  // stopped by itself: stays stopped until tcg tk-start
      auto h = tk.hunt();
      if (h && (!tkHunt || !(*tkHunt == *h))) {
        farm.stop("tk_target");  // ground and targets are set while stopped
        farm.setTargets(h->tids);
        farm.setGround(h->x, h->z);
        tkHunt = h;
      } else if (!h && tkHunt) {
        farm.stop("tk_objective_done");
        farm.setTargets({});
        tkHunt.reset();
      }
    } else if (tkHunt && !tk.running()) {
      farm.stop("tk_stopped");
      farm.setTargets({});
      tkHunt.reset();
    }
    if (tkMode && !tkHunt && farm.phase() != features::FarmEngine::Phase::Stopped) farm.stop("tk_service");
    // No task to work on: level normally until one becomes available (level ups unlock tasks).
    bool questIdle = questWanted && quest.phase() == features::QuestEngine::Phase::Idle;
    if (questWanted && !questIdle && !questHunt && farm.phase() != features::FarmEngine::Phase::Stopped)
      farm.stop("quest_service");
    if (farm.traps().size() != trapCount) {
      trapCount = farm.traps().size();
      json j = json::array();
      for (const auto& t : farm.traps()) j.push_back({t.x, t.y, t.z});
      std::ofstream(trapsPath) << j.dump();
    }
    if ((levelWanted || questHunt || questIdle || tkHunt) && ready && farm.phase() == features::FarmEngine::Phase::Stopped)
      farm.start(character ? character->level : 0);
    farm.setPaused(!ready || challenge.active());
    if (farmMode && farm.phase() != features::FarmEngine::Phase::Stopped && memory && memory->ok() && view.host) {
      game::GameReader reader(*memory);
      features::FarmView lv{view.host,
                            view.action,
                            character,
                            vitals,
                            reader.monsters(*view.host),
                            reader.skills(*view.host),
                            reader.items(*view.host),
                            reader.groundItems(*view.host),
                            reader.players(*view.host),
                            reader.motion(*view.host)};
      farm.tick(lv);
    }
    // The Navigator serves both engines: its advisor and its learned hazards, whoever drives it.
    if (farmMode && memory && memory->ok() && view.host) {
      auto* nl = aiLink("navigator-advisor");
      nav.setAdvisor(nl && nl->available() && !tkMode);  // TK: no AI in its flow
      if (nav.takeAdviceRequest() && nl && nl->available())
        server.send(nl->client,
                    json{{"type", "nav.advise"},
                         {"id", ++adviceId},
                         {"situation",
                          navSituationJson(nav.situation({view.host->position, game::GameReader(*memory).motion(*view.host)}),
                                           moves.get(), terrain.get(), kWaterLevel)}}
                        .dump());
      if (nav.takeHazardsChanged()) saveHazards(hazardsPath(acc), nav.hazards());
    }
    if (!ready || challenge.active() || hostMonitor.blocksRoute() ||
        gathering.phase() == features::GatheringEngine::Phase::Stopped)
      lastGatherMs = clock.monoMs();
    else if (clock.monoMs() - lastGatherMs > acc.noGatheringIncidentMs) {
      log.recordIncident("no_gathering", "no Gathering for " + std::to_string(acc.noGatheringIncidentMs / 1000) + " s",
                         memoryOk ? pid.value_or(0) : 0);
      lastGatherMs = clock.monoMs();
    }

    // -------- snapshots
    if (clock.monoMs() >= nextSnapshotMs) {
      auto s = statusJson();
      if (view.mines) {
        json mines = json::array();
        for (auto& m : *view.mines)
          mines.push_back(
              {{"id", m.id}, {"tid", m.tid}, {"name", m.info->name}, {"pos", {m.position.x, m.position.y, m.position.z}}});
        s["mines"] = mines;
      }
      log.snapshot(s);
      nextSnapshotMs = clock.monoMs() + 10'000;
    }
    if (clock.monoMs() >= nextPruneMs) {
      log.pruneOldLogs();
      nextPruneMs = clock.monoMs() + 3600'000;
    }
  }
  gathering.stop();
  farm.stop();
  if (solverPid > 0) platform::terminate(solverPid);
  for (auto& l : ai)
    if (l.pid > 0) platform::terminate(l.pid);
  bus.emit(ev::DaemonStopped{stop ? "signal" : "time_limit"});
  return 0;
}

}  // namespace tcg::daemon
