// Player booths (re/notes/booth.md).
#include "features/booth.h"
#include "apps/daemon/commands/commands.h"

#include <algorithm>
#include <array>
#include <set>
#include <vector>

namespace tcg::daemon {

using nlohmann::json;

void addBoothCommands(CommandTable& table, const Services& s, const Busy& busy) {
  // a player booth: the NPC hello on its owner (re/notes/booth.md)
  table["booth.open"] = [s, busy](const Command& c, const World&) -> Reply {
    const auto& req = c.req;
    auto owner = req.value("owner", std::uint32_t{0});
    bool sent = owner != 0 && !busy();
    if (sent) {
      s.exec.dialogCommand("Win_PShop2", "IDCANCEL");  // the booth open now: it holds the character still
      sent = s.exec.npcHello(owner);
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
  // buy one item from the open booth, never above max_price a unit: the list is read again right here
  table["booth.buy"] = [s, busy](const Command& c, const World& w) -> Reply {
    json out{{"type", "booth.buy"}, {"sent", false}};
    const auto* host = w.host();
    auto booth = host ? w.reader().otherBooth(*host) : std::nullopt;
    auto crc = host ? w.reader().boothCrc(*host) : std::nullopt;
    auto money = host ? w.reader().money(*host) : std::nullopt;
    if (!booth || !crc || !money || busy()) {
      out["error"] = busy() ? "activity running" : "unreadable";
      return out;
    }
    const auto tid = c.req.value("tid", std::uint32_t{0});
    const long long count = c.req.value("count", 1), limit = c.req.value("max_price", 0LL);
    out["money_before"] = *money;
    const auto it = std::find_if(booth->selling.begin(), booth->selling.end(), [&](const auto& i) { return i.tid == tid; });
    if (!tid || it == booth->selling.end()) {
      out["error"] = "not on sale here";
      return out;
    }
    out["price"] = it->price;
    if (count <= 0 || count > it->count || it->price <= 0 || it->price > limit || count * it->price > *money) {
      out["error"] = "count, price or money does not allow it";
      return out;
    }
    out["sent"] = s.exec.boothBuy(*crc, tid, it->slot, static_cast<int>(count));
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
