#include "fakes.h"
#include "features/tk.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using Kind = features::TkStep::Kind;

namespace {

game::ActiveQuest entry(std::uint32_t id, int parent, int method, std::uint32_t deliver = 0) {
  game::ActiveQuest q;
  q.id = id;
  q.parent = parent;
  q.method = method;
  q.deliverNpc = deliver;
  return q;
}

constexpr std::int64_t kAccept = 1'797'400'000;  // unix seconds

// The active list right after accepting TK 70-74: root 8815, five containers 8837..8841, each
// with box (8948+k, to 9426), kill 70 (8842+k) and wait 1200 s (8847+k, to 14335).
std::vector<game::ActiveQuest> accepted() {
  const std::uint32_t mobs[5] = {7008, 7059, 7048, 7043, 7054};
  std::vector<game::ActiveQuest> l{entry(8815, -1, 0)};
  for (int k = 0; k < 5; ++k) {
    int c = static_cast<int>(l.size());
    l.push_back(entry(8837 + k, 0, 0));
    auto box = entry(8948 + k, c, 2, 9426);
    box.items = {{14326, 1}};
    l.push_back(box);
    auto kill = entry(8842 + k, c, 1);
    kill.monsters = {{mobs[k], 70, 0, 0, 0}};
    l.push_back(kill);
    auto wait = entry(8847 + k, c, 5, 14335);
    wait.acceptTime = kAccept;
    wait.waitSeconds = 1200;
    l.push_back(wait);
  }
  return l;
}

// Removes an entry, fixing the parent indices of the ones after it (as the Client's list does).
void drop(std::vector<game::ActiveQuest>& l, std::uint32_t id) {
  for (std::size_t i = 0; i < l.size(); ++i) {
    if (l[i].id != id) continue;
    l.erase(l.begin() + static_cast<std::ptrdiff_t>(i));
    for (auto& q : l)
      if (q.parent > static_cast<int>(i)) --q.parent;
    return;
  }
}

game::ActiveQuest* find(std::vector<game::ActiveQuest>& l, std::uint32_t id) {
  for (auto& q : l)
    if (q.id == id) return &q;
  return nullptr;
}

struct Facts {
  std::vector<game::ActiveQuest> active;
  std::vector<game::InventoryItem> items;
  features::TkFacts f;
  Facts() {
    f.level = 70;
    f.money = 100'000;
    f.nowUnix = kAccept + 10;
  }
  features::TkStep decide(const features::TkConfig& c = {}) {
    f.active = &active;
    f.items = &items;
    return features::decideTk(f, c);
  }
};

}  // namespace

TEST_CASE("tk decide: no TK and no token buys the Tier's token at the envoy") {
  Facts x;
  auto s = x.decide();
  CHECK(s.kind == Kind::Buy);
  CHECK(s.task == 14311);
  CHECK(s.npc == 14335);
  REQUIRE(s.tier);
  CHECK(s.tier->name == "70-74");
  CHECK(s.tier->shopIndex == 2);
}

TEST_CASE("tk decide: a token in the pack is accepted at the envoy") {
  Facts x;
  x.items = {{3, 14311, 1}};
  auto s = x.decide();
  CHECK(s.kind == Kind::Accept);
  CHECK(s.task == 8837);  // the "Por Justiça" choice is accepted, not the root (live 2026-12-21)
  CHECK(s.npc == 14335);
  features::TkConfig rat;
  rat.variant = 7059;
  CHECK(x.decide(rat).task == 8838);
}

TEST_CASE("tk decide: the variant whose monsters spawn nearest the box NPC") {
  Facts x;
  x.items = {{3, 14311, 1}};
  features::TkConfig c;
  c.npcSpawns = {{9426, {{2382, 0, -742}}}};
  c.mobSpawns = {{7008, {{1800, 0, -670}}}, {7059, {{2600, 0, -760}}}, {7048, {{2100, 0, 300}}}};
  CHECK(x.decide(c).task == 8838);  // the rats, ~220 m from the Líder
}

TEST_CASE("tk decide: stop conditions") {
  Facts x;
  x.f.money = 16'000 + 19'999;  // price + margin not covered
  CHECK(x.decide().reason == "no_money");
  x.f.money = 36'000;
  CHECK(x.decide().kind == Kind::Buy);

  x.f.money = 100'000;
  x.f.level = 75;  // out of the enabled Tier
  CHECK(x.decide().reason == "tier_exit");
  features::TkConfig both;
  both.tiers = {"70-74", "75-79"};
  CHECK(x.decide(both).task == 14312);  // enabled: the next Tier's token

  x.f.level = 70;
  features::TkConfig capped;
  capped.maxCycles = 2;
  x.f.cyclesDone = 2;
  CHECK(x.decide(capped).reason == "max_cycles");
  x.f.cyclesDone = 1;
  CHECK(x.decide(capped).kind == Kind::Buy);

  x.f.deathsThisCycle = 3;
  CHECK(x.decide().reason == "too_many_deaths");
}

TEST_CASE("tk decide: an active TK is finished even after leaving the Tier") {
  Facts x;
  x.active = accepted();
  x.items = {{0, 14326, 1}};
  x.f.level = 75;
  x.f.money = 0;
  auto s = x.decide();
  CHECK(s.kind == Kind::Box);
}

TEST_CASE("tk decide: box first, then kills, then the wait, all in one container") {
  Facts x;
  x.active = accepted();
  x.items = {{0, 14326, 1}};
  auto s = x.decide();
  CHECK(s.kind == Kind::Box);  // no progress anywhere: the first container
  CHECK(s.task == 8948);
  CHECK(s.npc == 9426);

  // The box went to container 3 (8950): from now on only container 3.
  drop(x.active, 8950);
  x.items.clear();
  find(x.active, 8842)->monsters[0].killed = 5;  // stray kills in container 1 do not win
  s = x.decide();
  CHECK(s.kind == Kind::Hunt);
  CHECK(s.task == 8844);
  CHECK(s.tids == std::set<std::uint32_t>{7048});
  CHECK(s.killed == 0);

  find(x.active, 8844)->monsters[0].killed = 40;
  auto s2 = x.decide();
  CHECK(s2.key() == s.key());  // progress does not change the step
  CHECK(s2.killed == 40);

  // Kills done: the server closes the kill part; the timer has not run out yet.
  drop(x.active, 8844);
  s = x.decide();
  CHECK(s.kind == Kind::Wait);
  CHECK(s.task == 8849);
  CHECK(s.npc == 14335);

  x.f.nowUnix = kAccept + 1200 + 15;  // wait + margin
  s = x.decide();
  CHECK(s.kind == Kind::Return);
  CHECK(s.task == 8849);
  CHECK(s.method == 5);

  // Every part of container 3 gone, root not closed yet: closing.
  drop(x.active, 8849);
  s = x.decide();
  CHECK(s.kind == Kind::Closing);
  CHECK(s.task == 8839);
}

TEST_CASE("tk decide: kills before the wait even when the timer already ran out") {
  Facts x;
  x.active = accepted();
  drop(x.active, 8948);
  x.f.nowUnix = kAccept + 5000;
  CHECK(x.decide().kind == Kind::Hunt);
}

TEST_CASE("tk decide: the box part without the box stops (no guessing)") {
  Facts x;
  x.active = accepted();
  auto s = x.decide();
  CHECK(s.kind == Kind::Stop);
  CHECK(s.reason == "box_missing");
}

TEST_CASE("tk decide: only one container active (server picked one) works the same") {
  Facts x;
  x.active = accepted();
  for (std::uint32_t id :
       {8838u, 8948u + 1, 8843u, 8848u, 8839u, 8950u, 8844u, 8849u, 8840u, 8951u, 8845u, 8850u, 8841u, 8952u, 8846u, 8851u})
    drop(x.active, id);
  x.items = {{0, 14326, 1}};
  auto s = x.decide();
  CHECK(s.kind == Kind::Box);
  CHECK(s.task == 8948);
}

TEST_CASE("tk decide: an unknown accept time turns the wait in at once") {
  Facts x;
  x.active = {entry(8815, -1, 0), entry(8837, 0, 0), entry(8847, 1, 5, 14335)};
  x.active[2].waitSeconds = 1200;
  CHECK(x.decide().kind == Kind::Return);
}

// ---------------------------------------------------------------- engine

namespace {

struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::TkEngine eng;
  features::TkView v;

  static features::TkConfig cfg() {
    features::TkConfig c;
    c.npcSpawns = {{14335, {{100, 0, 0}, {5000, 0, 0}}}, {9426, {{200, 0, 0}}}};
    c.mobSpawns = {{7008, {{300, 0, 300}, {600, 0, 0}}}, {7048, {{400, 0, 0}}}};
    c.service.settleMs = 0;
    return c;
  }
  explicit Rig(features::TkConfig c = cfg()) : eng(std::move(c), exec, bus, clock) {
    clock.setEpochBase(kAccept * 1000 - 1'000'000 + 10'000);  // now = kAccept + 10 s
    v.host = game::HostState{1, 1, {0, 0, 0}};
    v.character = game::Character{0x8d4c0, 70, 1000, 0, 0, 0, 0, 0, 0};
    v.money = 100'000;
    v.active = std::vector<game::ActiveQuest>{};
    v.items = std::vector<game::InventoryItem>{};
    v.npcs = std::vector<game::ServiceNpc>{{0x8010cd99, 14335, {101, 0, 0}}, {0x8010cd98, 9426, {201, 0, 0}}};
    eng.start(70);
  }
  void tick(std::int64_t ms = 250) {
    clock.advance(ms);
    eng.tick(v);
  }
  void at(float x, float z) { v.host->position = {x, 0, z}; }
  std::string lastStep() const { return bus.named("tk.step").back().fields["step"]; }
};

}  // namespace

TEST_CASE("tk engine: buy, then accept, from the state in memory") {
  Rig r;
  r.tick();
  CHECK(r.lastStep() == "buy");
  CHECK(r.bus.named("tk.step").back().fields["npc_tid"] == 14335);
  r.at(100, 0);  // arrived (no Navigator in the rig: plain moveTo)
  r.tick();      // approach: next to the NPC, settle
  r.tick();      // hello
  CHECK(r.exec.last() == "hello " + std::to_string(0x8010cd99));
  r.tick(2000);
  CHECK(r.exec.last() == "buy 14311 2 1");
  r.v.items = std::vector<game::InventoryItem>{{0, 14311, 1}};
  r.tick();
  CHECK(r.bus.named("tk.bought").size() == 1);
  CHECK(r.lastStep() == "accept");
  r.tick();
  r.tick();
  r.tick(2000);
  CHECK(r.exec.last() == "accept 8839");  // 7048 spawns nearest the box NPC in the rig
  r.v.items = std::vector<game::InventoryItem>{{0, 14326, 1}};
  r.v.active = accepted();
  r.tick();
  CHECK(r.bus.named("tk.accepted").size() == 1);
  CHECK(r.bus.named("tk.accepted")[0].fields["containers"] == 5);
  CHECK(r.lastStep() == "box");
}

TEST_CASE("tk engine: the shop index can be overridden by config") {
  auto c = Rig::cfg();
  c.shopIndex = 3;
  Rig r(c);
  r.at(100, 0);
  r.tick();
  r.tick();
  r.tick();
  r.tick(2000);
  CHECK(r.exec.last() == "buy 14311 3 1");
}

TEST_CASE("tk engine: a refused step is retried once, then TK stops with step_timeout") {
  Rig r;
  r.at(100, 0);
  r.tick();
  for (int i = 0; i < 200 && r.eng.running(); ++i) r.tick(1000);  // the token never shows up
  CHECK_FALSE(r.eng.running());
  CHECK(r.eng.stopReason() == "step_timeout:buy");
  CHECK(r.exec.count("buy ") == 4);  // 2 attempts x 2 service tries
  auto stops = r.bus.named("tk.stopped");
  REQUIRE(stops.size() == 1);
  CHECK(stops[0].fields["reason"] == "step_timeout:buy");
}

TEST_CASE("tk engine: hunting asks Auto Farm for the monster's nearest spawn, rotates without kills") {
  Rig r;
  r.v.active = accepted();
  drop(*r.v.active, 8948);  // box delivered in container 1
  r.tick();
  REQUIRE(r.eng.hunt());
  CHECK(r.eng.hunt()->tids == std::set<std::uint32_t>{7008});
  CHECK(r.eng.hunt()->x == 300);  // nearest of (300,300) and (600,0) from (0,0)
  r.at(300, 300);
  r.tick();
  r.tick(3 * 60'000 + 1000);
  CHECK(r.eng.hunt()->x == 600);  // no kill there: the next spawn
  find(*r.v.active, 8842)->monsters[0].killed = 1;
  r.tick();
  CHECK(r.eng.running());
  r.tick(14 * 60'000);
  CHECK(r.eng.running());  // progress resets the stall clock
}

TEST_CASE("tk engine: a refused wait turn-in is retried until the cap, as the server timer may be longer") {
  Rig r;
  r.v.active = {entry(8815, -1, 0), entry(8837, 0, 0), entry(8847, 1, 5, 14335)};
  (*r.v.active)[2].acceptTime = kAccept - 2000;
  (*r.v.active)[2].waitSeconds = 1200;
  r.at(100, 0);
  r.tick();
  CHECK(r.lastStep() == "return");
  for (int i = 0; i < 30; ++i) r.tick(1000);
  int sent = r.exec.count("return 8847");
  CHECK(sent == 2);
  for (int i = 0; i < 70; ++i) r.tick(1000);  // retried after waitReturnRetryMs
  CHECK(r.exec.count("return 8847") > sent);
  CHECK(r.eng.running());
  drop(*r.v.active, 8847);
  drop(*r.v.active, 8837);
  drop(*r.v.active, 8815);
  r.v.character->exp = 82000;
  r.tick();
  CHECK(r.bus.named("tk.cycle_done").empty());  // no reward yet: wait for it
  r.v.items->push_back({5, 42871, 2});
  r.tick();
  REQUIRE(r.bus.named("tk.cycle_done").size() == 1);
  CHECK(r.bus.named("tk.cycle_done")[0].fields["exp_gain"] == 81000);
  CHECK(r.eng.cycles() == 1);
  CHECK(r.lastStep() == "buy");  // the loop starts again
}

TEST_CASE("tk engine: deaths in one cycle stop TK at the limit; revive restarts the step") {
  Rig r;
  r.v.active = accepted();
  drop(*r.v.active, 8948);
  r.tick();
  for (int i = 0; i < 3; ++i) {
    r.v.dead = true;
    r.tick();
    r.v.dead = false;
    r.tick();
  }
  CHECK_FALSE(r.eng.running());
  CHECK(r.eng.stopReason() == "too_many_deaths");
}

TEST_CASE("tk engine: tk-stop stops at once and closes nothing it did not open") {
  Rig r;
  r.tick();
  r.eng.stop();
  CHECK_FALSE(r.eng.running());
  CHECK(r.bus.named("tk.stopped")[0].fields["reason"] == "stopped");
  r.tick();
  CHECK(r.bus.named("tk.step").size() == 1);
}

TEST_CASE("tk engine: the root leaving without its reward is a failed cycle, not a loop") {
  Rig r;
  r.v.active = {entry(8815, -1, 0), entry(8837, 0, 0), entry(8847, 1, 5, 14335)};
  (*r.v.active)[2].acceptTime = kAccept;
  (*r.v.active)[2].waitSeconds = 1200;
  r.tick();
  r.v.active->clear();  // dropped or failed
  r.tick();
  CHECK(r.eng.running());
  r.tick(16'000);
  CHECK_FALSE(r.eng.running());
  CHECK(r.eng.stopReason() == "cycle_failed");
  CHECK(r.bus.named("tk.cycle_done").empty());
}

TEST_CASE("tk engine: coins gone without the token stops at once (wrong shop index), no second buy") {
  Rig r;
  r.at(100, 0);
  r.tick();
  r.tick();
  r.tick();
  r.tick(2000);
  CHECK(r.exec.last() == "buy 14311 2 1");
  r.v.money = 100'000 - 14'000;  // something else was bought
  r.v.items = std::vector<game::InventoryItem>{{0, 14310, 1}};
  r.tick(7000);
  CHECK_FALSE(r.eng.running());
  CHECK(r.eng.stopReason() == "buy_mismatch");
  CHECK(r.exec.count("buy ") == 1);
}

TEST_CASE("tk engine: an NPC below a roof is reached by an air hop, then greeted") {
  Rig r;
  features::NavConfig nc;
  nc.allowFly = true;
  nc.plan = [](float, float, float bx, float bz, const std::vector<game::Hazard>&) {
    return std::vector<features::NavLeg>{{bx, bz, false}};
  };
  features::Navigator nav(nc, r.exec, r.bus, r.clock);
  auto c = Rig::cfg();
  c.nav = &nav;
  features::TkEngine eng(c, r.exec, r.bus, r.clock);
  eng.start(70);
  r.v.host->position = {95, 12, 10};  // on the roof, 11 m from the envoy, 12 m above it
  r.clock.advance(250);
  eng.tick(r.v);  // buy: within approachM, straight to the approach
  for (int i = 0; i < 2; ++i) {
    r.clock.advance(250);
    eng.tick(r.v);
  }
  auto steps = r.bus.named("tk.step");
  CHECK(steps.back().fields["detail"] == "air hop: height");
  for (int i = 0; i < 3 && r.exec.count("takeoff") == 0; ++i) {
    r.clock.advance(1000);
    eng.tick(r.v);
  }
  CHECK(r.exec.count("takeoff") == 1);
  // ... flies and lands next to the NPC (the Navigator's own test covers the flight).
  r.v.host->position = {101, 0, 1};
  r.v.motion = game::Motion{0, 0, 0};
  nav.cancel();
  nav.go(101, 0, "tk", r.v.host->position);  // arrived at once
  for (int i = 0; i < 6; ++i) {
    r.clock.advance(1000);
    eng.tick(r.v);
  }
  CHECK(r.exec.count("hello ") == 1);
}
