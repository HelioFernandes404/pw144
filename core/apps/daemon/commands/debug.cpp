// Debug commands; those that act need the activity stopped.
#include "apps/daemon/commands/commands.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace tcg::daemon {

using nlohmann::json;

void addDebugCommands(CommandTable& table, const Services& s, const Busy& busy) {
  // debug: only with the activity stopped
  table["move.to"] = [s, busy](const Command& c, const World& w) -> Reply {
    const auto& req = c.req;
    bool ok = !busy() && w.view.host.has_value();
    if (ok) s.exec.moveTo({req.value("x", 0.0F), req.value("y", w.view.host->position.y), req.value("z", 0.0F)});
    return json{{"type", "move.to"}, {"sent", ok}};
  };
  // debug: raw Payload verb, activity stopped only
  table["payload.cmd"] = [s, busy](const Command& c, const World&) -> Reply {
    const auto& req = c.req;
    bool sent = !busy() && s.exec.raw(req.value("line", std::string{}));
    return json{{"type", "payload.cmd"}, {"sent", sent}};
  };
  // debug: raw read for live RE (tcg peek)
  table["mem.read"] = [](const Command& c, const World& w) -> Reply {
    const auto& req = c.req;
    auto addr = req.value("addr", std::uint32_t{0});
    auto len = std::min<std::size_t>(req.value("len", std::size_t{64}), 4096);
    std::vector<std::byte> buf(len);
    json r{{"type", "mem.read"}, {"addr", addr}};
    if (w.memory && w.memory->read(addr, buf)) {
      static constexpr char kHex[] = "0123456789abcdef";
      std::string hex;
      for (auto b : buf) {
        auto v = std::to_integer<unsigned>(b);
        hex += kHex[v >> 4];
        hex += kHex[v & 15];
      }
      r["hex"] = hex;
      if (w.view.host) r["host"] = w.view.host->host;
    } else {
      r["error"] = "unreadable";
    }
    return r;
  };
}

}  // namespace tcg::daemon
