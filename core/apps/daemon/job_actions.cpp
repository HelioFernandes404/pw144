// The jobs that act on items, points, shops and monsters (JobDesk).
#include "apps/daemon/job_desk.h"
#include "features/quest/active_tasks.h"
#include "features/wear.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace tcg::daemon {

using nlohmann::json;

namespace {

constexpr std::int64_t kActionMs = 6000;            // an action without an effect by then was refused
constexpr std::int64_t kKillStallMs = 10 * 60'000;  // hunting without a kill this long
constexpr int kMaxCount = 1000;

int unitsOf(const features::QuestView& v, std::uint32_t tid) { return v.items ? features::itemCount(tid, *v.items) : 0; }

int countOf(const json& req) {
  return req.contains("count") && req["count"].is_number_integer() ? std::clamp(req["count"].get<int>(), 0, kMaxCount + 1) : 1;
}

json dryRun(json what) { return {{"type", "dry_run"}, {"what", std::move(what)}}; }

}  // namespace

std::optional<game::InventoryItem> JobDesk::bagItem(const json& req, const World& w, const View& v, json& err) const {
  auto bag = v.host ? w.reader().items(*v.host) : std::nullopt;
  if (!bag) return err = socketError("the bag is not readable now"), std::nullopt;
  std::vector<game::InventoryItem> found;
  bool bySlot = req.contains("slot") && req["slot"].is_number();
  json item = req.contains("item") ? req["item"] : json();
  auto wanted = item.is_string() ? plainText(item.get<std::string>()) : "";
  for (const auto& i : *bag) {
    auto name = plainText(facts_.itemName(i.tid));
    if (bySlot ? i.slot == req["slot"].get<int>() : item.is_number() && i.tid == item.get<std::uint32_t>()) return i;
    if (wanted.empty() || name.find(wanted) == std::string::npos) continue;
    if (std::none_of(found.begin(), found.end(), [&](const auto& f) { return f.tid == i.tid; })) found.push_back(i);
  }
  if (found.size() == 1) return found.front();
  err = socketError(found.empty() ? "no such item in the bag: tcg char" : "more than one item matches");
  for (const auto& i : found) {
    auto e = facts_.itemJson(i.tid, i.count);
    e["slot"] = i.slot;
    err["candidates"].push_back(std::move(e));
  }
  return std::nullopt;
}

json JobDesk::startEquip(const json& req, const World& w, const View& v) {
  json err;
  auto item = bagItem(req, w, v, err);
  if (!item) return err;
  if (!item->equipMask) return socketError("that item is not worn");
  if (!v.worn || !v.character) return socketError("the equipment is not readable now");
  if (const auto* info = facts_.item(item->tid); info && info->equipMask)
    if (auto missing = features::wearBlocks(*info, *v.character); !missing.empty()) {
      auto e = socketError("the character cannot wear it");
      e["missing"] = missing;
      return e;
    }
  auto slot = features::wearSlot(item->equipMask, *v.worn).value_or(-1);
  json was;
  int same = 0;
  for (const auto& now : *v.worn) {
    if (now.slot == slot) was = facts_.itemJson(now.tid, now.count);
    same += now.tid == item->tid;
  }
  auto what = facts_.itemJson(item->tid, 1);
  what.update({{"bag_slot", item->slot}, {"equipment_slot", slot}});
  if (!was.is_null()) what["replaces"] = was;
  if (req.value("dry_run", false)) return dryRun(std::move(what));
  if (!s_.exec.useItem(item->slot)) return socketError("the Client cannot do that now");
  open("equip", std::move(what), v);
  // Worn once more than before, or the bag slot now holds what it replaced.
  auto shown = [this, tid = item->tid, same, was](const View& now) -> std::optional<json> {
    if (!now.worn) return std::nullopt;
    for (const auto& i : *now.worn)
      if (i.tid == tid && std::count_if(now.worn->begin(), now.worn->end(), [&](const auto& o) { return o.tid == tid; }) > same) {
        json r{{"worn", facts_.itemJson(tid, 1)}, {"equipment_slot", i.slot}};
        if (!was.is_null()) r["replaced"] = was;
        return r;
      }
    return std::nullopt;
  };
  pending_ = Pending{shown, s_.clock.monoMs() + kActionMs, "not_worn"};
  return opened();
}

json JobDesk::startUse(const json& req, const World& w, const View& v) {
  json err;
  auto item = bagItem(req, w, v, err);
  if (!item) return err;
  if (item->equipMask) return socketError("that item is worn: tcg equip");
  auto what = facts_.itemJson(item->tid, 1);
  what.update({{"bag_slot", item->slot}, {"have", unitsOf(v, item->tid)}});
  if (req.value("dry_run", false)) return dryRun(std::move(what));
  if (!s_.exec.useItem(item->slot)) return socketError("the Client cannot do that now");
  open("use", std::move(what), v);
  auto shown = [this, tid = item->tid, had = unitsOf(v, item->tid)](const View& now) -> std::optional<json> {
    if (!now.items || unitsOf(now, tid) >= had) return std::nullopt;
    return json{{"used", facts_.itemJson(tid, had - unitsOf(now, tid))}, {"left", unitsOf(now, tid)}};
  };
  pending_ = Pending{shown, s_.clock.monoMs() + kActionMs, "nothing_used"};
  return opened();
}

json JobDesk::startPoints(const json& req, const View& v) {
  if (!v.character) return socketError("the character is not readable now");
  const auto& c = *v.character;
  auto wanted = [&](const char* k) {
    return req.contains(k) && req[k].is_number_integer() ? std::clamp(req[k].get<int>(), -1, 1000) : 0;
  };
  int str = wanted("str"), agi = wanted("agi"), intel = wanted("int"), vit = wanted("vit");
  int total = str + agi + intel + vit;
  if (std::min({str, agi, intel, vit}) < 0 || total < 1) return socketError("points needs str, agi, int or vit above zero");
  json what{{"spend", total}, {"free_points", c.unspentPoints}};
  what["after"] = {{"str", c.str + str}, {"agi", c.agi + agi}, {"int", c.intel + intel}, {"vit", c.vit + vit}};
  if (total > c.unspentPoints) {
    auto e = socketError("not that many free points");
    e["free_points"] = c.unspentPoints;
    return e;
  }
  if (req.value("dry_run", false)) return dryRun(std::move(what));
  if (!s_.exec.addStatusPoints(vit, intel, str, agi)) return socketError("the Client cannot do that now");
  auto after = what["after"];
  open("points", std::move(what), v);
  auto shown = [after, left = c.unspentPoints - total](const View& now) -> std::optional<json> {
    if (!now.character || now.character->unspentPoints > left) return std::nullopt;
    const auto& n = *now.character;
    json got{{"str", n.str}, {"agi", n.agi}, {"int", n.intel}, {"vit", n.vit}};
    return got == after ? std::optional(json{{"attributes", got}, {"free_points", n.unspentPoints}}) : std::nullopt;
  };
  pending_ = Pending{shown, s_.clock.monoMs() + kActionMs, "not_added"};
  return opened();
}

json JobDesk::startBuy(const json& req, const World& w, const View& v) {
  json what = json::object(), err;
  if (!req.contains("npc") || !req.contains("item")) return socketError("buy needs npc and item");
  auto at = npcPoint({{"npc", req["npc"]}}, v, what, err);
  if (!at) return err;
  auto npc = what["npc"].get<std::uint32_t>();
  const auto* good = facts_.good(npc, req["item"], err);
  if (!good) return err;
  int count = countOf(req);
  if (count < 1 || count > kMaxCount) return socketError("count must be 1 to 1000");
  const auto* info = facts_.item(good->tid);
  if (!info || info->price <= 0) return socketError("its price is not known: buy it by hand");
  long long cost = static_cast<long long>(info->price) * count;
  what["item"] = facts_.itemJson(good->tid, count);
  what.update({{"map", mapPoint(at->x, at->z)}, {"unit_price", info->price}, {"cost", cost}});
  if (v.money) what["gold"] = *v.money;
  if (req.value("dry_run", false)) return dryRun(std::move(what));
  if (!v.money || !v.items) return socketError("gold and bag are not readable now");
  if (cost > *v.money) return socketError("not enough gold: " + std::to_string(cost));
  if (w.inventory && w.inventory->free < 1) return socketError("the bag is full");
  open("buy", std::move(what), v);
  kit_.nav().allowTeleports(false);
  buying_ = good->tid;
  visit_.start({npc, {at->x, at->y, at->z}, {features::NpcRequest::Kind::Buy, good->tid, good->index, count, 0}},
               unitsOf(v, good->tid), v.canFly);
  return opened();
}

void JobDesk::tickShop(const View& v) {
  using State = features::NpcVisit::State;
  if (!v.host || !v.items) return;
  int have = unitsOf(v, buying_);
  auto st = visit_.tick({v.host->position, v.motion}, v.move, v.npcs, have);
  if (st == State::Failed) return close("failed", std::string(visit_.reason()));
  if (st != State::Done) return setPaused(st == State::Paused, visit_.reason());
  int had = 0;
  if (auto it = job_.bag.find(buying_); it != job_.bag.end()) had = it->second;
  job_.result = {{"bought", facts_.itemJson(buying_, have - had)}};
  if (v.money && money_) job_.result.update({{"gold", *v.money}, {"gold_spent", *money_ - *v.money}});
  close("done", "");
}

json JobDesk::startKill(const json& req, const View& v) {
  if (!v.host || !v.character) return socketError("the character is not readable now");
  json err;
  std::uint32_t tid = 0;
  if (req.contains("monster") && req["monster"].is_number_unsigned())
    tid = req["monster"].get<std::uint32_t>();
  else
    tid = mobByName(req.value("monster", std::string{}), v.host->position, err);
  if (!tid) return err.is_null() ? socketError("which monster?") : err;
  const auto& c = quest_.config();
  int count = countOf(req);
  if (count < 1 || count > kMaxCount) return socketError("count must be 1 to 1000");
  if (auto why = features::monsterFilter(c, tid, v.character->level); !why.empty())
    return socketError("too strong for the character: " + why);
  auto way = features::wayTo(c, c.mobSpawns, tid, v);
  if (!way.reason.empty()) {
    auto e = socketError(way.reason);
    if (way.teleport) e["teleport"] = facts_.routeJson(*way.teleport);
    return e;
  }
  Kill k;
  k.hunt = {0, way.at.x, way.at.z, c.huntRadiusM, {tid}, features::spawnsAround(c, {tid}, way.at, c.huntRangeM), c.huntRangeM};
  k.tid = tid;
  k.wanted = count;
  k.before = k.last = kit_.farm().killsOf(tid);
  k.progressMs = s_.clock.monoMs();
  json what{{"monster", tid}, {"name", mobName(tid)}, {"count", count}, {"map", mapPoint(way.at.x, way.at.z)}};
  if (req.value("dry_run", false)) return dryRun(std::move(what));
  open("kill", std::move(what), v);
  kill_ = std::move(k);
  return opened();
}

void JobDesk::tickKill() {
  if (!kill_) return;
  auto now = s_.clock.monoMs();
  int kills = kit_.farm().killsOf(kill_->tid);
  if (kills != kill_->last) kill_->last = kills, kill_->progressMs = now;
  job_.result = {{"killed", kills - kill_->before}, {"wanted", kill_->wanted}};
  if (kills - kill_->before >= kill_->wanted) return close("done", "");
  if (now - kill_->progressMs > kKillStallMs) close("failed", "no_kill");
}

}  // namespace tcg::daemon
