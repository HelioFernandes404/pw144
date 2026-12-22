// The Market search (TC144 busca).
#include "game/market.h"
#include "apps/daemon/commands/commands.h"

#include <cmath>

namespace tcg::daemon {

using nlohmann::json;

void addMarketCommands(CommandTable& table, const Services& s) {
  // TC144 busca: results read with market.results
  table["market.search"] = [s](const Command& c, const World& w) -> Reply {
    const auto& req = c.req;
    std::vector<std::uint32_t> tids;
    for (auto& t : req.value("tids", json::array())) tids.push_back(t.get<std::uint32_t>());
    bool sent = w.view.host.has_value() && s.exec.marketSearch(req.value("mode", 2), tids);
    return json{{"type", "market.search"}, {"sent", sent}};
  };
  table["market.results"] = [](const Command& c, const World& w) -> Reply {
    const auto& req = c.req;
    json out{{"type", "market.results"}};
    auto r = w.memory ? game::readMarketResults(*w.memory) : std::nullopt;
    if (!r) {
      out["error"] = "memory not readable";
    } else {
      std::vector<std::uint32_t> tids;
      for (auto& t : req.value("tids", json::array())) tids.push_back(t.get<std::uint32_t>());
      json list = json::array();
      for (auto& offer : game::bestOffers(r->offers, r->mode, tids))
        list.push_back({{"price", offer.price},
                        {"units", offer.units},
                        {"shop", offer.shop},
                        {"owner", offer.owner},
                        {"tid", offer.tid},
                        {"x", offer.x},
                        {"z", offer.z},
                        {"map", {std::lround(offer.x / 10 + 400), std::lround(offer.z / 10 + 550)}}});
      out.update({{"mode", r->mode}, {"state", r->state}, {"seq", r->seq}, {"offers", list}});
    }
    return out;
  };
}

}  // namespace tcg::daemon
