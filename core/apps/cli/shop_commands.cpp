// tcg market, booth, booth-sell: the Market search and player booths, through the Daemon.
#include "apps/cli/cli.h"

#include <chrono>
#include <thread>

namespace tcg::cli {

using nlohmann::json;

namespace {
// "800,801" -> [800, 801]
json parseTids(const std::string& items) {
  json tids = json::array();
  for (std::size_t p = 0; p < items.size();) {
    auto q = items.find(',', p);
    tids.push_back(std::stoul(items.substr(p, q - p)));
    p = q == std::string::npos ? items.size() : q + 1;
  }
  return tids;
}
}  // namespace

// tcg market --item 800[,801...]|sell [--buying] [--top N]
int marketCommand(const Args& a) {
  auto acc = account(a);
  std::string items = a.flag("item", "");
  if (items == "sell")  // the account's [market] sell list
    for (auto t : acc.marketSell) items += (items == "sell" ? "" : ",") + std::to_string(t);
  if (items.rfind("sell", 0) == 0) items = items.substr(4);
  auto tids = parseTids(items);
  if (tids.empty()) return print({{"error", "usage: tcg market --item TID[,TID...]|sell [--buying] [--top N]"}});
  int mode = a.flags.count("buying") ? 2 : 1;
  auto before = ask(acc, {{"type", "market.results"}});
  auto sent = ask(acc, {{"type", "market.search"}, {"mode", mode}, {"tids", tids}});
  if (!sent.value("sent", false)) return print({{"error", "search not sent (not in world, or no Payload)"}});
  for (int i = 0; i < 40; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    auto r = ask(acc, {{"type", "market.results"}, {"tids", tids}});
    if (r.value("seq", -1) != before.value("seq", -2) && r.value("mode", 0) == mode &&
        (r.value("state", 0) == 2 || r.value("state", 0) == 5)) {
      if (r.value("state", 0) == 5) return print({{"error", "the server refused the search"}});
      auto offers = r["offers"];
      auto top = static_cast<std::size_t>(std::stoul(a.flag("top", "20")));
      if (offers.size() > top) offers.erase(offers.begin() + static_cast<std::ptrdiff_t>(top), offers.end());
      return print({{"mode", mode == 2 ? "buying" : "selling"}, {"offers", offers}});
    }
  }
  return print({{"error", "no reply from the server in 10 s"}});
}

// tcg booth --owner ID: open that player's booth, then read it
int boothCommand(const Args& a) {
  auto acc = account(a);
  auto owner = std::stoul(a.flag("owner", "0"), nullptr, 0);
  if (owner) {
    auto sent = ask(acc, {{"type", "booth.open"}, {"owner", owner}});
    if (!sent.value("sent", false)) return print({{"error", "not sent (activity running, or not in world)"}});
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  }
  return print(ask(acc, {{"type", "booth.read"}}));
}

// tcg booth-buy --owner ID --item TID --max PRICE [--count N]: buy from that booth, once (a late reply would buy twice)
int boothBuyCommand(const Args& a) {
  auto acc = account(a);
  auto owner = std::stoul(a.flag("owner", "0"), nullptr, 0);
  auto tid = std::stoul(a.flag("item", "0"), nullptr, 0);
  auto limit = std::stoll(a.flag("max", a.flag("max-price", "0")));
  if (!owner || !tid || limit <= 0) return print({{"error", "--owner, --item and --max (gold a unit) required"}});
  auto sent = ask(acc, {{"type", "booth.open"}, {"owner", owner}});
  if (!sent.value("sent", false)) return print({{"error", "not sent (activity running, or not in world)"}});
  std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  auto buy = ask(
      acc,
      {{"type", "booth.buy"}, {"owner", owner}, {"tid", tid}, {"count", std::stoi(a.flag("count", "1"))}, {"max_price", limit}});
  if (buy.value("sent", false)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2000));
    buy["money_after"] = ask(acc, {{"type", "booth.read"}}).value("money", -1);
  }
  return print(buy);
}

// tcg booth-sell --owner ID [--item TID,...]: sell to that booth's wanted list
int boothSellCommand(const Args& a) {
  auto acc = account(a);
  auto owner = std::stoul(a.flag("owner", "0"), nullptr, 0);
  if (!owner) return print({{"error", "--owner required"}});
  auto tids = parseTids(a.flag("item", ""));
  // Once live the server refused a well-formed sale ("Servico nao disponivel"), right after a
  // login; the same packet went through later. So: check the money, reopen and retry once.
  json sale;
  for (int attempt = 1; attempt <= 2; ++attempt) {
    auto sent = ask(acc, {{"type", "booth.open"}, {"owner", owner}});
    if (!sent.value("sent", false)) return print({{"error", "not sent (activity running, or not in world)"}});
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    sale = ask(acc, {{"type", "booth.sell"}, {"tids", tids}});
    if (!sale.value("sent", false)) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(2000));
    auto after = ask(acc, {{"type", "booth.read"}});
    sale["money_after"] = after.value("money", -1);
    sale["attempt"] = attempt;
    if (sale.value("money_after", -1) > sale.value("money_before", -1)) break;
  }
  return print(sale);
}

// tcg refuel [--item T --count N]
int refuelCommand(const Args& a) {
  auto acc = account(a);
  auto tid = std::stoul(a.flag("item", "0"));
  auto r = ask(acc, {{"type", "fly.refuel"}, {"tid", tid}, {"count", std::stoi(a.flag("count", "0"))}});
  if (r.value("sent", false)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2000));
    r["charge_ms_after"] = ask(acc, {{"type", "fly.refuel"}}).value("charge_ms", -1);
  }
  return print(r);
}

}  // namespace tcg::cli
