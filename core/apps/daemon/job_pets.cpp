// Hatching a pet egg at a pet NPC (tcg pet hatch), a part of JobDesk; re/notes/pet.md, "Hatching".
#include "apps/daemon/job_desk.h"

#include <algorithm>
#include <cmath>

namespace tcg::daemon {

using nlohmann::json;

namespace {

// Why the Client's own hatch dialog would refuse (0x69fda0).
json hatchBlocks(const game::PetEgg& egg, const game::Character& c, const game::PetCorral& corral, int money) {
  json missing = json::array();
  if (c.level < egg.level) missing.push_back("level");
  if (c.classId < 0 || !(egg.classMask >> c.classId & 1)) missing.push_back("class");
  if (money < egg.cost) missing.push_back("gold");
  if (static_cast<int>(corral.taken.size()) >= corral.capacity) missing.push_back("corral");
  return missing;
}

}  // namespace

std::optional<game::InventoryItem> JobDesk::eggIn(const json& req, const World& w, const View& v, json& err) const {
  if (req.contains("slot") || req.contains("item")) return bagItem(req, w, v, err);
  auto bag = v.host ? w.reader().items(*v.host) : std::nullopt;
  if (!bag) return err = socketError("the bag is not readable now"), std::nullopt;
  std::optional<game::InventoryItem> egg;
  for (const auto& i : *bag) {
    if (!w.reader().petEgg(*v.host, i.slot)) continue;
    if (egg) return err = socketError("more than one egg: say which"), std::nullopt;
    egg = i;
  }
  if (!egg) err = socketError("no pet egg in the bag");
  return egg;
}

json JobDesk::startHatch(const json& req, const World& w, const View& v) {
  json err;
  auto item = eggIn(req, w, v, err);
  if (!item || !v.host) return err;
  auto egg = w.reader().petEgg(*v.host, item->slot);
  if (!egg) return socketError("that item is not a pet egg");
  if (!v.character || !v.pets || !v.money) return socketError("the character or its corral is not readable now");
  auto at = nearestOf(facts_.hatchers(), v);
  auto what = facts_.itemJson(item->tid, 1);
  what.update({{"bag_slot", item->slot},
               {"needs_level", egg->level},
               {"level", v.character->level},
               {"cost", egg->cost},
               {"gold", *v.money},
               {"corral", {{"slots", v.pets->capacity}, {"used", v.pets->taken.size()}}}});
  if (at)
    what["npc"] = {{"npc", at->npc},
                   {"name", facts_.npcName(at->npc)},
                   {"map", mapPoint(at->at.x, at->at.z)},
                   {"distance_m", std::round(at->distanceM)}};
  auto missing = hatchBlocks(*egg, *v.character, *v.pets, *v.money);
  if (!at) missing.push_back("npc_in_reach");
  if (!missing.empty()) what["missing"] = missing;
  if (req.value("dry_run", false)) return {{"type", "dry_run"}, {"what", what}};
  if (!at || !missing.empty()) {
    auto e = socketError("it cannot be hatched now");
    e.update({{"missing", missing}, {"what", what}});
    return e;
  }
  open("hatch", std::move(what), v);
  kit_.nav().allowTeleports(false);
  hatch_ = Hatch{item->tid, v.pets->taken};
  features::NpcRequest ask{features::NpcRequest::Kind::Hatch, item->tid};
  ask.bagSlot = item->slot;
  visit_.start({at->npc, {at->at.x, at->at.y, at->at.z}, ask}, static_cast<int>(v.pets->taken.size()), v.canFly);
  return opened();
}

void JobDesk::tickHatch(const View& v) {
  using State = features::NpcVisit::State;
  if (!hatch_ || !v.host || !v.pets) return;
  auto st = visit_.tick({v.host->position, v.motion}, v.move, v.npcs, static_cast<int>(v.pets->taken.size()));
  if (st == State::Failed) return close("failed", std::string(visit_.reason()));
  if (st != State::Done) return setPaused(st == State::Paused, visit_.reason());
  job_.result = {{"hatched", facts_.itemJson(hatch_->egg, 1)}};
  for (int slot : v.pets->taken)
    if (std::find(hatch_->had.begin(), hatch_->had.end(), slot) == hatch_->had.end()) job_.result["corral_slot"] = slot;
  if (v.money && money_) job_.result.update({{"gold", *v.money}, {"gold_spent", *money_ - *v.money}});
  close("done", "");
}

}  // namespace tcg::daemon
