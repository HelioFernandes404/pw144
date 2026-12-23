// Jobs asked for by name (tcg quest accept, deliver, do; tcg go), the automatic hand-in and what watch reports.
#include "fakes.h"
#include "features/guided_trip.h"
#include "features/quest/errand.h"
#include "features/quest/watch.h"
#include "features/questing.h"

#include <catch_amalgamated.hpp>

using namespace tcg;
using features::Errand;
using features::QuestEngine;
using nlohmann::json;
using Phase = QuestEngine::Phase;
using Report = QuestEngine::ErrandReport::State;

namespace {
constexpr std::uint32_t kNpc = 24979, kMob = 25102, kTask = 407;

game::ActiveQuest talk(std::uint32_t id, int parent = -1) {
  game::ActiveQuest q;
  q.id = id;
  q.name = "t" + std::to_string(id);
  q.method = 3;
  q.deliverNpc = kNpc;
  q.parent = parent;
  q.flow = {true, false, false, false, true};
  return q;
}

game::ActiveQuest kill(std::uint32_t id, int killed) {
  auto q = talk(id);
  q.method = 1;
  q.monsters = {{kMob, 5, killed, 0, 0}};
  return q;
}

std::vector<game::AwardChoice> twoRewards() { return {{{{10, 1}}, false}, {{{11, 1}}, false}}; }

struct Rig {
  platform::FakeClock clock;
  observability::RecordingBus bus;
  test::FakeExecutor exec;
  features::Navigator nav;
  std::unique_ptr<QuestEngine> eng;
  features::QuestView v;

  static features::NavConfig navCfg() {
    features::NavConfig c;
    c.allowFly = true;
    c.plan = [](float, float, float x, float z, const std::vector<game::Hazard>&) {
      return std::vector<features::NavLeg>{{x, z, false}};
    };
    return c;
  }
  explicit Rig(bool handIn = true, bool withNav = false, float npcX = 100, int tries = 1) : nav(navCfg(), exec, bus, clock) {
    features::QuestConfig c;
    game::TaskInfo t;
    t.id = kTask;
    t.name = "offer";
    t.giverNpc = t.deliverNpc = kNpc;
    t.method = 1;
    t.monsterCount = 1;
    c.catalog = {t};
    c.npcSpawns = {{kNpc, {{npcX, 0, 0}}}};
    c.mobSpawns = {{kMob, {{400, 0, 0}}}};
    c.service.settleMs = 0;
    c.service.tries = tries;
    c.activeOnly = true;
    c.handIn = handIn;
    if (withNav) c.nav = &nav;
    eng = std::make_unique<QuestEngine>(std::move(c), exec, bus, clock);
    v.host = game::HostState{1, 2, {0, 0, 0}};
    v.character = game::Character{0x8d4c0, 12, 0, 0, 0, 0, 0, 0, 0};
    v.active = std::vector<game::ActiveQuest>{};
    v.finished = std::set<std::uint32_t>{};
    v.npcs = std::vector<game::ServiceNpc>{{0x8010cd73, kNpc, {npcX + 1, 0, 0}}};
    v.items = std::vector<game::InventoryItem>{};
  }
  void tick(std::int64_t ms = 250) {
    clock.advance(ms);
    eng->tick(v);
  }
  void run(int seconds) {
    for (int i = 0; i < seconds; ++i) tick(1000);
  }
  // At the NPC until the service is sent.
  void serve() {
    tick();
    v.host->position = {100, 0, 0};
    tick();
    tick(2000);
  }
};
}  // namespace

TEST_CASE("hand-in: with hand_in = auto a finished Task is returned with choice 0") {
  Rig r;
  r.eng->start();
  r.v.active = std::vector{kill(kTask, 5)};
  r.serve();
  CHECK(r.exec.last() == "return 407 0");
  r.v.active->clear();
  r.v.finished->insert(kTask);
  r.run(30);
  CHECK(r.exec.count("return") == 1);
  CHECK(r.eng->phase() == Phase::Idle);
}

TEST_CASE("hand-in: more than one reward waits for the user's choice") {
  Rig r;
  r.eng->start();
  r.v.active = std::vector{talk(kTask)};
  (*r.v.active)[0].choices = twoRewards();
  r.run(30);
  CHECK(r.exec.count("return") == 0);
  REQUIRE(r.eng->works().size() == 1);
  CHECK(r.eng->works()[0].reason == "needs_choice");
  CHECK(r.eng->works()[0].choices.size() == 2);
  CHECK(r.eng->status()["active"]["ready"][0]["choices"][1]["items"][0]["tid"] == 11);
  r.eng->choose(kTask, 7);  // there is no such reward
  r.run(5);
  CHECK(r.exec.count("return") == 0);
  r.eng->choose(kTask, 1);
  for (int i = 0; i < 40 && r.eng->phase() != Phase::Walking; ++i) r.tick(1000);
  r.v.host->position = {100, 0, 0};
  r.tick();
  r.tick(2000);
  CHECK(r.exec.last() == "return 407 1");
}

TEST_CASE("hand-in: a choice of the container that closes with the step is not guessed") {
  auto root = talk(966);
  root.method = 0;
  root.deliverNpc = 0;
  root.flow = {true, true, false, false, false};
  root.child = 1;
  root.choices = twoRewards();
  auto step = talk(967, 0);
  step.flow.closesParent = true;
  std::vector<game::ActiveQuest> all{root, step};
  features::HandInRules rules;
  rules.automatic = true;
  rules.choices[966] = 1;
  std::string why;
  CHECK_FALSE(features::rewardChoice(all, 1, rules, why));
  CHECK(why == "choice_unknown");
  all[0].choices.clear();
  all[1].choices = twoRewards();
  CHECK(features::rewardChoice(all, 1, rules, why) == 1U);  // given for the Task, taken by its step
}

TEST_CASE("errand: what comes next, over what memory says") {
  using What = features::ErrandStep::What;
  Rig r;
  auto info = r.eng->config().catalog[0];
  info.retakeFailed = false;
  Errand e{Errand::Kind::Do, kTask, false};
  auto step = [&](std::vector<features::ActiveWork> works = {}) { return features::errandStep(e, &info, r.v, works); };
  CHECK(step().what == What::Accept);
  info.levelMin = 13;
  CHECK(step().reason == "level");
  info.levelMin = 0;
  info.premises = {406};
  CHECK(step().reason == "prerequisite");
  info.premises.clear();
  r.v.finished->insert(kTask);
  CHECK(step().reason == "finished");
  r.v.finished->clear();
  r.v.failed = std::set<std::uint32_t>{kTask};
  CHECK(step().reason == "failed");
  e.kind = Errand::Kind::Deliver;
  CHECK(step().reason == "not_active");

  r.v.failed->clear();
  r.v.active = std::vector{kill(kTask, 0)};
  features::ActiveWork w;
  w.task = w.root = kTask;
  w.state = features::ActiveWork::State::Hunt;
  CHECK(step({w}).reason == "not_done");
  e.kind = Errand::Kind::Do;
  CHECK(step({w}).what == What::Work);
  w.state = features::ActiveWork::State::Ready;
  w.reason = "needs_choice";
  CHECK(step({w}).reason == "needs_choice");
  e.kind = Errand::Kind::Accept;
  CHECK(step({w}).what == What::Done);

  e.kind = Errand::Kind::Do;
  e.seenActive = true;
  r.v.active->clear();
  CHECK(step().what == What::Done);
  r.v.failed->insert(kTask);
  CHECK(step().reason == "task_failed");
}

TEST_CASE("errand: accept walks to the giver, takes that Task and ends") {
  Rig r(false);
  r.eng->run({Errand::Kind::Accept, kTask});
  CHECK(r.eng->errand().state == Report::Running);
  r.serve();
  CHECK(r.exec.last() == "accept 407");
  r.v.active->push_back(kill(kTask, 0));
  r.run(5);
  CHECK(r.eng->errand().state == Report::Done);
  CHECK(r.exec.count("accept") == 1);
}

TEST_CASE("errand: do accepts, hunts and hands in, although hand_in is the user's") {
  Rig r(false);
  r.eng->run({Errand::Kind::Do, kTask});
  r.serve();
  REQUIRE(r.exec.last() == "accept 407");
  r.v.active = std::vector{kill(kTask, 0), kill(500, 0)};
  r.run(3);
  REQUIRE(r.eng->hunt());
  CHECK(r.eng->hunt()->task == kTask);
  (*r.v.active)[0].monsters[0].killed = 5;
  r.run(1);
  r.serve();
  CHECK(r.exec.last() == "return 407 0");
  r.v.active->erase(r.v.active->begin());
  r.v.finished->insert(kTask);
  r.run(3);
  CHECK(r.eng->errand().state == Report::Done);
}

TEST_CASE("errand: a refusal ends it with the reason; a new one may try again") {
  Rig r;
  r.eng->run({Errand::Kind::Accept, kTask});
  r.serve();
  r.run(60);
  CHECK(r.eng->errand().state == Report::Failed);
  CHECK(r.eng->errand().reason == "accept_refused");
  r.eng->run({Errand::Kind::Accept, kTask});
  CHECK(r.eng->errand().state == Report::Running);
  r.eng->endErrand();
  CHECK(r.eng->errand().state == Report::None);
}

TEST_CASE("quest trips: flown when a flight item is worn and the NPC is far, never in the default mode") {
  for (bool wings : {true, false}) {
    Rig r(true, true, 900);
    r.v.canFly = wings;
    r.eng->start();
    r.v.active = std::vector{talk(kTask)};
    r.run(4);
    CHECK((r.exec.count("takeoff") > 0) == wings);
  }
  Rig near(true, true, 50);
  near.v.canFly = true;
  near.eng->start();
  near.v.active = std::vector{talk(kTask)};
  near.run(4);
  CHECK(near.exec.count("takeoff") == 0);
}

TEST_CASE("guided trip: arrives, pauses while the user steers, goes on after the calm") {
  Rig r;
  features::GuidedTrip trip({}, r.nav, r.clock);
  using State = features::GuidedTrip::State;
  features::NavView at{{0, 0, 0}, {}};
  std::optional<game::MoveOrder> move;
  auto run = [&](int seconds) {
    for (int i = 0; i < 4 * seconds && trip.active(); ++i) r.clock.advance(250), trip.tick(at, move);
    return trip.state();
  };
  trip.start({200, 0, 0}, features::GuidedTrip::Mode::Walk, true);
  run(1);
  CHECK(r.exec.last() == "moveto 200 0");
  CHECK(r.exec.count("takeoff") == 0);
  move = game::MoveOrder{game::MoveOrder::Straight, {0, 0, 90}};
  CHECK(run(3) == State::Paused);
  CHECK(trip.reason() == "user_steering");
  auto sent = r.exec.log.size();
  CHECK(run(30) == State::Paused);  // still steering
  CHECK(r.exec.log.size() == sent);
  move.reset();
  run(21);
  CHECK(trip.state() == State::Running);
  for (float x = 0; x < 200 && trip.active(); x += 1) at.position = {x, 0, 0}, run(1);
  CHECK(trip.state() == State::Arrived);
}

TEST_CASE("watch: only what is worth waking someone for") {
  auto state = [](json tasks, json extra = json::object()) {
    json s{{"level", 12}, {"tasks", std::move(tasks)}, {"quest_mode", true}};
    s.update(extra);
    return s;
  };
  json work{{"task", 1}, {"step", 2}, {"state", "working"}};
  auto ready = work, blocked = work;
  ready["state"] = "ready";
  blocked.update({{"state", "blocked"}, {"reason", "needs_teleport"}});
  auto what = [](const json& a, const json& b) {
    std::vector<std::string> out;
    for (const auto& c : features::questChanges(a, b)) out.push_back(c["what"]);
    return out;
  };
  using V = std::vector<std::string>;
  auto s = state({work});
  CHECK(what(s, s).empty());
  CHECK(what(s, state({work}, {{"exp", 5}})).empty());
  CHECK(what(s, state({ready})) == V{"task_ready", "all_done"});
  CHECK(what(s, state({blocked, {{"task", 3}, {"step", 3}, {"state", "working"}}})) == V{"task_blocked"});
  CHECK(what(s, state(json::array())) == V{"task_closed", "all_done"});
  CHECK(what(s, state({work}, {{"level", 13}})) == V{"level_up"});
  CHECK(what(s, state({work}, {{"dead", true}})) == V{"died"});
  CHECK(what(s, state({work}, {{"recoveries", 3}})) == V{"stuck"});
  auto unreadable = s;
  unreadable.erase("tasks");
  CHECK(what(s, unreadable).empty());

  auto job = [&](const char* st) { return state({work}, {{"quest_mode", false}, {"job", {{"id", 4}, {"state", st}}}}); };
  CHECK(what(job("running"), job("done")) == V{"job_done"});
  CHECK(what(job("done"), job("done")).empty());
  CHECK(features::questBusy(job("paused")));
  CHECK_FALSE(features::questBusy(job("failed")));
}

TEST_CASE("npc: no answer: a few steps aside, then back and the service again") {
  Rig r(true, false, 100, 3);
  r.eng->start();
  r.v.active = std::vector{talk(kTask)};
  std::string moved;
  for (int i = 0; i < 120 && r.exec.count("return") < 2; ++i) {
    if (auto last = r.exec.last(); last.starts_with("moveto") && last != moved) {
      moved = last;  // walks there in small steps: nobody jumped
      auto& p = r.v.host->position;
      platform::Vec3 to = last.starts_with("moveto 114") ? platform::Vec3{115, 0, 15} : platform::Vec3{100, 0, 0};
      for (int k = 0; k < 20; ++k) {
        p = {p.x + (to.x - p.x) / 4, 0, p.z + (to.z - p.z) / 4};
        r.tick(250);
      }
    }
    r.tick(500);
  }
  CHECK(r.exec.count("moveto 114") == 1);
  CHECK(r.exec.count("return 407 0") == 2);
}
