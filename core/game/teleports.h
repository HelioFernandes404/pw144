#pragma once
// Teleport network (re/notes/quests.md, "Teleporters" and "Activated waypoints"): the world's
// teleporter NPCs (re/data/teleporters.json, positions from configs\coord_data.txt) and the
// waypoints they send to (maps\world\world_targets.txt of the Client). A transmit is
// `npcHello(teleporter)` then `transmit(index)`, index = position in the NPC's destination list.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace tcg::game {

struct TeleportDest {
  std::uint32_t waypoint = 0;
  int fee = 0, level = 0;
  int index = 0;  // in the NPC's transmit list: what the C2S transmit carries
};

struct Teleporter {
  std::uint32_t tid = 0;
  float x = 0, z = 0;
  std::vector<TeleportDest> dests;
};

struct Waypoint {
  std::uint32_t id = 0;
  float x = 0, y = 0, z = 0;
  std::string name = {};  // PT-BR, UTF-8
};

struct TeleportHop {
  std::uint32_t tid = 0;  // walk to this teleporter
  float x = 0, z = 0;     // its position
  int index = 0;          // transmit index
  std::uint32_t waypoint = 0;
  float landX = 0, landZ = 0;  // where the transmit lands
  int fee = 0;
};

struct TeleportRoute {
  std::vector<TeleportHop> hops;
  double costM = 0;  // walking metres plus hopCostM per transmit
  double walkM = 0;  // the straight walk it replaces
  int fee = 0;
};

// What the character can use right now (live: host waypoints, money, level).
struct TeleportLimits {
  std::vector<std::uint16_t> activated;
  int money = 0, level = 0;
  std::set<std::pair<std::uint32_t, std::uint32_t>> blocked;  // (teleporter tid, waypoint) that failed
};

struct TeleportPlanConfig {
  double hopCostM = 60;  // a transmit (talk, cast, load) is worth this much walking
  int maxHops = 5;
};

class TeleportNetwork {
 public:
  TeleportNetwork() = default;
  TeleportNetwork(std::vector<Teleporter> teleporters, const std::vector<Waypoint>& waypoints);

  // Cheapest route from a to b using up to maxHops transmits (Dijkstra over teleporters);
  // nullopt when walking is cheaper.
  std::optional<TeleportRoute> plan(float ax, float az, float bx, float bz, const TeleportLimits& limits,
                                    const TeleportPlanConfig& cfg = {}) const;

  const std::vector<Teleporter>& teleporters() const { return teleporters_; }
  const Waypoint* waypoint(std::uint32_t id) const;
  const std::unordered_map<std::uint32_t, Waypoint>& waypoints() const { return waypoints_; }
  bool empty() const { return teleporters_.empty(); }

 private:
  std::vector<Teleporter> teleporters_;
  std::unordered_map<std::uint32_t, Waypoint> waypoints_;
};

// teleporters.json (only teleporters with a world position and a transmit service).
std::vector<Teleporter> parseTeleporters(std::string_view json);
// world_targets.txt rows `id "name" world "x,y,z" domain`, UTF-16LE in the Client; world 1 only.
std::vector<Waypoint> parseWorldTargets(std::string_view utf16le);
TeleportNetwork loadTeleportNetwork(const std::filesystem::path& teleportersJson, const std::filesystem::path& worldTargets);

}  // namespace tcg::game
