// What the Route and the flights learn offline, no Daemon needed: tcg route-seed (the Route Memory
// from the event logs) and tcg world-obstacles (buildings and rocks from the Client's files).
#include "apps/cli/cli.h"
#include "features/route_memory.h"
#include "game/obstacles.h"
#include "platform/clock.h"

namespace tcg::cli {

using nlohmann::json;

// Rebuilds the file from every log kept, so running it twice counts nothing twice.
int routeSeedCommand(const Args& a) {
  auto c = account(a);
  // A Daemon that is using the memory would write its own over ours.
  if (ask(c, {{"type", "status"}}).contains("route_memory"))
    return print({{"error", "the Daemon is running with route_memory on: stop it first"}});
  features::RouteMemory memory;
  auto events = memory.replay(c.runDir);
  auto path = c.routeMemoryPath();
  if (!memory.save(path)) return print({{"error", "cannot write " + path.string()}});
  auto t = memory.totals(platform::SystemClock().epochMs());
  return print({{"file", path.string()}, {"events", events}, {"cells", t.cells}, {"gathers", t.gathers}, {"attacks", t.attacks}});
}

// Reads the original Client, about 20 s; every Account shares the file.
int worldObstaclesCommand(const Args& a) {
  auto c = account(a);
  game::ObstacleStats s;
  auto map = game::buildObstacles(c.original, "world", &s);
  auto path = c.runDir.parent_path() / "shared" / "obstacles-world.bin";
  if (!map.save(path)) return print({{"error", "cannot write " + path.string()}});
  return print(
      {{"file", path.string()}, {"models", s.models}, {"with_hulls", s.withHulls}, {"hulls", s.hulls}, {"cells", map.covered()}});
}

}  // namespace tcg::cli
