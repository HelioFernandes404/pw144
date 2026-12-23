// The Daemon side of the jobs and queries (tcg char, equip, use, points, npc, kill, quest, teleport):
// socket command -> job -> outcome, over a memory image and a recording executor.
#include "apps/daemon/level_activity.h"
#include "fakes.h"
#include "fixture.h"
#include "game/mobs.h"
#include "game/quests.h"

#include <catch_amalgamated.hpp>
#include <chrono>
#include <ctime>
#include <functional>
#include <thread>

#include <unistd.h>

#include <cmath>
#include <filesystem>
#include <functional>

using namespace tcg;
using nlohmann::json;
using test::WorldFixture;

namespace {

namespace fs = std::filesystem;
namespace h = offsets::host;
namespace k = offsets::constants::task;
namespace tt = offsets::task_template;

constexpr std::uint32_t kPacks = 0x3000000, kNpcs = 0x3100000, kTasks = 0x3200000, kTemplates = 0x4000000;
constexpr std::uint32_t kActive = kTasks + 0x1000, kFinished = kTasks + 0x4000;
constexpr std::uint32_t kGiver = 2181, kTaker = 3166, kTask = 407, kPrey = 4081;

fs::path install() { return fs::path(TCG_SOURCE_DIR) / "The Classic PW 1.4.4"; }

struct Rig {
  std::shared_ptr<WorldFixture> client = std::make_shared<WorldFixture>();
  platform::ImageMemory& mem = client->mem;
  platform::Vec3 at{487, 259, 3239};
  fs::path dir = fs::temp_directory_path() / ("tcg-jobs-" + std::to_string(::getpid()));
  daemon::Options options;
  platform::FakeClock clock;
  test::FakeExecutor exec;
  std::unique_ptr<observability::EventLog> log;
  std::unique_ptr<daemon::DaemonBus> bus;
  std::unique_ptr<daemon::Incidents> incidents;
  std::unique_ptr<platform::UnixServer> server;
  std::unique_ptr<daemon::AiHub> ai;
  std::unique_ptr<daemon::LevelActivity> level;
  daemon::World world;
  platform::ImageMemory fresh;
  std::function<void()> game = [] {};  // what the server does with what was sent, each tick
  int npcs = 0;

  Rig() {
    fs::remove_all(dir);
    fs::create_directories(dir / "account-9");
    auto& a = options.account;
    a.id = 9;
    a.original = install();
    a.skillTable = fs::path(TCG_SOURCE_DIR) / "re" / "data" / "skills.jsonl";
    a.runDir = dir / "account-9";
    a.questActiveOnly = true;
    a.mount.ride = a.mount.feed = true;  // no mount in the corral, except in its test
    a.questResumeDelayMs = 1000;
    log = std::make_unique<observability::EventLog>(
        observability::EventLogOptions{.dir = a.runDir, .account = 9, .echoToStdout = false}, clock);
    bus = std::make_unique<daemon::DaemonBus>(*log);
    incidents = std::make_unique<daemon::Incidents>(*log);
    server = std::make_unique<platform::UnixServer>(dir / "s.sock");
    ai = std::make_unique<daemon::AiHub>(options, *server, *bus, clock);
    character();
    tasks();
    world.memory = std::shared_ptr<const platform::Memory>(client, &client->mem);
    level = std::make_unique<daemon::LevelActivity>(daemon::Services{a, false, false, exec, *bus, *incidents, *ai, clock});
    fresh = mem;
    read();
  }
  // As built, for the next test: loading the Client's data takes seconds.
  void reset() {
    game = [] {};
    mem = fresh;
    at = {487, 259, 3239};
    npcs = 0;
    read();
    ask({{"type", "job.stop"}});
    clock.advance(60'000);
    exec.log.clear();
    seen = 0;
    goal.reset();
  }
  ~Rig() {
    level.reset();
    ai.reset();
    server.reset();
    log.reset();
    fs::remove_all(dir);
  }

  void host(std::uint32_t field, std::int32_t v) { mem.put<std::int32_t>(WorldFixture::kHost + field, v); }
  void character() {
    client->setPosition(at.x, at.y, at.z);
    host(h::id, 0x8d4c0);
    host(h::level, 14);
    host(h::exp, 100);
    host(h::profession, 7);
    host(h::cur_hp, 500), host(h::max_hp, 500), host(h::cur_mp, 400), host(h::max_mp, 400);
    host(h::money, 5000);
    host(h::unspent_points, 5);
    host(h::str_, 10), host(h::agi, 10), host(h::int_, 40), host(h::vit, 12);
    client->zero(kPacks, 0x10000);
    pack(h::pack, 0, 8);
    pack(h::equip_pack, 1, 24);
    pack(h::task_pack, 2, 8);
    client->zero(kNpcs, 0x40000);
    mem.put<std::uint32_t>(WorldFixture::kWorld + offsets::world::npc_manager, kNpcs);
    mem.put<std::uint32_t>(kNpcs, offsets::npc_manager::vtable);
    mem.put<std::uint32_t>(kNpcs + offsets::npc_manager::buckets, kNpcs + 0x1000);
    mem.put<std::uint32_t>(kNpcs + offsets::npc_manager::bucket_count, 16);
    mem.put<std::uint32_t>(WorldFixture::kHost + h::waypoints, kNpcs + 0x2000);
    host(h::waypoint_count, 2);
    mem.put<std::uint16_t>(kNpcs + 0x2000, 2101);
    mem.put<std::uint16_t>(kNpcs + 0x2002, 3501);
  }
  void pack(std::uint32_t field, std::uint32_t n, int slots) {
    auto p = kPacks + n * 0x4000;
    mem.put<std::uint32_t>(WorldFixture::kHost + field, p);
    mem.put<std::uint32_t>(p, 0xdf0444);
    mem.put<std::uint32_t>(p + 0x0c, p + 0x100);
    mem.put<std::int32_t>(p + 0x10, slots);
  }
  // Pack 0: bag, 1: worn. count 0 empties the slot.
  void item(std::uint32_t n, int slot, std::uint32_t tid, int count, std::uint32_t mask = 0) {
    auto p = kPacks + n * 0x4000, o = p + 0x200 + static_cast<std::uint32_t>(slot) * 0x100;
    mem.put<std::uint32_t>(p + 0x100 + 4 * slot, count ? o : 0);
    mem.put<std::uint32_t>(o + offsets::item::tid, tid);
    mem.put<std::int32_t>(o + offsets::item::count, count);
    mem.put<std::uint32_t>(o + offsets::item::equip_mask, mask);
  }
  // Learned skills {id, level}: the active array; 190 is a passive one.
  void skills(const std::vector<std::pair<int, int>>& known) {
    std::uint32_t n = 0, passive = 0;
    client->zero(kPacks + 0x10000, 0x4000);
    auto actives = kPacks + 0x10000, passives = actives + 0x200;
    for (auto [id, rank] : known) {
      auto o = actives + 0x1000 + (n + passive) * 0x40;
      mem.put<std::uint32_t>(id == 190 ? passives + 4 * passive++ : actives + 4 * n++, o);
      mem.put<std::uint32_t>(o, offsets::skill::vtable);
      mem.put<std::int32_t>(o + offsets::skill::id, id);
      mem.put<std::int32_t>(o + offsets::skill::level, rank);
    }
    mem.put<std::uint32_t>(WorldFixture::kHost + h::skills, actives);
    host(h::skill_count, static_cast<std::int32_t>(n));
    mem.put<std::uint32_t>(WorldFixture::kHost + h::passive_skills, passives);
    host(h::passive_skill_count, static_cast<std::int32_t>(passive));
  }
  // Returns the object's address.
  std::uint32_t npc(std::uint32_t id, std::uint32_t tid, const platform::Vec3& p, bool monster = false) {
    auto n = static_cast<std::uint32_t>(npcs++);
    auto node = kNpcs + 0x3000 + n * 0x20, o = kNpcs + 0x4000 + n * 0x1000, bucket = kNpcs + 0x1000 + 4 * (id % 16);
    mem.put<std::uint32_t>(node + offsets::hash_node::next, *mem.u32(bucket));
    mem.put<std::uint32_t>(node + offsets::hash_node::object, o);
    mem.put<std::uint32_t>(node + offsets::hash_node::key, id);
    mem.put<std::uint32_t>(bucket, node);
    mem.put<std::uint32_t>(o, monster ? offsets::npc::vtable : offsets::npc_server::vtable);
    mem.put<std::uint32_t>(o + offsets::npc::id, id);
    mem.put<std::uint32_t>(o + offsets::npc::tid, tid);
    mem.put<platform::Vec3>(o + offsets::world_object::position, p);
    return o;
  }

  // Every Task of the file has a template; ours gives exp for three kills.
  void tasks() {
    client->zero(kTasks, 0x8000);
    mem.put<std::uint32_t>(WorldFixture::kHost + h::task_interface, kTasks);
    mem.put<std::uint32_t>(kTasks, offsets::task_interface::vtable);
    mem.put<std::uint32_t>(kTasks + offsets::task_interface::active_list, kActive);
    mem.put<std::uint32_t>(kTasks + offsets::task_interface::finished_list, kFinished);
    auto catalog = game::loadTaskFile(install() / "data" / "tasks.data");
    constexpr std::uint32_t kBuckets = 4096, kSize = 0x600, kMan = kTasks + 0x7000, kExtra = kTasks + 0x6000;
    auto heads = kTemplates, nodes = heads + 4 * kBuckets, block = nodes + 0x20 * static_cast<std::uint32_t>(catalog.size());
    client->zero(kTemplates, block - kTemplates + catalog.size() * kSize);
    mem.put<std::uint32_t>(WorldFixture::kGame + offsets::game::task_manager, kMan);
    mem.put<std::uint32_t>(kMan + offsets::task_manager::buckets, heads);
    mem.put<std::uint32_t>(kMan + offsets::task_manager::bucket_count, kBuckets);
    for (std::uint32_t i = 0; i < catalog.size(); ++i) {
      const auto& t = catalog[i];
      auto node = nodes + 0x20 * i, templ = block + kSize * i, head = heads + 4 * (t.id % kBuckets);
      mem.put<std::uint32_t>(node + k::node_next, *mem.u32(head));
      mem.put<std::uint32_t>(node + k::node_id, t.id);
      mem.put<std::uint32_t>(node + k::node_template, templ);
      mem.put<std::uint32_t>(head, node);
      mem.put<std::uint32_t>(templ, tt::vtable);
      mem.put<std::uint32_t>(templ + tt::id, t.id);
      if (t.id != kTask) continue;
      ours = templ;
      mem.put<std::uint32_t>(templ + tt::giver_npc, t.giverNpc);
      mem.put<std::uint32_t>(templ + tt::deliver_npc, t.deliverNpc);
      mem.put<std::uint32_t>(templ + tt::method, k::method_kill);
      mem.put<std::uint32_t>(templ + tt::finish_type, 1);
      mem.put<std::uint32_t>(templ + tt::monster_count, 1);
      mem.put<std::uint32_t>(templ + tt::monsters, kExtra);
      mem.put<std::uint32_t>(kExtra, kPrey);
      mem.put<std::uint32_t>(kExtra + 4, 3);
      mem.put<std::uint32_t>(templ + tt::award_success, kExtra + 0x100);
      mem.put<std::uint32_t>(kExtra + 0x100 + k::award_exp, 900);
    }
  }
  std::uint32_t ours = 0;
  void active(std::uint32_t id, int killed) {
    auto e = kActive + k::active_entries;
    mem.put<std::uint8_t>(kActive, id ? 1 : 0);
    mem.put<std::uint16_t>(e + k::active_id, static_cast<std::uint16_t>(id));
    mem.put<std::uint8_t>(e + k::active_parent, 0xff);
    mem.put<std::uint8_t>(e + k::active_child, 0xff);
    mem.put<std::uint32_t>(e + k::active_template, ours);
    mem.put<std::uint16_t>(e + k::active_kills, static_cast<std::uint16_t>(killed));
  }
  void finished(std::uint32_t id) {
    mem.put<std::uint16_t>(kFinished, 1);
    mem.put<std::uint32_t>(kFinished + k::finished_entries, id);
  }

  void place(const platform::Vec3& p) {
    at = p;
    client->setPosition(p.x, p.y, p.z);
    read();
  }
  void read() {
    world.readAll();
    world.exec = features::ExecutorState{};
  }
  // The character walks to the last order, 8 m/s.
  void walk() {
    if (exec.log.size() != seen) {
      for (; seen < exec.log.size(); ++seen) {
        float x = 0, z = 0;
        if (std::sscanf(exec.log[seen].c_str(), "moveto %f %f", &x, &z) == 2) goal = platform::Vec3{x, at.y, z};
        if (exec.log[seen] == "stop") goal.reset();
      }
    }
    if (!goal) return;
    double d = std::hypot(goal->x - at.x, goal->z - at.z);
    auto f = static_cast<float>(d > 2 ? 2 / d : 1);
    at.x += (goal->x - at.x) * f;
    at.z += (goal->z - at.z) * f;
    client->setPosition(at.x, at.y, at.z);
    if (d <= 2) goal.reset();
  }
  std::size_t seen = 0;
  std::optional<platform::Vec3> goal;

  // No tick and no answer may hold the Daemon (it froze on 2026-12-22): CPU time of this thread, so that
  // a busy machine does not count.
  static void brief(const std::function<void()>& f) {
    auto ms = [] {
      timespec t{};
      clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
      return static_cast<double>(t.tv_sec) * 1000 + static_cast<double>(t.tv_nsec) / 1e6;
    };
    auto from = ms();
    f();
    CHECK(ms() - from < 200);
  }
  void tick(int ms = 250) {
    clock.advance(ms);
    walk();
    game();
    read();
    brief([&] { level->tick(world, {true, false, nullptr}); });
  }
  json ask(const json& asked) {
    read();
    auto req = json::parse(asked.dump());  // as it comes from the socket
    std::optional<json> r;
    brief([&] { r = level->handle({1, req.at("type").get<std::string>(), req}, world); });
    REQUIRE(r);
    return *r;
  }
  json start(const std::string& kind, json fields = json::object()) {
    fields.update({{"type", "job.start"}, {"kind", kind}});
    return ask(fields);
  }
  json job() {
    json status;
    level->describe(status);
    return status.value("job", json::object());
  }
  // Ticks until the job ends.
  json finish(int seconds = 60) {
    for (int i = 0; i < seconds * 4 && (job()["state"] == "running" || job()["state"] == "paused"); ++i) {
      tick();
      // The clock is a fake one, the search for a route is not: let it end.
      if (exec.count("moveto") == 0) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return job();
  }
  bool sent(const std::string& command) const { return std::find(exec.log.begin(), exec.log.end(), command) != exec.log.end(); }
};

platform::Vec3 spawnOf(std::uint32_t tid) {
  static const auto kData = game::loadMobData(install());
  for (const auto& s : kData.spawns)
    if (s.tid == tid && s.map == "world") return {s.x, s.y, s.z};
  FAIL("no spawn of " << tid);
  return {};
}

Rig& rig() {
  static Rig shared;
  shared.reset();
  return shared;
}

bool installed() { return fs::exists(install() / "data" / "elements.data"); }

}  // namespace

TEST_CASE("jobs: equipping ends when memory shows the item worn, and fails when it does not") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  r.item(0, 3, 12837, 1, 1);  // an orb: weapon slot, level 8, int 16
  r.item(1, 0, 12830, 1, 1);
  auto reply = r.start("equip", {{"slot", 3}});
  INFO(reply.dump());
  CHECK(r.exec.last() == "useitem 3");
  CHECK(r.job()["state"] == "running");
  CHECK(r.start("points", {{"int", 1}})["type"] == "error");  // one at a time
  r.tick();
  CHECK(r.job()["state"] == "running");
  r.item(0, 3, 12830, 1, 1);
  r.item(1, 0, 12837, 1, 1);
  r.tick();
  CHECK(r.job()["state"] == "done");
  CHECK(r.job()["result"]["worn"]["name"] == "☆Roda de Gelo Azulada");

  CHECK(r.start("equip", {{"slot", 3}, {"dry_run", true}})["what"]["replaces"]["item"] == 12837);
  CHECK(r.start("go", {{"x", r.at.x}, {"z", r.at.z}, {"dry_run", true}})["type"] == "error");
  CHECK(r.exec.count("useitem") == 1);
  r.start("equip", {{"slot", 3}});
  auto end = r.finish(10);  // the server did nothing
  CHECK(end["state"] == "failed");
  CHECK(end["reason"] == "not_worn");

  r.host(h::int_, 3);
  r.item(0, 4, 12837, 1, 1);
  auto refused = r.start("equip", {{"slot", 4}});
  CHECK(refused["type"] == "error");
  CHECK_FALSE(refused["missing"].empty());
}

TEST_CASE("jobs: using an item is done when the bag has fewer") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  r.item(0, 2, 36092, 5);
  CHECK(r.start("use", {{"item", 36092}, {"dry_run", true}})["type"] == "dry_run");
  CHECK(r.exec.log.empty());
  CHECK(r.start("use", {{"slot", 7}})["type"] == "error");
  r.start("use", {{"item", 36092}});
  CHECK(r.exec.last() == "useitem 2");
  r.item(0, 2, 36092, 4);
  r.tick();
  CHECK(r.job()["state"] == "done");
  CHECK(r.job()["result"]["left"] == 4);
  r.start("use", {{"slot", 2}});
  CHECK(r.finish(10)["reason"] == "nothing_used");
}

TEST_CASE("jobs: points are spent only when asked, and read back") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  auto dry = r.start("points", {{"int", 4}, {"vit", 1}, {"dry_run", true}});
  CHECK(dry["what"]["spend"] == 5);
  CHECK(dry["what"]["after"]["int"] == 44);
  CHECK(r.start("points", {{"int", 6}})["type"] == "error");
  CHECK(r.start("points", {{"int", -1}})["type"] == "error");
  CHECK(r.start("points")["type"] == "error");
  CHECK(r.exec.log.empty());
  r.start("points", {{"int", 4}, {"vit", 1}});
  CHECK(r.exec.last() == "points 1 4 0 0");
  r.host(h::int_, 44), r.host(h::vit, 13), r.host(h::unspent_points, 0);
  r.tick();
  CHECK(r.job()["state"] == "done");
  CHECK(r.job()["result"]["free_points"] == 0);
}

TEST_CASE("jobs: a trip walks there; stop ends it and the character") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  json near{{"x", r.at.x - 8}, {"z", r.at.z + 8}};
  auto reply = r.start("go", near);
  INFO(reply.dump());
  auto end = r.finish();
  INFO(end.dump());
  CHECK(end["state"] == "done");
  CHECK(r.exec.count("moveto") > 0);
  CHECK(std::hypot(r.at.x - near["x"].get<float>(), r.at.z - near["z"].get<float>()) < 6);

  r.start("go", {{"x", r.at.x + 12}, {"z", r.at.z - 12}});
  r.tick();
  CHECK(r.ask({{"type", "farm.start"}})["type"] == "error");
  CHECK(r.ask({{"type", "job.stop"}})["type"] == "ok");
  CHECK(r.job()["state"] == "cancelled");
  CHECK(r.exec.last() == "stop");
  auto sent = r.exec.log.size();
  for (int i = 0; i < 20; ++i) r.tick();
  CHECK(r.exec.log.size() == sent);
}

// A hungry horse in the corral, 99 Água Fresca, and a server that answers.
void stableHorse(Rig& r) {
  namespace pd = offsets::pet_data;
  constexpr std::uint32_t kCorral = 0x5f000000, kHorse = kCorral + 0x400;
  constexpr auto kRiding = WorldFixture::kHost + offsets::host::riding;
  r.client->zero(kCorral, 0x1000);
  r.mem.put<std::uint32_t>(WorldFixture::kHost + offsets::host::pet_corral, kCorral);
  r.mem.put<std::uint32_t>(kCorral, offsets::pet_corral::vtable);
  r.mem.put<std::uint32_t>(kCorral + offsets::pet_corral::slots, kHorse);
  r.mem.put<std::uint32_t>(kHorse, pd::vtable);
  r.mem.put<std::uint32_t>(kHorse + pd::species, 66212);
  r.mem.put<std::int32_t>(kHorse + pd::hunger, 1);
  r.mem.put<float>(kHorse + pd::hp_ratio, 1.0F);
  r.item(0, 4, 8796, 99);
  r.game = [&r] {
    if (r.exec.last() == "mount 0") r.mem.put<std::uint32_t>(kRiding, 66212);
    if (r.exec.last() == "dismount") r.mem.put<std::uint32_t>(kRiding, 0);
    if (r.exec.last() == "useitem 4") r.item(0, 4, 8796, 98), r.mem.put<std::int32_t>(kHorse + pd::hunger, 0);
  };
}

TEST_CASE("jobs: with wings and a mount, a trip with a good way by ground is ridden, and the mount gets its water") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  stableHorse(r);
  r.mem.put<float>(WorldFixture::kHost + offsets::host::fly_speed, 5.2F);
  r.item(1, game::kFlightSlot, 2096, 1, 0x1000);
  auto from = r.at;
  auto end = (r.start("go", {{"x", r.at.x - 120}, {"z", r.at.z - 60}}), r.finish());
  INFO(end.dump());
  for (const auto& l : r.exec.log) UNSCOPED_INFO(l);
  CHECK(end["state"] == "done");
  CHECK(game::distance2d(from, r.at) > 100);
  CHECK(r.exec.count("mount") == 1);
  CHECK(r.exec.count("dismount") == 1);
  CHECK(r.exec.count("useitem 4") == 1);
  CHECK(r.exec.count("takeoff") == 0);
  json status;
  r.world.describe(status);
  CHECK(status["mount"]["hunger"] == 0);
  CHECK(status["mount"]["riding"] == false);
}

TEST_CASE("jobs: a Barbaro without wings told to walk rides there, waters the horse and gets off") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  stableHorse(r);
  r.host(h::profession, 4), r.host(h::level, 20);
  auto end = (r.start("go", {{"x", r.at.x - 120}, {"z", r.at.z - 60}, {"walk", true}}), r.finish());
  INFO(end.dump());
  for (const auto& l : r.exec.log) UNSCOPED_INFO(l);
  CHECK(end["state"] == "done");
  CHECK(r.exec.count("mount") == 1);
  CHECK(r.exec.count("useitem 4") == 1);
  CHECK(r.exec.last() == "dismount");
}

TEST_CASE("jobs: buying shows the cost, pays only when asked and reads the bag and the gold") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  constexpr std::uint32_t kSeller = 24979;
  auto npc = spawnOf(kSeller);
  r.npc(0x80100001, kSeller, npc);
  r.place({npc.x + 1, npc.y, npc.z});
  auto shop = r.ask({{"type", "npc.shop"}, {"npc", kSeller}});
  INFO(shop.dump());
  json good;
  for (const auto& g : shop["goods"])
    if (g.contains("price") && g["price"].get<int>() * 2 <= 5000 && good.is_null()) good = g;
  REQUIRE_FALSE(good.is_null());
  auto tid = good["item"].get<std::uint32_t>();
  int price = good["price"].get<int>();
  json want{{"npc", kSeller}, {"item", tid}, {"count", 2}};
  auto dry = want;
  dry["dry_run"] = true;
  CHECK(r.start("buy", dry)["what"]["cost"] == 2 * price);
  auto dear = want;
  dear["count"] = 1000;
  CHECK(r.start("buy", dear)["type"] == "error");
  CHECK(r.start("buy", {{"npc", kSeller}, {"item", 1}})["type"] == "error");
  json water{{"npc", 11561}, {"item", 8796}, {"count", 100}, {"dry_run", true}};
  CHECK(r.start("buy", water)["what"]["cost"] == 5000);
  water["dry_run"] = false, water["count"] = 101;
  CHECK(r.start("buy", water)["error"] == "not enough gold: 5050");
  CHECK(r.exec.log.empty());

  r.game = [&] {
    if (r.exec.count("buy ")) r.item(0, 5, tid, 2), r.host(h::money, 5000 - 2 * price);
  };
  r.start("buy", want);
  auto end = r.finish();
  INFO(end.dump());
  CHECK(end["state"] == "done");
  CHECK(end["result"]["gold_spent"] == 2 * price);
  CHECK(r.exec.count("hello") == 1);
  CHECK(r.exec.count("buy " + std::to_string(tid) + " ") == 1);

  r.game = [] {};
  r.start("buy", want);
  CHECK(r.finish(120)["reason"] == "refused");
}

TEST_CASE("jobs: kills are counted by Auto Farm") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  constexpr std::uint32_t kMob = 1254, kId = 0x80100009;
  auto spawn = spawnOf(kMob);
  r.place({spawn.x + 5, spawn.y, spawn.z});
  auto o = r.npc(kId, kMob, spawn, true);
  r.mem.put<std::int32_t>(o + offsets::npc::level, 14);
  r.mem.put<std::int32_t>(o + offsets::npc::cur_hp, 1238);
  r.mem.put<std::int32_t>(o + offsets::npc::max_hp, 1238);
  auto mobs = r.ask({{"type", "mobs.list"}});
  REQUIRE(mobs["monsters"].size() == 1);
  CHECK(mobs["monsters"][0]["name"] == "Peste Escandalosa");
  auto reply = r.start("kill", {{"monster", "peste escandalosa"}, {"count", 1}});
  INFO(reply.dump());
  int hits = 0;
  r.game = [&] {
    if (r.sent("select " + std::to_string(kId))) r.mem.put<std::uint32_t>(WorldFixture::kHost + h::selected_target, kId);
    if (r.exec.count("attack") + r.exec.count("cast") > 0 && ++hits > 8)  // it takes two seconds
      r.mem.put<std::int32_t>(o + offsets::npc::cur_hp, 0), r.host(h::exp, 170);
  };
  auto end = r.finish();
  INFO(end.dump());
  CHECK(hits > 0);
  CHECK(end["state"] == "done");
  CHECK(end["result"]["killed"] == 1);
  auto sent = r.exec.count("select");
  for (int i = 0; i < 20; ++i) r.tick();
  CHECK(r.exec.count("select") == sent);  // the farm stopped with the job
  CHECK(r.start("kill", {{"monster", "nada disso"}})["type"] == "error");
}

TEST_CASE("jobs: a Task is suggested, accepted at its giver and handed in") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  auto giver = spawnOf(kGiver), taker = spawnOf(kTaker);
  r.npc(0x80100002, kGiver, giver);
  r.npc(0x80100003, kTaker, taker);
  r.place({giver.x + 1, giver.y, giver.z});
  r.tick();  // the Client's templates are read
  auto why = r.ask({{"type", "quest.why"}, {"task", kTask}});
  INFO(why.dump());
  CHECK(why["state"] == "available");
  auto plan = r.ask({{"type", "quest.suggest"}, {"minutes", 120}, {"range", 5000}});
  INFO(plan.dump());
  REQUIRE(plan["order"].size() == 1);
  CHECK(plan["order"][0]["task"] == kTask);
  CHECK(plan["order"][0]["exp"] == 900);
  CHECK(plan["order"][0]["stops"].size() == 3);
  CHECK(plan["order"][0]["stops"][1]["kills"] == 3);
  CHECK(plan["assumptions"].contains("seconds_per_kill"));
  r.host(h::level, 5);
  auto low = r.ask({{"type", "quest.why"}, {"task", kTask}});
  CHECK(low["state"] == "blocked");
  CHECK(low["reasons"][0]["reason"] == "level");
  r.host(h::level, 14);

  r.game = [&] {
    if (r.sent("accept 407")) r.active(kTask, 0);
  };
  auto reply = r.start("accept", {{"task", kTask}});
  INFO(reply.dump());
  auto end = r.finish();
  INFO(end.dump());
  CHECK(end["state"] == "done");
  CHECK(r.ask({{"type", "quest.why"}, {"task", kTask}})["state"] == "active");

  r.active(kTask, 3);
  r.place({taker.x + 1, taker.y, taker.z});
  r.game = [&] {
    if (r.exec.count("return 407")) r.active(0, 0), r.finished(kTask), r.host(h::exp, 1000);
  };
  r.start("deliver", {{"task", kTask}});
  end = r.finish();
  INFO(end.dump());
  CHECK(end["state"] == "done");
  CHECK(end["result"]["exp_gained"] == 900);
  CHECK(r.ask({{"type", "quest.why"}, {"task", kTask}})["reasons"][0]["reason"] == "finished");
}

TEST_CASE("jobs: a teleport shows its fee and goes only when asked") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  r.npc(0x80100004, 2171, {478.76F, 258.91F, 3248.16F});  // Teleportadora Elly
  auto list = r.ask({{"type", "teleport.list"}});
  CHECK(list["type"] == "teleport.list");
  auto dry = r.start("teleport", {{"to", "cidade das feras"}, {"dry_run", true}});
  INFO(dry.dump());
  REQUIRE(dry["type"] == "dry_run");
  CHECK(r.exec.log.empty());
  int fee = dry["what"]["fee"].get<int>();
  auto to = dry["what"]["route"]["hops"].back()["to"];
  platform::Vec3 land{(to[0].get<float>() - 400) * 10, 220, (to[1].get<float>() - 550) * 10};
  bool jumped = false;
  r.game = [&] {
    if (jumped || !r.exec.count("transmit")) return;
    jumped = true;
    r.at = land;
    r.goal.reset();
    r.client->setPosition(land.x, land.y, land.z);
    r.host(h::money, 5000 - fee);
  };
  auto going = r.start("teleport", {{"to", 3501}});
  INFO(going.dump());
  auto end = r.finish(120);
  INFO(end.dump());
  CHECK(jumped);
  CHECK(end["state"] == "done");
  CHECK(end["result"]["gold_spent"] == fee);
}

TEST_CASE("jobs: a pet egg is hatched at the nearest pet NPC, and only when the Client would") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  namespace pe = offsets::pet_egg;
  constexpr std::uint32_t kKeeper = 9762, kEgg = 59027, kCorral = kPacks + 0x9000, kRecord = kCorral + 0x100;
  constexpr std::uint32_t kPet = kCorral + 0x800;
  auto at = spawnOf(kKeeper);
  r.npc(0x80100007, kKeeper, at);
  r.place({at.x + 1, at.y, at.z});
  r.mem.put<std::uint32_t>(WorldFixture::kHost + h::pet_corral, kCorral);
  r.mem.put<std::uint32_t>(kCorral, offsets::pet_corral::vtable);
  r.mem.put<std::int32_t>(kCorral + offsets::pet_corral::capacity, 1);
  r.mem.put<std::uint32_t>(kCorral + offsets::pet_corral::slots, 0);
  CHECK(r.start("hatch", json::object())["type"] == "error");  // no egg
  r.item(0, 2, kEgg, 1);
  auto o = kPacks + 0x200 + 2 * 0x100;
  r.mem.put<std::uint32_t>(o, pe::vtable);
  r.mem.put<std::int32_t>(o + pe::level, 20);
  r.mem.put<std::uint32_t>(o + pe::class_mask, 0x3ffff);
  r.mem.put<std::int16_t>(o + pe::pet_level, 1);
  r.mem.put<std::uint32_t>(o + pe::record, kRecord);
  r.mem.put<std::uint32_t>(kRecord + offsets::pet_egg_record::species, 66212);
  r.mem.put<std::int32_t>(kRecord + offsets::pet_egg_record::hatch_cost, 0);
  auto dry = r.start("hatch", {{"dry_run", true}});
  INFO(dry.dump());
  CHECK(dry["what"]["missing"] == json{"level"});
  CHECK(dry["what"]["cost"] == 0);
  CHECK(dry["what"]["npc"]["npc"] == kKeeper);
  CHECK(r.start("hatch", json::object())["type"] == "error");
  r.host(h::level, 20);
  r.mem.put<std::uint32_t>(kCorral + offsets::pet_corral::slots, kPet);
  CHECK(r.start("hatch", {{"dry_run", true}})["what"]["missing"] == json{"corral"});
  r.mem.put<std::uint32_t>(kCorral + offsets::pet_corral::slots, 0);
  CHECK_FALSE(r.start("hatch", {{"slot", 2}, {"dry_run", true}})["what"].contains("missing"));
  CHECK(r.exec.log.empty());

  r.game = [&] {
    if (r.exec.count("hatch ")) r.item(0, 2, kEgg, 0), r.mem.put<std::uint32_t>(kCorral + offsets::pet_corral::slots, kPet);
  };
  r.start("hatch", json::object());
  auto end = r.finish();
  INFO(end.dump());
  CHECK(end["state"] == "done");
  CHECK(end["result"]["corral_slot"] == 0);
  CHECK(end["result"]["gold_spent"] == 0);
  CHECK(r.exec.count("hello") == 1);
  CHECK(r.exec.count("hatch 2 59027") == 1);
}

TEST_CASE("jobs: skills are learned at the trainer of the class and read back") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  constexpr std::uint32_t kTrainer = 2182, kId = 0x80100005;
  auto at = spawnOf(kTrainer);
  r.npc(kId, kTrainer, at);
  r.place({at.x + 5, at.y, at.z});
  r.host(h::level, 18), r.host(h::spirit, 3500), r.host(h::cultivation, 1);
  r.skills({{125, 3}, {127, 3}});
  auto list = r.ask({{"type", "skill.list"}});
  INFO(list.dump());
  CHECK(list["learned"].size() == 2);
  auto dry = r.start("learn", {{"skill", "flecha de pena"}, {"dry_run", true}});
  INFO(dry.dump());
  CHECK(dry["what"]["spirit"] == 2800);
  CHECK(dry["what"]["gold"] == 280);
  CHECK(dry["what"]["trainer"]["npc"] == kTrainer);
  CHECK(r.start("learn", {{"skill", 126}})["type"] == "error");
  CHECK(r.start("learn", {{"skill", 1}})["type"] == "error");  // another class
  CHECK(r.exec.log.empty());

  r.game = [&] {
    if (r.exec.count("learn 125")) r.skills({{125, 4}, {127, 3}}), r.host(h::spirit, 700), r.host(h::money, 4720);
  };
  r.start("learn", {{"skill", 125}});
  auto end = r.finish();
  INFO(end.dump());
  CHECK(end["state"] == "done");
  CHECK(end["result"]["learned"][0]["level"] == 4);
  CHECK(end["result"]["gold_spent"] == 280);
  CHECK(r.exec.count("hello " + std::to_string(kId)) == 1);
  CHECK(r.exec.count("learn") == 1);
}

TEST_CASE("jobs: learn --all goes on after a refusal, and ends when nothing is left to pay") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  constexpr std::uint32_t kTrainer = 2182;
  auto at = spawnOf(kTrainer);
  r.npc(0x80100005, kTrainer, at);
  r.place({at.x + 1, at.y, at.z});
  r.host(h::level, 18), r.host(h::spirit, 6200), r.host(h::cultivation, 1);
  r.skills({{113, 3}, {125, 3}, {127, 2}, {190, 1}});
  auto dry = r.start("learn", {{"all", true}, {"dry_run", true}});
  INFO(dry.dump());
  CHECK(dry["what"]["lessons"].size() >= 2);
  CHECK(dry["what"]["spirit"].get<int>() <= 6200);
  r.game = [&] {  // Tornado is refused, the arrow is taught
    if (r.exec.count("learn 125")) r.skills({{113, 3}, {125, 4}, {127, 2}, {190, 1}}), r.host(h::spirit, 0);
  };
  r.start("learn", {{"all", true}});
  auto end = r.finish(300);
  INFO(end.dump());
  CHECK(end["state"] == "done");
  CHECK(end["result"]["refused"].front() == 127);
  CHECK(end["result"]["learned"][0]["skill"] == 125);
  CHECK(r.start("learn", {{"all", true}})["type"] == "error");

  r.host(h::spirit, 6200);
  r.start("learn", {{"all", true}});
  r.tick();
  CHECK(r.ask({{"type", "job.stop"}})["type"] == "ok");
  CHECK(r.job()["state"] == "cancelled");
}

TEST_CASE("jobs: nothing starts or answers without a character") {
  if (!installed()) SKIP("Client install not present");
  auto& r = rig();
  r.mem.put<std::uint32_t>(offsets::globals::game, 0);
  CHECK(r.start("points", {{"int", 1}})["type"] == "error");
  CHECK(r.start("go", {{"x", 0}, {"z", 0}})["type"] == "error");
  CHECK(r.ask({{"type", "char.state"}})["type"] == "error");
  CHECK(r.exec.log.empty());
}
