#include "apps/daemon/level_kit.h"

#include "apps/daemon/hazard_store.h"
#include "apps/daemon/world_surface.h"
#include "features/flight_shape.h"
#include "features/hunting_grounds.h"
#include "features/wear.h"
#include "game/weapons.h"
#include "platform/desktop.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>

namespace tcg::daemon {

using nlohmann::json;
namespace ev = tcg::events;

namespace {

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

features::FarmConfig farmSetup(const config::AccountConfig& acc, const game::MobData& mobData,
                               std::shared_ptr<game::MoveMap> moveMap) {
  auto farmConfig = acc.farm;
  farmConfig.reachable = [moves = std::move(moveMap)](float ax, float az, float bx, float bz) {
    return moves->connected(ax, az, bx, bz).value_or(!moves->covers(ax, az));
  };
  features::GroundFilter gf;  // candidates around the configured ground (one island)
  gf.xMin = acc.farm.x - farmConfig.groundMaxDistM - 200;
  gf.xMax = acc.farm.x + farmConfig.groundMaxDistM + 200;
  gf.zMin = acc.farm.z - farmConfig.groundMaxDistM - 200;
  gf.zMax = acc.farm.z + farmConfig.groundMaxDistM + 200;
  for (const auto& g : features::buildHuntingGrounds(mobData, gf))
    if (!g.aggressive && !g.elite && !g.single)
      farmConfig.grounds.push_back({g.x, g.z, g.radius, g.level, static_cast<int>(g.points.size()), g.name});
  farmConfig.weapons = game::loadDaggers(acc.original);
  farmConfig.arcaneArmor = game::loadArcaneArmor(acc.original);
  farmConfig.classId = -1;  // from the learned skills (prepare), before any rotation or points
  farmConfig.skillTable = game::loadSkillTable(acc.skillTable);
  return farmConfig;
}

}  // namespace

LevelKit::LevelKit(const Services& s, Flight flight)
    : s_(s), rider_(s.acc.mount, s.exec, s.bus, s.clock), walks_(s.acc), trapsPath_(s.acc.runDir / "traps.json") {
  const auto& acc = s.acc;
  features::NavConfig navConfig;
  navConfig.allowFly = true;  // long trips without a good teleport route take off (re/notes/flight.md)
  if (flight.minM > 0) {
    navConfig.flyMinWalkM = flight.minM;
    navConfig.flight.altitudeM = flight.altitudeM;
  }
  try {
    teleports_ = game::loadTeleportNetwork(acc.skillTable.parent_path() / "teleporters.json",
                                           acc.original / "maps" / "world" / "world_targets.txt");
    if (!teleports_.empty()) navConfig.teleport.network = &teleports_;
  } catch (const std::exception& e) {
    std::cerr << "warning: no teleports: " << e.what() << "\n";
  }
  trip_ = navConfig.teleport;
  auto mobData = game::loadMobData(acc.original);
  moves_ = std::make_shared<game::MoveMap>(acc.original / "maps" / "world" / "movemap");
  moves_->loadAll();
  terrain_ = std::make_shared<game::Terrain>(acc.original / "maps" / "world");
  features::FlightShape shape{[terrain = terrain_](float x, float z) {
                                auto h = terrain->height(x, z);
                                return h ? std::optional(std::max(*h, kWaterLevel)) : std::nullopt;
                              },
                              loadObstacles(acc, s.bus), navConfig.flight.altitudeM};
  if (shape.obstacles)
    navConfig.shapeFlight = [shape](features::FlightPlan& plan, const platform::Vec3& from) { shapeFlight(shape, plan, from); };
  navConfig.launchSpot = [shape](const platform::Vec3& from, const platform::Vec3& goal, bool swimming) {
    return launchSpot(shape, from, goal, swimming);
  };
  navConfig.rider = &rider_;
  navConfig.groundGoal = [terrain = terrain_](const platform::Vec3& goal) {
    constexpr float kDeckM = 12;  // higher over the terrain: a deck or a roof, not reached by ground
    auto h = terrain->height(goal.x, goal.z);
    return h && goal.y - *h < kDeckM;
  };
  TripPlanner::Solid solid;
  if (shape.obstacles)
    solid = [tops = shape.obstacles](float x, float z, float ground) {
      constexpr float kStepM = 1.5F;  // lower than this it is a kerb or a floor
      auto top = tops(x, z);
      return top && *top > ground + kStepM;
    };
  planner_ = std::make_shared<TripPlanner>(acc.original / "maps" / "world", moves_, TripLimits{}, solid);
  navConfig.plan = [p = planner_](float ax, float az, float bx, float bz, const std::vector<game::Hazard>& avoid) {
    return p->plan({ax, az, bx, bz, avoid});
  };
  questData_.crossable = [p = planner_](const auto& a, const auto& b) { return p->crossable(a, b); };
  questData_.deciding = [p = planner_] { return p->deciding(); };
  loadQuestData(mobData);
  for (const auto& t : mobData.monsters) monsterInfo_.emplace(t.tid, t);

  nav_ = std::make_unique<features::Navigator>(navConfig, s.exec, s.bus, s.clock);
  farm_ = std::make_unique<features::FarmEngine>(farmSetup(acc, mobData, moves_), monsterInfo_, *nav_, s.exec, s.bus, s.clock);
  walks_.load(*nav_);
  if (std::ifstream in(trapsPath_); in) {
    auto j = json::parse(in, nullptr, false);
    if (j.is_array())
      for (const auto& t : j)
        if (t.is_array() && t.size() == 3) farm_->addTrap({t[0].get<float>(), t[1].get<float>(), t[2].get<float>()});
  }
  trapCount_ = farm_->traps().size();
  s.bus.addHook([](std::string_view name, const json& f) {
    if (name == ev::FarmStopped::kName && f.value("reason", "").rfind("died_", 0) == 0)
      platform::notify("tcg: Auto Farm stopped", f.value("reason", ""));
  });
}

// Spawns, ranks and reachability for the quest engines.
void LevelKit::loadQuestData(const game::MobData& mobData) {
  // Same island on the movemap. Outside the movemap regions (about 1/3 of the world has one)
  // nothing is known yet: let walking decide (docs/design/phase-0.5-navigation.md).
  questData_.reachable = [moves = moves_](const features::QuestPoint& a, const features::QuestPoint& b) {
    // Off the walkable ground of a known region: only a planned trip gets out (crossable).
    return moves->connected(a.x, a.z, b.x, b.z).value_or(!moves->covers(a.x, a.z));
  };
  questData_.standable = [moves = moves_](const features::QuestPoint& from,
                                          const features::QuestPoint& p) -> std::optional<features::QuestPoint> {
    auto at = moves->standable(from.x, from.z, p.x, p.z);
    if (!at) return std::nullopt;
    return features::QuestPoint{at->first, p.y, at->second};
  };
  for (const auto& sp : mobData.spawns) {
    if (sp.map != "world") continue;
    questData_.npcSpawns[sp.tid].push_back({sp.x, sp.y, sp.z});  // NPCs and monsters share coord_data
    questData_.mobSpawns[sp.tid].push_back({sp.x, sp.y, sp.z});
  }
  questData_.monsterRank = game::rankMonsters(mobData.monsters);
  for (auto& t : mobData.monsters) questData_.monsterLevel[t.tid] = t.level;
}

std::optional<game::TeleportLimits> LevelKit::teleportLimits(const World& w) const {
  const auto* host = w.host();
  if (!host || !w.character) return std::nullopt;
  auto reader = w.reader();
  auto wps = reader.waypoints(*host);
  auto money = reader.money(*host);
  if (!wps || !money) return std::nullopt;
  game::TeleportLimits l;
  l.activated = std::move(*wps);
  l.money = *money;
  l.level = w.character->level;
  return l;
}

std::optional<game::TeleportRoute> LevelKit::teleportRoute(const features::QuestPoint& a, const features::QuestPoint& b,
                                                           const game::TeleportLimits& limits) const {
  return features::worthTeleport(trip_, limits, {a.x, a.y, a.z}, {b.x, b.y, b.z});
}

void LevelKit::seeAttackers(const World& w) {
  if (--attackersIn_ > 0 || !w.character) return;
  attackersIn_ = 5;
  attackers_ = json::array();
  const auto& h = *w.host();
  if (auto ms = w.reader().monsters(h))
    for (const auto& m : *ms)
      if (m.target == w.character->id && (m.maxHp == 0 || m.hp > 0))
        attackers_.push_back(
            {{"id", m.id}, {"tid", m.tid}, {"distance_m", std::round(game::distance2d(m.position, h.position))}});
}

void LevelKit::seeMount(const World& w) {
  seeAttackers(w);
  const auto& c = rider_.config();
  if (!c.ride && !c.feed) return;
  const auto& h = *w.host();
  auto reader = w.reader();
  features::RiderView v{reader.mount(h), std::nullopt, false, reader.flySpeed(h).value_or(0)};
  if (c.feed && v.mount && (v.mount->hunger != 0 || rider_.feeding())) v.items = reader.items(h);
  if (c.ride && nav_->active() && w.character)
    if (auto ms = reader.monsters(h))
      v.attacked = std::any_of(ms->begin(), ms->end(), [me = w.character->id](const auto& m) { return m.target == me; });
  rider_.see(std::move(v));
}

void LevelKit::serveMount(const TickState& t) {
  if (!t.ready || t.challengeActive) return;
  using Phase = features::FarmEngine::Phase;
  rider_.tick(farm_->phase() == Phase::Fighting || farm_->phase() == Phase::Resting);
}

void LevelKit::prepare(const World& w) {
  const auto* host = w.host();
  if (!host) return;
  seeMount(w);
  // Teleports: the Navigator plans with the live waypoints, money and level, and needs the
  // teleporter's NPC id when it stands there.
  if (nav_->wantsTeleportContext()) {
    auto reader = w.reader();
    features::TeleportContext ctx;
    if (auto limits = teleportLimits(w)) {
      ctx.valid = true;
      ctx.limits = std::move(*limits);
      if (nav_->wantsNpcs())
        if (auto npcs = reader.serviceNpcs(*host)) ctx.npcs = std::move(*npcs);
    }
    nav_->setTeleportContext(std::move(ctx));
  }
  if (classId_ < 0)
    if (auto sk = w.reader().skills(*host)) {
      std::vector<int> ids;
      for (const auto& s : *sk) ids.push_back(s.id);
      classId_ = game::classOf(ids, farm_->skillTable());
      if (classId_ >= 0) farm_->setClassId(classId_);
    }
}

void LevelKit::follow(std::optional<features::HuntRequest>& current, const std::optional<features::HuntRequest>& wanted,
                      const std::string& who) {
  if (wanted && (!current || !(*current == *wanted))) {
    farm_->stop(who + "_target");  // ground and targets are set while stopped
    farm_->setTargets(wanted->tids);
    farm_->setGround(wanted->x, wanted->z);
    std::vector<features::Patrol::Stop> stops;
    for (const auto& p : wanted->stops) stops.push_back({p.x, p.z});
    farm_->setPatrol(stops, wanted->rangeM);
    farm_->setShared(wanted->shared, wanted->points);
    current = wanted;
  } else if (!wanted && current) {
    dropHunt(current, who + "_objective_done");
  }
}

void LevelKit::dropHunt(std::optional<features::HuntRequest>& current, const std::string& reason) {
  farm_->stop(reason);
  farm_->setTargets({});
  farm_->setPatrol({});
  farm_->setShared(false);
  current.reset();
}

void LevelKit::runFarm(const World& w, const TickState& t, bool wanted) {
  if (farm_->traps().size() != trapCount_) {
    trapCount_ = farm_->traps().size();
    json j = json::array();
    for (const auto& tr : farm_->traps()) j.push_back({tr.x, tr.y, tr.z});
    std::ofstream(trapsPath_) << j.dump();
  }
  if (wanted && t.ready && farm_->phase() == features::FarmEngine::Phase::Stopped)
    farm_->start(w.character ? w.character->level : 0);
  farm_->setPaused(!t.ready || t.challengeActive);
  const auto* host = w.host();
  if (farm_->phase() != features::FarmEngine::Phase::Stopped && host) {
    auto reader = w.reader();
    const auto& h = *host;
    features::FarmView lv{w.view.host,      w.view.action,   w.character,           w.vitals,          reader.monsters(h),
                          reader.skills(h), reader.items(h), reader.groundItems(h), reader.players(h), reader.motion(h)};
    if (amuletTicks_-- <= 0) {
      amuletTicks_ = 50;
      auto worn = reader.equipment(h);
      hpAmulet_ = worn && std::any_of(worn->begin(), worn->end(), [](const auto& i) { return i.slot == game::kHpAmuletSlot; });
      if (auto spare = worn && !worn->empty() && lv.items ? features::spareAmulet(*worn, *lv.items) : std::nullopt;
          spare && s_.exec.useItem(spare->bagSlot))
        s_.bus.emit(ev::FarmAmuletWorn{spare->place, static_cast<int>(spare->tid)});
      mates_.clear();
      if (auto party = reader.party(h))
        for (const auto& m : party->members)
          if (!w.character || m.id != w.character->id) mates_.push_back(m.id);
    }
    lv.hpAmulet = hpAmulet_;
    lv.mates = mates_;
    lv.effects = reader.effects(h);
    farm_->tick(lv);
  }
}

void LevelKit::serveNav(const World& w, bool advisorAllowed) {
  const auto* host = w.host();
  if (!host) return;
  bool advisor = advisorAllowed && s_.ai.available("navigator-advisor");
  nav_->setAdvisor(advisor);
  if (nav_->takeAdviceRequest() && advisor)
    s_.ai.send("navigator-advisor",
               json{{"type", "nav.advise"},
                    {"id", ++adviceId_},
                    {"situation", navSituationJson(nav_->situation({host->position, w.reader().motion(*host)}), moves_.get(),
                                                   terrain_.get(), kWaterLevel)}});
  walks_.sync(*nav_, s_.clock.monoMs());
}

void LevelKit::applyAdvice(const json& req, const World& w) {
  if (req.value("id", 0) != adviceId_ || !w.view.host) return;
  features::NavAdvice a{req.value("action", ""), req.value("x", 0.0F), req.value("z", 0.0F), req.value("r", 0.0F),
                        req.value("ms", std::int64_t{0})};
  std::optional<game::Motion> motion;
  if (w.memory && w.memory->ok()) motion = w.reader().motion(*w.view.host);
  std::string why;
  nav_->applyAdvice(a, {w.view.host->position, motion}, why);
}

void LevelKit::describe(json& j) const {
  j["farm"] = farm_->status();
  j["nav"] = navStatus(*nav_);
  j["attackers"] = attackers_;
}

}  // namespace tcg::daemon
