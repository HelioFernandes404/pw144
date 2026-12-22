// The server's Mine list.
#include "apps/daemon/commands/commands.h"
#include "game/map_mines.h"

namespace tcg::daemon {

using nlohmann::json;

void addMapCommands(CommandTable& table, const Services& s) {
  table["map.mines"] = [s](const Command&, const World& w) -> Reply {
    json out{{"type", "map.mines"}, {"host_mono_ms", s.clock.monoMs()}};
    auto mm = w.memory && w.memory->ok() ? game::readMapMines(*w.memory, w.view.host ? w.view.host->world : 0) : std::nullopt;
    if (!mm) {
      out["error"] = "memory not readable";
    } else {
      json list = json::array();
      for (auto& e : mm->mines) list.push_back({e.x, e.z, e.tid, e.deadlineMs});
      out.update({{"valid", mm->valid},
                  {"world_id", mm->worldId},
                  {"current_world", mm->currentWorld},
                  {"last_frame_ms", mm->lastFrameMs},
                  {"last_request_ms", mm->lastRequestMs},
                  {"count", mm->mines.size()},
                  {"mines", list}});
    }
    return out;
  };
  table["map.request"] = [s](const Command& c, const World&) -> Reply {
    const auto& req = c.req;
    bool sent =
        s.exec.requestMapMines(req.value("x_min", 0), req.value("z_min", 0), req.value("x_max", 0), req.value("z_max", 0));
    return json{{"type", "map.request"}, {"sent", sent}};
  };
}

}  // namespace tcg::daemon
