// Player booths (re/notes/booth.md).
#include "features/booth.h"
#include "apps/daemon/commands/commands.h"

#include <algorithm>
#include <array>
#include <memory>
#include <set>
#include <vector>

namespace tcg::daemon {

using nlohmann::json;

namespace {
void addBuying(CommandTable& table, const Services& s, const Busy& busy, const std::shared_ptr<std::uint32_t>& opened) {
  // buy from the open booth, never above max_price a unit
  table["booth.buy"] = [s, busy, opened](const Command& c, const World& w) -> Reply {
    const auto& req = c.req;
    json out{{"type", "booth.buy"}, {"sent", false}};
    const auto* host = w.host();
    // The crc vouches for the list: read around it, a booth that changed meanwhile is not bought from.
    auto before = host ? w.reader().boothCrc(*host) : std::nullopt;
    auto booth = host ? w.reader().otherBooth(*host) : std::nullopt;
    auto crc = host ? w.reader().boothCrc(*host) : std::nullopt;
    auto money = host ? w.reader().money(*host) : std::nullopt;
    if (auto owner = req.value("owner", std::uint32_t{0}); (owner && owner != *opened) || before != crc) {
      out["error"] = "another booth was opened, or this one changed: nothing bought";
      return out;
    }
    if (!booth || !crc || !money || busy()) {
      out["error"] = busy() ? "activity running" : "unreadable";
      return out;
    }
    auto tid = req.value("tid", std::uint32_t{0});
    auto buy = features::planBoothBuy(*booth, tid, req.value("count", 1), req.value("max_price", 0), *money);
    out["money_before"] = *money;
    if (!buy) {
      out["error"] = "not on sale at that price, or no money";
      return out;
    }
    out["count"] = buy->count;
    out["price"] = buy->price;
    out["sent"] = s.exec.boothBuy(*crc, tid, buy->boothSlot, buy->count);
    return out;
  };
  // element stones from the pack into the flyer worn; without a tid only its charge is read
  table["fly.refuel"] = [s, busy](const Command& c, const World& w) -> Reply {
    const auto& req = c.req;
    json out{{"type", "fly.refuel"}, {"sent", false}};
    const auto* host = w.host();
    auto fly = host ? w.reader().rushFly(*host) : std::nullopt;
    auto pack = host ? w.reader().items(*host) : std::nullopt;
    if (!fly || !pack) {
      out["error"] = "no flyer worn, or unreadable";
      return out;
    }
    out["charge_ms"] = fly->chargeMs;
    out["max_s"] = fly->chargeMaxS;
    auto tid = req.value("tid", std::uint32_t{0});
    auto count = req.value("count", 0);
    if (tid == 0) return out;
    auto stack = std::find_if(pack->begin(), pack->end(), [&](const auto& i) { return i.tid == tid && i.count >= count; });
    if (busy() || count <= 0 || stack == pack->end()) {
      out["error"] = busy() ? "activity running" : "not that many of it in one stack";
      return out;
    }
    out["stack"] = stack->count;
    out["sent"] = s.exec.flyFuel(stack->slot, count);
    return out;
  };
}
}  // namespace

void addBoothCommands(CommandTable& table, const Services& s, const Busy& busy) {
  auto opened = std::make_shared<std::uint32_t>(0);  // the owner last asked for
  addBuying(table, s, busy, opened);
  // a player booth: the NPC hello on its owner (re/notes/booth.md)
  table["booth.open"] = [s, busy, opened](const Command& c, const World&) -> Reply {
    const auto& req = c.req;
    auto owner = req.value("owner", std::uint32_t{0});
    bool sent = owner != 0 && !busy();
    if (sent) {
      s.exec.dialogCommand("Win_PShop2", "IDCANCEL");  // the booth open now: it holds the character still
      sent = s.exec.npcHello(owner);
      *opened = owner;
    }
    return json{{"type", "booth.open"}, {"sent", sent}};
  };
  // sell our pack to the open booth's wanted list (re/notes/booth.md)
  table["booth.sell"] = [s, busy](const Command& c, const World& w) -> Reply {
    const auto& req = c.req;
    json out{{"type", "booth.sell"}, {"sent", false}};
    const auto* host = w.host();
    auto booth = host ? w.reader().otherBooth(*host) : std::nullopt;
    auto crc = host ? w.reader().boothCrc(*host) : std::nullopt;
    auto pack = host ? w.reader().items(*host) : std::nullopt;
    auto money = host ? w.reader().money(*host) : std::nullopt;
    if (!booth || !crc || !pack || busy()) {
      out["error"] = busy() ? "activity running" : "unreadable";
      return out;
    }
    std::set<std::uint32_t> only;
    for (const auto& t : req.value("tids", json::array())) only.insert(t.get<std::uint32_t>());
    auto plan = features::planBoothSale(*booth, *pack, only);
    std::vector<std::array<std::uint32_t, 4>> entries;
    json lines = json::array();
    long long total = 0;
    for (const auto& p : plan) {
      entries.push_back({p.tid, static_cast<std::uint32_t>(p.boothSlot), static_cast<std::uint32_t>(p.packSlot),
                         static_cast<std::uint32_t>(p.count)});
      lines.push_back({{"tid", p.tid}, {"pack_slot", p.packSlot}, {"count", p.count}, {"price", p.price}});
      total += static_cast<long long>(p.count) * p.price;
    }
    out["items"] = lines;
    out["expected"] = total;
    out["money_before"] = money.value_or(-1);
    if (entries.empty()) return out;
    out["sent"] = s.exec.boothSell(*crc, entries);
    return out;
  };
  table["booth.read"] = [](const Command&, const World& w) -> Reply {
    json out{{"type", "booth.read"}};
    const auto* host = w.host();
    auto b = host ? w.reader().otherBooth(*host) : std::nullopt;
    if (!b) {
      out["error"] = "unreadable";
      return out;
    }
    auto list = [](const std::vector<game::BoothItem>& items) {
      json a = json::array();
      for (const auto& i : items) a.push_back({{"slot", i.slot}, {"tid", i.tid}, {"count", i.count}, {"price", i.price}});
      return a;
    };
    out["selling"] = list(b->selling);
    out["money"] = w.reader().money(*host).value_or(-1);
    out["buying"] = list(b->buying);
    return out;
  };
}

}  // namespace tcg::daemon
