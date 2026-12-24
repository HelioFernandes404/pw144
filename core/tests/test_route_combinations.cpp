// The rules of the Route together, not one by one: a small world with players, monsters, damage, pauses and
// unreadable tables drawn at random (fixed seeds), and what must hold whatever is drawn.
#include "fakes.h"
#include "features/gathering.h"

#include <catch_amalgamated.hpp>

#include <cstdlib>
#include <random>

using namespace tcg;
using features::GatheringEngine;
using features::MobBook;
using Phase = GatheringEngine::Phase;

namespace {

constexpr std::uint32_t kSelf = 522864;
constexpr float kGround = 200;
constexpr std::int64_t kTickMs = 250;

// Remembers the order under way; the World carries it out.
struct SimExecutor : test::FakeExecutor {
  std::optional<platform::Vec3> goal;
  std::uint32_t gathering = 0;
  int hold = -1;
  int moves = 0;
  bool letGo = false;  // the server was told to end the gather
  void moveTo(const platform::Vec3& d) override { go(d); }
  bool flyTo(const platform::Vec3& d) override { return go(d), true; }
  void stop() override { ++moves, goal.reset(), gathering = 0; }  // a gather that runs goes on, as live
  bool cancelGather() override { return letGo = true; }
  bool holdInput(int sub) override { return hold = sub, true; }
  void gather(std::uint32_t id) override { ++moves, goal.reset(), gathering = id; }

 private:
  void go(const platform::Vec3& d) { ++moves, goal = d, gathering = 0; }
};

struct SimMine {
  game::Mine mine;
  std::int64_t backMs = 0;  // 0: there
};

struct SimMob {
  game::Monster m;
  platform::Vec3 home;
  bool cancels = false;
  std::int64_t untilMs = 0;
};

struct World {
  std::mt19937 rng;
  platform::FakeClock clock;
  observability::RecordingBus bus;
  SimExecutor exec;
  features::RouteConfig cfg;
  features::NavConfig nc;
  MobBook book;
  std::unique_ptr<features::Navigator> nav;
  std::unique_ptr<GatheringEngine> engine;

  platform::Vec3 at{0, 240, 0};
  int hp = 5000, shownHp = 5000;  // the server tells the HP once a second
  int shownLost = 0;
  int cancelled = 0;       // gathers a hit ended
  std::int64_t barMs = 0;  // since when the gather runs; 0: it does not
  std::uint32_t barMine = 0;
  std::vector<SimMine> mines;
  std::vector<SimMob> mobs;
  std::vector<game::OtherPlayer> players;
  bool paused = false;
  int harsh = 1;        // times the damage
  bool hunter = false;  // the player attacks
  bool hitNow = false;
  bool noList = false, noTable = false;  // unreadable for a while
  std::vector<std::string> trace;        // each tick, for a failure

  explicit World(unsigned seed) : rng(seed) {
    cfg.categories = {game::MineCategory::Metal};
    cfg.area = {{-300, -300}, {300, -300}, {300, 300}, {-300, 300}};
    cfg.waypoints = {{-100, 0, -100}, {100, 0, 100}};
    cfg.flyMinM = 30, cfg.stayAirborne = true, cfg.flyClearanceM = 25;
    cfg.evadeHoverMs = 15'000, cfg.evadeMax = 0, cfg.evadeHp = 0.3;
    cfg.yieldToPlayers = cfg.watchMonsters = cfg.fleePlayers = true;
    cfg.ground = [](float, float) { return std::optional(kGround); };
    nc.allowFly = true;
    nav = std::make_unique<features::Navigator>(nc, exec, bus, clock);
    engine = std::make_unique<GatheringEngine>(cfg, exec, bus, clock);
    engine->setNavigator(nav.get());
    engine->setMobBook(&book);
    if (chance(0.5)) engine->setSafeZones({{at.x + 120, at.z}, {at.x - 90, at.z + 60}});
    harsh = chance(0.3) ? 4 : 1;
    hunter = chance(0.3);
    int count = chance(0.5) ? pick(1, 2) : pick(3, 7);
    for (int i = 0; i < count; ++i) {
      platform::Vec3 p{float(pick(-200, 200)), kGround, float(pick(-200, 200))};
      mines.push_back({{std::uint32_t(10 + i), 3079, p, game::findMine(3079)}});
      if (!chance(0.85)) continue;
      SimMob mob;
      mob.m.id = 100 + i;
      mob.m.tid = 7000 + pick(0, 3);
      mob.cancels = mob.m.tid < 7002;
      mob.home = mob.m.position = {p.x + float(pick(3, 45)), kGround, p.z};
      mobs.push_back(mob);
    }
    if (chance(0.7))  // the kinds are known already
      for (std::uint32_t tid = 7000; tid < 7004; ++tid)
        for (int i = 0; i < 3; ++i) book.hit(tid, {300, tid < 7002, 5, false, false});
    engine->start();
  }

  int pick(int a, int b) { return std::uniform_int_distribution(a, b)(rng); }
  bool chance(double p) { return std::uniform_real_distribution(0.0, 1.0)(rng) < p; }

  static double dist(const platform::Vec3& a, const platform::Vec3& b) {
    return std::hypot(double(a.x) - b.x, double(a.y) - b.y, double(a.z) - b.z);
  }
  static void approach(platform::Vec3& p, const platform::Vec3& to, double step) {
    double d = dist(p, to);
    if (d <= step) return void(p = to);
    auto part = float(step / d);
    p = {p.x + (to.x - p.x) * part, p.y + (to.y - p.y) * part, p.z + (to.z - p.z) * part};
  }

  void endBar() { barMs = 0, barMine = 0; }

  void moveHost() {
    constexpr double kStep = 7.5 * kTickMs / 1000;
    if (barMs) {
      auto it = std::find_if(mines.begin(), mines.end(), [&](auto& m) { return m.mine.id == barMine; });
      if (std::exchange(exec.letGo, false) || it->backMs) return endBar();  // told to, or somebody was faster
      if (clock.monoMs() - barMs < 8000) return;
      it->backMs = clock.monoMs() + 60'000;
      exec.gathering = 0;
      return endBar();
    }
    exec.letGo = false;
    if (exec.hold == 8) at.y += float(kStep);
    if (exec.hold == 9) at.y = std::max(kGround + 1, at.y - float(kStep));
    if (exec.gathering) {
      auto it = std::find_if(mines.begin(), mines.end(), [&](auto& m) { return m.mine.id == exec.gathering; });
      if (it == mines.end() || it->backMs) return void(exec.gathering = 0);  // the Client drops the order
      approach(at, it->mine.position, kStep);
      if (dist(at, it->mine.position) < 1) barMs = clock.monoMs(), barMine = exec.gathering;
    } else if (exec.goal) {
      approach(at, *exec.goal, kStep);
    }
  }

  void hurt(int lost, bool cancels) {
    hp = std::max(200, hp - lost * harsh);
    if (cancels && barMs) endBar(), exec.gathering = 0, ++cancelled;
  }

  void moveMobs() {
    auto now = clock.monoMs();
    for (auto& b : mobs) {
      if (b.m.target == kSelf) {
        if (now >= b.untilMs) b.m.target = game::Monster::kNoTarget;
        approach(b.m.position, {at.x, kGround, at.z}, 1.5);
        if (dist(b.m.position, at) < 15 && chance(0.08)) hurt(b.cancels ? pick(300, 900) : pick(80, 260), b.cancels);
      } else {
        approach(b.m.position, b.home, 1.5);
        if (dist(b.m.position, at) < 16 && chance(0.35)) b.m.target = kSelf, b.untilMs = now + pick(8000, 16'000);
      }
    }
  }

  void movePlayers() {
    if (players.empty() && chance(0.004)) players.push_back({77, {float(pick(-250, 250)), kGround, float(pick(-250, 250))}});
    if (players.empty()) return;
    if (chance(0.01)) return players.clear();
    auto& p = players.front();
    p.target = hunter && dist(p.position, at) < 25 ? kSelf : 0;
    if (p.target && chance(0.1)) hurt(pick(600, 1100), true);
    SimMine* near = nullptr;
    for (auto& m : mines)
      if (!m.backMs && (!near || dist(p.position, m.mine.position) < dist(p.position, near->mine.position))) near = &m;
    if (!near) return;
    approach(p.position, near->mine.position, 2);
    if (dist(p.position, near->mine.position) < 1 && chance(0.03)) near->backMs = clock.monoMs() + 60'000;
  }

  std::vector<features::MapCandidate> mapList() const {
    std::vector<features::MapCandidate> out;
    for (auto& m : mines)
      out.push_back({int(m.mine.position.x), int(m.mine.position.z), m.mine.tid, m.mine.info,
                     m.backMs ? std::max<std::int64_t>(1, m.backMs - clock.monoMs()) : 0});
    return out;
  }

  features::WorldView view() {
    features::WorldView v;
    v.host = game::HostState{1, 2, at};
    v.action = game::ActionState{};
    if (barMs) v.action->kind = game::ActionKind::Gathering;
    v.mines.emplace();
    for (auto& m : mines)
      if (!m.backMs && dist(m.mine.position, at) < 110) v.mines->push_back(m.mine);
    if (noTable || chance(0.02)) v.mines.reset();
    if (!noList) v.mapList = mapList();
    v.motion = game::Motion{3, 2, kGround};
    v.hp = shownHp, v.maxHp = 5000;
    if (!chance(0.1)) v.players = players;
    if (!chance(0.1)) {
      v.monsters.emplace();
      for (auto& b : mobs) v.monsters->push_back(b.m);
    }
    v.selfId = kSelf;
    return v;
  }

  void note(std::size_t fromEvent) {
    auto s = std::to_string(trace.size()) + " " + GatheringEngine::phaseName(engine->phase()) + (paused ? " paused" : "") +
             (barMs ? " bar" : "") + " at " + std::to_string(int(at.x)) + "," + std::to_string(int(at.y)) + "," +
             std::to_string(int(at.z)) + " hp " + std::to_string(shownHp) + " orders " + std::to_string(exec.moves);
    for (auto k = fromEvent; k < bus.entries.size(); ++k)
      s += " | " + bus.entries[k].name + " " + bus.entries[k].fields.value("reason", "");
    trace.push_back(s);
  }
  std::string lately() const {
    const std::size_t keep = std::getenv("TCG_ROUTE_TRACE") ? 60 : 12;
    std::string out;
    for (auto k = trace.size() > keep ? trace.size() - keep : 0; k < trace.size(); ++k) out += "\n" + trace[k];
    return out;
  }

  void step() {
    clock.advance(kTickMs);
    hitNow = false;
    for (auto& m : mines)
      if (m.backMs && clock.monoMs() >= m.backMs) m.backMs = 0;
    moveHost();
    moveMobs();
    movePlayers();
    if (chance(0.2)) hp = std::min(5000, hp + 150);
    if (clock.monoMs() % 1000 == 0) hitNow = hp < shownHp, shownLost = shownHp - hp, shownHp = hp;
    if (chance(paused ? 0.05 : 0.001)) paused = !paused;
    if (chance(noList ? 0.02 : 0.002)) noList = !noList;
    if (chance(noTable ? 0.05 : 0.002)) noTable = !noTable;
    engine->setPaused(paused);
    engine->tick(view());
  }
};

// Runs one world and returns what broke, empty when all held.
struct Totals {
  int gathered = 0, rivals = 0, givenUp = 0, low = 0, attacks = 0;
};

std::string run(World& w, int ticks, Totals& total) {
  std::int64_t aliveMs = 0;
  std::size_t events = 0;
  int moves = 0;
  int cancelledBefore = 0;
  for (int i = 0; i < ticks; ++i) {
    bool running = w.barMs != 0;
    auto before = w.bus.entries.size();
    int movesBefore = w.exec.moves;
    bool fled = false;
    w.step();
    w.note(before);
    for (auto k = before; k < w.bus.entries.size(); ++k) {
      const auto& e = w.bus.entries[k];
      if (e.name == "gathering.started") cancelledBefore = w.cancelled;
      if (e.name == "route.rival") ++total.rivals;
      if (e.name == "route.player_attack") ++total.attacks;
      if (e.name == "route.stuck") return "stuck until a new login";
      if (e.name == "route.player_avoided") fled = true;
      if (e.name != "route.evade") continue;
      if (e.fields["back"] == true) return "back to a Mine left to its monsters";
      ++total.givenUp;
    }
    // One try; a hit hidden by healing or a pause may cost another.
    if (w.cancelled - cancelledBefore > 3) return "the same Mine again and again under a monster that cancels";
    bool low = w.hitNow && (w.shownHp <= 1500 || w.shownHp < w.shownLost * 1.5) && !w.paused;
    total.low += low;
    if (running && w.barMs && !low && !fled && !w.paused && w.exec.moves != movesBefore) return "a running gather was disturbed";
    if (low && w.engine->phase() == Phase::Gathering) return "too hurt, still down at the Mine";
    // It always does something: an event or an order, but for what a gather or a wait takes.
    if (w.paused || w.bus.entries.size() != events || w.exec.moves != moves || w.shownHp < 4000) aliveMs = w.clock.monoMs();
    events = w.bus.entries.size(), moves = w.exec.moves;
    auto quietMs = w.clock.monoMs() - aliveMs;
    if (quietMs < 5000) continue;
    // With every Mine that stands given up for a while (or gone), there is nothing to do but look on.
    auto free = std::count_if(w.mines.begin(), w.mines.end(), [](auto& m) { return !m.backMs; });
    auto s = w.engine->status();
    // Nor with a hostile about: this world is hardly wider than the 300 m kept from them.
    if (free <= s["excluded"].get<int>() || s["hostiles"].get<int>() > 0)
      aliveMs = w.clock.monoMs();
    else if (quietMs >= 60'000)
      return "nothing decided for a minute";
  }
  total.gathered += w.engine->gathered();
  return "";
}

}  // namespace

TEST_CASE("the Route's rules hold together in worlds drawn at random") {
  Totals total;
  int worlds = 200, first = 1;  // TCG_ROUTE_WORLDS=2000 TCG_ROUTE_SEED=1000: a longer hunt, by hand
  if (const char* more = std::getenv("TCG_ROUTE_WORLDS")) worlds = std::atoi(more);
  if (const char* from = std::getenv("TCG_ROUTE_SEED")) first = std::atoi(from);
  for (int seed = first; seed < first + worlds; ++seed) {
    World w(static_cast<unsigned>(seed));
    auto broken = run(w, 1600, total);
    if (broken.empty()) continue;
    CAPTURE(seed, w.lately());
    FAIL(broken);
  }
  // The worlds do reach what they are here for.
  CAPTURE(total.gathered, total.rivals, total.givenUp, total.low, total.attacks);
  CHECK(total.gathered > 500);
  CHECK(total.rivals > 50);
  CHECK(total.givenUp > 60);
  CHECK(total.low > 50);
  CHECK(total.attacks > 20);
}
