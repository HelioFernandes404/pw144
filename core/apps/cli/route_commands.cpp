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
  auto reply = ask(c, {{"type", "status"}});
  if (reply.contains("status") && reply["status"].contains("route_memory"))
    return print({{"error", "the Daemon is running with route_memory on: stop it first"}});
  features::RouteMemory memory;
  auto events = memory.replay(c.runDir);
  if (!events) return print({{"error", "an event log could not be read; the Route Memory is left as it was"}});
  auto path = c.routeMemoryPath();
  if (!memory.save(path)) return print({{"error", "cannot write " + path.string()}});
  auto t = memory.totals(platform::SystemClock().epochMs());
  return print(
      {{"file", path.string()}, {"events", *events}, {"cells", t.cells}, {"gathers", t.gathers}, {"attacks", t.attacks}});
}

}  // namespace tcg::cli
