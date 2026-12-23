#include "config/config.h"

#include "game/catalog.h"

#include <toml.hpp>

#include <algorithm>
#include <cstdlib>
#include <set>
#include <stdexcept>

namespace tcg::config {

namespace fs = std::filesystem;

namespace {

[[noreturn]] void bad(const std::string& where, const std::string& what) { throw std::runtime_error(where + ": " + what); }

void onlyKeys(const toml::table& t, const std::string& where, const std::set<std::string>& allowed) {
  for (auto& [k, v] : t)
    if (!allowed.count(std::string(k.str()))) bad(where, "unknown key '" + std::string(k.str()) + "'");
}

const toml::table& section(const toml::table& doc, const std::string& name, bool required) {
  static const toml::table empty;
  auto* t = doc[name].as_table();
  if (!t) {
    if (required) bad(name, "missing section");
    return empty;
  }
  return *t;
}

template <class T>
T need(const toml::table& t, const std::string& where, const std::string& key) {
  auto v = t[key].value<T>();
  if (!v) bad(where, "missing or wrong type for '" + key + "'");
  return *v;
}

template <class T>
T opt(const toml::table& t, const std::string& where, const std::string& key, T def) {
  if (!t.contains(key)) return def;
  auto v = t[key].value<T>();
  if (!v) bad(where, "wrong type for '" + key + "'");
  return *v;
}

fs::path resolve(const std::string& p, const fs::path& root) {
  if (p.rfind("~/", 0) == 0) {
    const char* home = std::getenv("HOME");
    return fs::path(home ? home : "") / p.substr(2);
  }
  fs::path path(p);
  return path.is_absolute() ? path : root / path;
}

// ---------------------------------------------------------------- one function per section

void readAccount(const toml::table& doc, AccountConfig& c) {
  auto& a = section(doc, "account", true);
  onlyKeys(a, "account", {"id", "role", "area", "keyring_app", "mode"});
  c.id = static_cast<int>(need<std::int64_t>(a, "account", "id"));
  if (c.id < 1 || c.id > 99) bad("account", "id must be 1..99");
  c.role = need<std::string>(a, "account", "role");
  c.area = opt<std::string>(a, "account", "area", c.area);
  c.keyringApp = opt<std::string>(a, "account", "keyring_app", c.keyringApp);
  auto mode = opt<std::string>(a, "account", "mode", "gather");
  if (mode == "gather")
    c.mode = AccountConfig::Mode::Gather;
  else if (mode == "farm")
    c.mode = AccountConfig::Mode::Farm;
  else if (mode == "tk")
    c.mode = AccountConfig::Mode::Tk;
  else
    bad("account", "mode must be \"gather\", \"farm\" or \"tk\"");
}

void readClient(const toml::table& doc, const fs::path& root, AccountConfig& c) {
  auto& cl = section(doc, "client", true);
  onlyKeys(cl, "client",
           {"original", "copy", "wineprefix", "window_class", "choose_click", "executor", "payload_port", "no_tree_collision"});
  c.original = resolve(need<std::string>(cl, "client", "original"), root);
  c.copy = resolve(opt<std::string>(cl, "client", "copy", "build/clients/account-" + std::to_string(c.id)), root);
  c.wineprefix = resolve(opt<std::string>(cl, "client", "wineprefix", "~/.local/share/wineprefixes/theclassicpw"), root);
  c.windowClass = opt<std::string>(cl, "client", "window_class", c.windowClass);
  if (auto* click = cl["choose_click"].as_array()) {
    if (click->size() != 2 || !(*click)[0].is_integer() || !(*click)[1].is_integer())
      bad("client", "choose_click must be [x, y]");
    c.chooseX = static_cast<int>((*click)[0].value_or<std::int64_t>(0));
    c.chooseY = static_cast<int>((*click)[1].value_or<std::int64_t>(0));
  }
  auto executor = opt<std::string>(cl, "client", "executor", "bridge");
  if (executor == "bridge")
    c.executor = AccountConfig::Executor::Bridge;
  else if (executor == "payload")
    c.executor = AccountConfig::Executor::Payload;
  else
    bad("client", "executor must be \"bridge\" or \"payload\"");
  c.noTreeCollision = opt<bool>(cl, "client", "no_tree_collision", false);
  auto port = opt<std::int64_t>(cl, "client", "payload_port", 47100 + c.id);
  if (port < 1024 || port > 65535) bad("client", "payload_port must be 1024..65535");
  c.payloadPort = static_cast<std::uint16_t>(port);
  if (fs::weakly_canonical(c.copy) == fs::weakly_canonical(c.original)) bad("client", "copy must differ from original");
}

void readFarm(const toml::table& doc, const fs::path& root, AccountConfig& c) {
  auto& lv = section(doc, "farm", c.mode != AccountConfig::Mode::Gather);
  onlyKeys(lv, "farm",
           {"ground",          "radius_m",      "skills",      "hp_potions", "potion_hp_pct",  "rest_hp_pct",     "rest_mp_pct",
            "max_level_above", "auto_rotation", "auto_points", "loot",       "exclude_skills", "combo",           "buffs",
            "buff_every_s",    "mp_potion_pct", "flee_hp_pct", "guards",     "guard_hp_pct",   "guard_attackers", "fast"});
  c.skillTable = root / "re" / "data" / "skills.jsonl";
  c.farm.autoRotation = opt<bool>(lv, "farm", "auto_rotation", c.farm.autoRotation);
  if (opt<bool>(lv, "farm", "fast", false)) {  // the shortest pauses; the cast time of each skill still holds
    c.farm.skillGapMs = 250;
    c.farm.attackReissueMs = 600;
    c.farm.selectTimeoutMs = 500;
    c.farm.selectAttempts = 9;  // the same 4.5 s before a target counts as refused
    c.farm.pickupReissueMs = 800;
    c.farm.patrolWaitMs = 300;
    c.tickMs = 10;
  }
  c.farm.autoPoints = opt<bool>(lv, "farm", "auto_points", c.farm.autoPoints);
  c.farm.buffEveryMs = opt<std::int64_t>(lv, "farm", "buff_every_s", c.farm.buffEveryMs / 1000) * 1000;
  if (c.farm.buffEveryMs < 0) bad("farm", "buff_every_s must be >= 0");
  if (auto* g = lv["ground"].as_array()) {
    if (g->size() != 2 || !(*g)[0].is_number() || !(*g)[1].is_number()) bad("farm", "ground must be [x, z]");
    c.farm.x = (*g)[0].value<double>().value_or(0);
    c.farm.z = (*g)[1].value<double>().value_or(0);
  } else if (c.mode == AccountConfig::Mode::Farm) {
    bad("farm", "ground = [x, z] is required when mode = \"level\"");
  }
  c.farm.radiusM = opt<double>(lv, "farm", "radius_m", c.farm.radiusM);
  if (c.farm.radiusM < 5 || c.farm.radiusM > 200) bad("farm", "radius_m must be 5..200");
  auto ints = [&](const char* key, auto& out) {
    auto* arr = lv[key].as_array();
    if (!arr) return;
    out.clear();
    for (auto& e : *arr) {
      auto n = e.value<std::int64_t>();
      if (!n || *n <= 0) bad("farm", std::string(key) + " must list positive ids");
      out.push_back(static_cast<std::remove_reference_t<decltype(out)>::value_type>(*n));
    }
  };
  ints("skills", c.farm.skills);
  ints("loot", c.farm.lootTids);  // item tids picked up after our kills; default: every potion
  ints("hp_potions", c.farm.hpPotions);
  ints("exclude_skills", c.farm.excludeSkills);
  ints("buffs", c.farm.buffs);
  ints("combo", c.farm.combo);
  ints("guards", c.farm.guards);
  auto pct = [&](const char* key, double& v) {
    v = opt<double>(lv, "farm", key, v);
    if (v < 0 || v > 100) bad("farm", std::string(key) + " must be 0..100");
  };
  pct("potion_hp_pct", c.farm.potionHpPct);
  pct("mp_potion_pct", c.farm.mpPotionPct);
  pct("flee_hp_pct", c.farm.fleeHpPct);
  pct("guard_hp_pct", c.farm.guardHpPct);
  c.farm.guardAttackers = static_cast<int>(opt<std::int64_t>(lv, "farm", "guard_attackers", c.farm.guardAttackers));
  if (c.farm.guardAttackers < 1 || c.farm.guardAttackers > 20) bad("farm", "guard_attackers must be 1..20");
  pct("rest_hp_pct", c.farm.restHpPct);
  pct("rest_mp_pct", c.farm.restMpPct);
  c.farm.maxLevelAbove = static_cast<int>(opt<std::int64_t>(lv, "farm", "max_level_above", c.farm.maxLevelAbove));
  if (c.farm.maxLevelAbove < 0 || c.farm.maxLevelAbove > 10) bad("farm", "max_level_above must be 0..10");
}

// Which Mines the Route gathers: categories, their weights, or exact types.
void readRouteMines(const toml::table& r, AccountConfig& c) {
  auto* cats = r["categories"].as_array();
  if (!cats || cats->empty()) bad("route", "categories must list at least one Mine Category");
  for (auto& n : *cats) {
    auto s = n.value<std::string>();
    auto cat = s ? game::parseCategory(*s) : std::nullopt;
    if (!cat) bad("route", "unknown Mine Category '" + s.value_or("?") + "'");
    c.route.categories.insert(*cat);
  }
  if (auto* w = r["weights"].as_table()) {
    for (auto& [k, v] : *w) {
      auto cat = game::parseCategory(k.str());
      if (!cat) bad("route", "weights: unknown Mine Category '" + std::string(k.str()) + "'");
      auto d = v.value<double>();
      if (!d || *d < 0) bad("route", "weights must be numbers >= 0");
      c.route.weights[*cat] = *d;
    }
  }
  if (auto* ms = r["mines"].as_array())
    for (auto& e : *ms) {
      auto n = e.value<std::int64_t>();
      if (!n || !game::findMine(static_cast<std::uint32_t>(*n))) bad("route", "mines: unknown Mine type");
      c.route.mineTids.insert(static_cast<std::uint32_t>(*n));
    }
}

// The Route Area and waypoints, and what is drawn on the Route UI (trails, avoid zones).
void readRouteShapes(const toml::table& r, AccountConfig& c) {
  auto points = [&](const char* key, std::size_t minimum, const char* what) {
    std::vector<std::pair<double, double>> out;
    auto* arr = r[key].as_array();
    if (!arr) return out;
    for (auto& n : *arr) {
      auto* p = n.as_array();
      if (!p || p->size() != 2) bad("route", std::string("each ") + what + " is [x, z]");
      auto x = (*p)[0].value<double>(), z = (*p)[1].value<double>();
      if (!x || !z) bad("route", std::string(what) + " coordinates must be numbers");
      out.emplace_back(*x, *z);
    }
    if (out.size() < minimum) bad("route", std::string(key) + " needs at least " + std::to_string(minimum) + " points");
    return out;
  };
  for (auto [x, z] : points("area", 3, "area vertex")) c.route.area.push_back({x, z});
  for (auto [x, z] : points("waypoints", 2, "waypoint"))
    c.route.waypoints.push_back({static_cast<float>(x), 0.0f, static_cast<float>(z)});
  if (c.route.area.empty() && c.route.waypoints.empty()) bad("route", "needs an area (Route Area) or waypoints");
  // Drawn on the Route UI (scripts/route-ui): lines of [x, z] points.
  auto lines = [&](const char* key, std::size_t minimum, bool withAlt) {
    std::vector<std::vector<features::AirPoint>> out;
    auto* arr = r[key].as_array();
    if (!arr) return out;
    for (auto& line : *arr) {
      auto* pts = line.as_array();
      if (!pts || pts->size() < minimum)
        bad("route", std::string(key) + ": each one is a list of at least " + std::to_string(minimum) + " [x, z] points");
      auto& o = out.emplace_back();
      for (auto& n : *pts) {
        auto* p = n.as_array();
        bool ok = p && (p->size() == 2 || (withAlt && p->size() == 3));
        auto x = ok ? (*p)[0].value<double>() : std::nullopt;
        auto z = ok ? (*p)[1].value<double>() : std::nullopt;
        auto alt = ok && p->size() == 3 ? (*p)[2].value<double>() : std::optional<double>(0);
        if (!x || !z || !alt || *alt < 0 || *alt > 300)
          bad("route",
              std::string(key) + (withAlt ? ": each point is [x, z] or [x, z, height 0..300]" : ": each point is [x, z]"));
        o.push_back({*x, *z, *alt});
      }
    }
    return out;
  };
  c.route.air.trails = lines("trails", 2, true);
  for (auto& zone : lines("avoid", 3, false)) {
    auto& o = c.route.air.avoid.emplace_back();
    for (auto& p : zone) o.push_back({p.x, p.z});
  }
  // Circles whose Mines are never gathered: [x, z, radius].
  if (auto* arr = r["dangers"].as_array())
    for (auto& n : *arr) {
      auto* p = n.as_array();
      if (!p || p->size() != 3) bad("route", "each danger is [x, z, radius]");
      auto x = (*p)[0].value<double>(), z = (*p)[1].value<double>(), radius = (*p)[2].value<double>();
      if (!x || !z || !radius || *radius <= 0) bad("route", "danger values must be numbers, radius > 0");
      c.route.dangers.push_back({*x, *z, *radius});
    }
}

void readRoute(const toml::table& doc, AccountConfig& c) {
  auto& r = section(doc, "route", true);
  onlyKeys(r, "route",
           {"radius_m",      "categories",       "weights",        "mines",           "area",          "waypoints",
            "map_refresh_s", "fly_min_m",        "fly_altitude_m", "fly_clearance_m", "evade_hover_s", "evade_retries",
            "evade_hp",      "yield_to_players", "watch_monsters", "stay_airborne",   "trails",        "avoid",
            "dangers",       "route_memory",     "rush_min_m",     "flee_players"});
  c.route.flyMinM = opt<double>(r, "route", "fly_min_m", c.route.flyMinM);
  if (c.route.flyMinM != 0 && (c.route.flyMinM < 10 || c.route.flyMinM > 5000)) bad("route", "fly_min_m must be 0 or 10..5000");
  c.route.flyAltitudeM = opt<double>(r, "route", "fly_altitude_m", c.route.flyAltitudeM);
  if (c.route.flyAltitudeM < 10 || c.route.flyAltitudeM > 300) bad("route", "fly_altitude_m must be 10..300");
  c.route.evadeHoverMs = opt<std::int64_t>(r, "route", "evade_hover_s", c.route.evadeHoverMs / 1000) * 1000;
  if (c.route.evadeHoverMs < 0 || c.route.evadeHoverMs > 120'000) bad("route", "evade_hover_s must be 0..120");
  if (c.route.evadeHoverMs > 0 && c.route.flyMinM <= 0) bad("route", "evade_hover_s needs fly_min_m (flight)");
  c.route.stayAirborne = opt<bool>(r, "route", "stay_airborne", c.route.stayAirborne);
  c.route.flyClearanceM = opt<double>(r, "route", "fly_clearance_m", c.route.flyClearanceM);
  if (c.route.flyClearanceM != 0 && (c.route.flyClearanceM < 10 || c.route.flyClearanceM > 300))
    bad("route", "fly_clearance_m must be 0 (off) or 10..300");
  if (c.route.flyClearanceM > 0 && !c.route.stayAirborne) bad("route", "fly_clearance_m needs stay_airborne");
  c.route.evadeMax = static_cast<int>(opt<std::int64_t>(r, "route", "evade_retries", c.route.evadeMax));
  c.route.evadeHp = opt<double>(r, "route", "evade_hp", c.route.evadeHp);
  if (c.route.evadeHp < 0 || c.route.evadeHp > 0.9) bad("route", "evade_hp must be 0..0.9");
  if (c.route.evadeHp > 0 && c.route.evadeHoverMs <= 0) bad("route", "evade_hp needs evade_hover_s");
  if (c.route.evadeMax < 0 || c.route.evadeMax > 5) bad("route", "evade_retries must be 0..5");
  if (c.route.stayAirborne && c.route.flyMinM <= 0) bad("route", "stay_airborne needs fly_min_m (flight)");
  c.route.radiusM = opt<double>(r, "route", "radius_m", c.route.radiusM);
  if (c.route.radiusM < 3 || c.route.radiusM > 100) bad("route", "radius_m must be 3..100");
  c.route.mapRefreshMs = opt<std::int64_t>(r, "route", "map_refresh_s", c.route.mapRefreshMs / 1000) * 1000;
  if (c.route.mapRefreshMs < 5000 || c.route.mapRefreshMs > 600'000) bad("route", "map_refresh_s must be 5..600");
  c.route.yieldToPlayers = opt<bool>(r, "route", "yield_to_players", c.route.yieldToPlayers);
  c.route.watchMonsters = opt<bool>(r, "route", "watch_monsters", c.route.watchMonsters);
  if (c.route.watchMonsters && c.route.evadeHoverMs <= 0) bad("route", "watch_monsters needs evade_hover_s");
  c.route.fleePlayers = opt<bool>(r, "route", "flee_players", c.route.fleePlayers);
  if (c.route.fleePlayers && !c.route.watchMonsters) bad("route", "flee_players needs watch_monsters");
  c.route.rushMinM = opt<double>(r, "route", "rush_min_m", c.route.rushMinM);
  if (c.route.rushMinM != 0 && (c.route.rushMinM < 50 || c.route.rushMinM > 5000))
    bad("route", "rush_min_m must be 0 (off) or 50..5000");
  if (c.route.rushMinM > 0 && !c.route.stayAirborne) bad("route", "rush_min_m needs stay_airborne");
  c.route.useMemory = opt<bool>(r, "route", "route_memory", c.route.useMemory);
  if (c.route.useMemory && !r["area"]) bad("route", "route_memory needs an area (Mines of the map list)");
  readRouteMines(r, c);
  readRouteShapes(r, c);
}

void readSession(const toml::table& doc, AccountConfig& c) {
  auto& s = section(doc, "session", false);
  onlyKeys(s, "session", {"backoff_s", "login_timeout_s", "bridge_stale_s"});
  if (auto* b = s["backoff_s"].as_array()) {
    c.session.backoffS.clear();
    for (auto& n : *b) {
      auto v = n.value<std::int64_t>();
      if (!v || *v < 5) bad("session", "backoff_s entries must be integers >= 5");
      c.session.backoffS.push_back(static_cast<int>(*v));
    }
    if (c.session.backoffS.empty()) bad("session", "backoff_s must not be empty");
  }
  c.session.loginTimeoutMs = opt<std::int64_t>(s, "session", "login_timeout_s", c.session.loginTimeoutMs / 1000) * 1000;
  c.session.bridgeStaleMs = opt<std::int64_t>(s, "session", "bridge_stale_s", c.session.bridgeStaleMs / 1000) * 1000;
}

void readChallenge(const toml::table& doc, AccountConfig& c) {
  auto& ch = section(doc, "challenge", false);
  onlyKeys(ch, "challenge", {"max_attempts", "solve_timeout_s", "image_at"});
  c.challenge.maxAttempts = static_cast<int>(opt<std::int64_t>(ch, "challenge", "max_attempts", c.challenge.maxAttempts));
  c.challenge.solveTimeoutMs = opt<std::int64_t>(ch, "challenge", "solve_timeout_s", c.challenge.solveTimeoutMs / 1000) * 1000;
  if (auto* at = ch["image_at"].as_array()) {
    if (at->size() != 2 || !at->at(0).is_integer() || !at->at(1).is_integer()) bad("challenge", "image_at must be [x, y]");
    c.challenge.imageAt = {static_cast<int>(at->at(0).value_or(std::int64_t{0})),
                           static_cast<int>(at->at(1).value_or(std::int64_t{0}))};
  }
}

void readTk(const toml::table& doc, AccountConfig& c) {
  auto& tk = section(doc, "tk", false);
  onlyKeys(tk, "tk",
           {"tiers", "variant", "max_cycles", "max_deaths", "money_margin", "shop_index", "fly_min_m", "fly_altitude_m",
            "wait_margin_s", "hunt_radius_m", "hunt_rotate_s", "hunt_stall_s", "travel_timeout_s", "wait_return_cap_s"});
  if (auto* arr = tk["tiers"].as_array()) {
    c.tk.tiers.clear();
    for (auto& e : *arr) {
      auto n = e.value<std::string>();
      bool known = n && std::any_of(features::tkTiers().begin(), features::tkTiers().end(),
                                    [&](const features::TkTier& t) { return t.name == *n; });
      if (!known) bad("tk", "tiers: unknown Tier '" + n.value_or("?") + "'");
      c.tk.tiers.insert(*n);
    }
  }
  if (auto vr = opt<std::int64_t>(tk, "tk", "variant", 0); vr != 0) {
    bool known = false;
    for (const auto& t : features::tkTiers())
      for (const auto& v : t.variants) known |= v.monster == static_cast<std::uint32_t>(vr);
    if (!known) bad("tk", "variant must be the monster tid of a Por Justiça choice (or 0 = nearest)");
    c.tk.variant = static_cast<std::uint32_t>(vr);
  }
  c.tk.maxCycles = static_cast<int>(opt<std::int64_t>(tk, "tk", "max_cycles", c.tk.maxCycles));
  if (c.tk.maxCycles < 0) bad("tk", "max_cycles must be >= 0 (0 = no limit)");
  c.tk.maxDeaths = static_cast<int>(opt<std::int64_t>(tk, "tk", "max_deaths", c.tk.maxDeaths));
  if (c.tk.maxDeaths < 1 || c.tk.maxDeaths > 20) bad("tk", "max_deaths must be 1..20");
  c.tk.moneyMargin = static_cast<int>(opt<std::int64_t>(tk, "tk", "money_margin", c.tk.moneyMargin));
  if (c.tk.moneyMargin < 0) bad("tk", "money_margin must be >= 0");
  if (auto si = tk["shop_index"].value<std::int64_t>()) {
    if (*si < 0 || *si > 47) bad("tk", "shop_index must be 0..47");
    c.tk.shopIndex = static_cast<int>(*si);
  } else if (tk.contains("shop_index")) {
    bad("tk", "shop_index must be an integer");
  }
  c.tk.flyMinM = opt<double>(tk, "tk", "fly_min_m", c.tk.flyMinM);
  if (c.tk.flyMinM < 10 || c.tk.flyMinM > 5000) bad("tk", "fly_min_m must be 10..5000");
  c.tk.flyAltitudeM = opt<double>(tk, "tk", "fly_altitude_m", c.tk.flyAltitudeM);
  if (c.tk.flyAltitudeM < 10 || c.tk.flyAltitudeM > 300) bad("tk", "fly_altitude_m must be 10..300");
  c.tk.waitMarginS = static_cast<int>(opt<std::int64_t>(tk, "tk", "wait_margin_s", c.tk.waitMarginS));
  if (c.tk.waitMarginS < 0 || c.tk.waitMarginS > 600) bad("tk", "wait_margin_s must be 0..600");
  c.tk.huntRadiusM = opt<double>(tk, "tk", "hunt_radius_m", c.tk.huntRadiusM);
  if (c.tk.huntRadiusM < 10 || c.tk.huntRadiusM > 200) bad("tk", "hunt_radius_m must be 10..200");
  auto seconds = [&](const char* key, std::int64_t& ms, std::int64_t lo, std::int64_t hi) {
    auto v = opt<std::int64_t>(tk, "tk", key, ms / 1000);
    if (v < lo || v > hi) bad("tk", std::string(key) + " must be " + std::to_string(lo) + ".." + std::to_string(hi));
    ms = v * 1000;
  };
  seconds("hunt_rotate_s", c.tk.huntRotateMs, 30, 3600);
  seconds("hunt_stall_s", c.tk.huntStallMs, 60, 7200);
  seconds("travel_timeout_s", c.tk.travelTimeoutMs, 60, 7200);
  seconds("wait_return_cap_s", c.tk.waitReturnCapMs, 60, 7200);
}

void readQuest(const toml::table& doc, AccountConfig& c) {
  auto& q = section(doc, "quest", false);
  onlyKeys(q, "quest", {"active_only", "resume_delay_s", "hunt_range_m", "hand_in"});
  c.questActiveOnly = opt<bool>(q, "quest", "active_only", c.questActiveOnly);
  if (c.questActiveOnly && c.mode != AccountConfig::Mode::Farm) bad("quest", "active_only needs mode = \"farm\"");
  auto handIn = opt<std::string>(q, "quest", "hand_in", c.questHandIn ? "auto" : "user");
  if (handIn != "auto" && handIn != "user") bad("quest", "hand_in must be \"auto\" or \"user\"");
  c.questHandIn = handIn == "auto";
  auto delay = opt<std::int64_t>(q, "quest", "resume_delay_s", c.questResumeDelayMs / 1000);
  if (delay < 5 || delay > 600) bad("quest", "resume_delay_s must be 5..600");
  c.questResumeDelayMs = delay * 1000;
  auto range = opt<std::int64_t>(q, "quest", "hunt_range_m", static_cast<std::int64_t>(c.questHuntRangeM));
  if (range < 60 || range > 3000) bad("quest", "hunt_range_m must be 60..3000");
  c.questHuntRangeM = static_cast<double>(range);
}

void readMarket(const toml::table& doc, AccountConfig& c) {
  auto& mk = section(doc, "market", false);
  onlyKeys(mk, "market", {"sell"});
  if (auto* arr = mk["sell"].as_array())
    for (auto& e : *arr) {
      auto n = e.value<std::int64_t>();
      if (!n || *n <= 0) bad("market", "sell must list positive item ids");
      c.marketSell.push_back(static_cast<std::uint32_t>(*n));
    }
}

void readWorld(const toml::table& doc, AccountConfig& c) {
  auto& w = section(doc, "world", false);
  onlyKeys(w, "world", {"obstacles"});
  c.worldObstacles = opt<bool>(w, "world", "obstacles", c.worldObstacles);
}

void readMount(const toml::table& doc, AccountConfig& c) {
  auto& m = section(doc, "mount", false);
  onlyKeys(m, "mount", {"ride", "feed", "min_m", "speed"});
  c.mount.ride = opt<bool>(m, "mount", "ride", c.mount.ride);
  c.mount.feed = opt<bool>(m, "mount", "feed", c.mount.feed);
  auto min = opt<std::int64_t>(m, "mount", "min_m", static_cast<std::int64_t>(c.mount.minM));
  if (min < 30 || min > 5000) bad("mount", "min_m must be 30..5000");
  c.mount.minM = static_cast<double>(min);
  c.mount.speedMps = opt<double>(m, "mount", "speed", c.mount.speedMps);
  if (c.mount.speedMps < 3 || c.mount.speedMps > 20) bad("mount", "speed must be 3..20 (metres per second)");
}

void readObservability(const toml::table& doc, const fs::path& root, AccountConfig& c) {
  auto& o = section(doc, "observability", false);
  onlyKeys(o, "observability", {"run_dir", "incident_cap_gb", "retention_days", "no_gathering_incident_s"});
  c.runDir = resolve(opt<std::string>(o, "observability", "run_dir", "runs/account-" + std::to_string(c.id)), root);
  c.incidentCapBytes = static_cast<std::uint64_t>(opt<std::int64_t>(o, "observability", "incident_cap_gb", 100)) << 30;
  c.retentionDays = static_cast<int>(opt<std::int64_t>(o, "observability", "retention_days", 30));
  c.noGatheringIncidentMs = opt<std::int64_t>(o, "observability", "no_gathering_incident_s", 300) * 1000;
  c.socketPath = c.runDir / ("account-" + std::to_string(c.id) + ".sock");
  c.challenge.imageDir = c.runDir / "challenge";
}

}  // namespace

namespace {
// Lower case, without accents (UTF-8 Latin-1 letters), spaces or punctuation.
std::string plainName(const std::string& text) {
  static const std::string kPlain = "aaaaaaaceeeeiiiidnooooo_ouuuuyts";
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    auto c = static_cast<unsigned char>(text[i]);
    if (c == 0xC3 && i + 1 < text.size())
      out += kPlain[static_cast<unsigned char>(text[++i]) & 0x1F];
    else if (std::isalnum(c))
      out += static_cast<char>(std::tolower(c));
  }
  return out;
}
}  // namespace

std::string accountNamed(const std::string& text, const fs::path& root) {
  auto file = root / "config" / "names.toml";
  if (text.empty() || std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); }) || !fs::exists(file))
    return text;
  auto doc = toml::parse_file(file.string());
  const auto* names = doc["names"].as_table();
  if (!names) return text;
  for (const auto& [account, list] : *names)
    if (const auto* words = list.as_array())
      for (const auto& w : *words)
        if (auto s = w.value<std::string>(); s && plainName(*s) == plainName(text)) return std::string(account.str());
  return text;
}

AccountConfig loadAccount(const fs::path& file, const fs::path& root) {
  toml::table doc;
  try {
    doc = toml::parse_file(file.string());
  } catch (const toml::parse_error& e) {
    bad(file.string(), std::string(e.description()));
  }
  onlyKeys(
      doc, file.string(),
      {"account", "client", "route", "farm", "session", "challenge", "observability", "market", "tk", "quest", "world", "mount"});
  AccountConfig c;
  readAccount(doc, c);
  readClient(doc, root, c);
  readFarm(doc, root, c);
  readRoute(doc, c);
  readSession(doc, c);
  readChallenge(doc, c);
  readTk(doc, c);
  readQuest(doc, c);
  readMarket(doc, c);
  readWorld(doc, c);
  readMount(doc, c);
  readObservability(doc, root, c);
  return c;
}

}  // namespace tcg::config
