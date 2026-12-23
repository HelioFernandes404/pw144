#pragma once
// Account profile (config/accounts/<N>.toml), validated strictly at startup: unknown keys,
// wrong types and impossible values are errors (ADR: Q13).
#include "features/challenge.h"
#include "features/farm.h"
#include "features/gathering.h"
#include "features/rider.h"
#include "features/session.h"
#include "features/tk.h"

#include <filesystem>
#include <string>
#include <vector>

namespace tcg::config {

struct AccountConfig {
  int id = 1;
  std::string role;
  std::string area = "The Classic PW";
  std::string keyringApp = "theclassicpw";
  enum class Mode { Gather, Farm, Tk };  // [account] mode: one activity per Account
  Mode mode = Mode::Gather;

  std::filesystem::path original;  // untouched install, read only
  std::filesystem::path copy;      // this Account's Client copy
  std::filesystem::path wineprefix;
  std::string windowClass = "elementclient";
  int chooseX = 379, chooseY = 716;
  enum class Executor { Bridge, Payload };
  Executor executor = Executor::Bridge;
  std::uint16_t payloadPort = 0;  // default 47100 + id
  bool noTreeCollision = false;   // [client] no_tree_collision: swap trees.pck/grasses.pck in the copy

  features::RouteConfig route;
  int tickMs = 20;            // the Daemon's loop; [farm] fast shortens it
  features::FarmConfig farm;  // [farm]; required when mode = "farm" or "tk" (combat)
  features::TkConfig tk;      // [tk] (docs/design/phase-0.8-tk.md)
  // [quest] (Auto Quest, mode = "farm")
  bool questActiveOnly = false;              // only the Tasks the user accepted
  bool questHandIn = false;                  // hand_in = "auto": active_only returns finished Tasks too
  double questHuntRangeM = 500;              // active_only: a hunt patrols the spawns this close to its first one
  std::int64_t questResumeDelayMs = 20'000;  // idle: wait this long after the user's last accept or step
  features::SessionConfig session;
  features::ChallengeConfig challenge;

  std::filesystem::path skillTable;  // re/data/skills.jsonl under the repository root
  std::filesystem::path runDir;      // events, snapshots, incidents
  std::filesystem::path socketPath;
  std::filesystem::path routeMemoryPath() const { return runDir / "route-memory.json"; }
  std::uint64_t incidentCapBytes = 100ull << 30;
  int retentionDays = 30;
  std::int64_t noGatheringIncidentMs = 5 * 60'000;

  // [world] obstacles: flights of the farm mode know buildings and rocks (runs/shared/obstacles-world.bin).
  bool worldObstacles = false;

  features::RiderConfig mount;  // [mount]: ride, feed (features/rider.h)

  // [market] sell: material tids worth selling to player buy shops (tcg market --buying).
  std::vector<std::uint32_t> marketSell;

  std::filesystem::path logsDir() const { return copy / "logs"; }
};

// `root` resolves relative paths (repository root).
// The Account a person means by "3", "heliowbgod" or "LWB God" (config/names.toml); `text` itself when it is no known name.
std::string accountNamed(const std::string& text, const std::filesystem::path& root);

AccountConfig loadAccount(const std::filesystem::path& file, const std::filesystem::path& root);

}  // namespace tcg::config
