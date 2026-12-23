#include "apps/daemon/world.h"

#include <iostream>

namespace tcg::daemon {

using nlohmann::json;

void World::refresh(std::optional<int> pid, const platform::Clock& clock) {
  int error = 0;
  if (pid && (!memory || pid_ != *pid)) {
    auto process = std::make_shared<platform::ProcMemory>(*pid);
    error = process->error();
    memory = std::move(process);
    pid_ = *pid;
  }
  if (!pid) memory.reset();
  readAll();
  if (!memory || memory->ok()) return;
  if (clock.monoMs() > memoryWarnMs_) {
    std::cerr << "memory of pid " << pid_ << " not readable (errno " << error
              << "); is the Client a descendant of tcgd or ptrace_scope=0?\n";
    memoryWarnMs_ = clock.monoMs() + 600'000;
  }
  memory.reset();
}

void World::readAll() {
  view = {};
  vitals.reset();
  character.reset();
  inventory.reset();
  memoryOk = false;
  if (!memory || !memory->ok()) return;
  game::GameReader r(*memory);
  view.host = r.host();
  if (!view.host) return;
  view.action = r.action(*view.host);
  view.mines = r.mines(*view.host);
  view.motion = r.motion(*view.host);
  vitals = r.vitals(*view.host);
  if (vitals) {
    view.hp = vitals->hp;
    view.maxHp = vitals->maxHp;
  }
  character = r.character(*view.host);
  inventory = r.inventory(*view.host);
  memoryOk = true;
}

void World::describeParty(json& j) const {
  const auto* h = host();
  if (!h) return;
  if (character) j["player"] = {{"id", character->id}, {"name", reader().playerName(character->id)}};
  if (auto party = reader().party(*h)) {
    json members = json::array();
    for (const auto& m : party->members) members.push_back({{"id", m.id}, {"name", m.name}});
    j["team"] = {{"leader", party->leader}, {"members", std::move(members)}};
  }
  if (auto invites = reader().partyInvites()) {
    json list = json::array();
    for (const auto& i : *invites) list.push_back({{"from", i.from}, {"name", reader().playerName(i.from)}, {"seq", i.sequence}});
    j["team_invites"] = std::move(list);
  }
}

void World::describe(json& j) const {
  j["memory_ok"] = memoryOk;
  j["executor_alive"] = exec.has_value();
  j["executor_last"] = exec ? json{{"seq", exec->lastDone}, {"error", exec->lastError}, {"result", exec->lastResult}} : json();
  if (view.host) j["position"] = {view.host->position.x, view.host->position.y, view.host->position.z};
  if (view.action) j["action"] = static_cast<int>(view.action->kind);
  if (view.mines) j["mines_visible"] = view.mines->size();
  if (character)
    j["character"] = {{"level", character->level},
                      {"exp", character->exp},
                      {"points", character->unspentPoints},
                      {"vit", character->vit},
                      {"int", character->intel},
                      {"str", character->str},
                      {"agi", character->agi},
                      {"target", character->selectedTarget}};
  if (view.host) j["pointers"] = {{"host", view.host->host}, {"world", view.host->world}};
  if (vitals)
    j["vitals"] = {
        {"hp", vitals->hp}, {"max_hp", vitals->maxHp}, {"mp", vitals->mp}, {"max_mp", vitals->maxMp}, {"dead", vitals->dead}};
  if (inventory) j["inventory"] = {{"capacity", inventory->capacity}, {"free", inventory->free}};
  if (const auto* h = host())
    if (auto m = reader().mount(*h))
      j["mount"] = {{"riding", m->ridden}, {"slot", m->slot},       {"name", m->name},     {"species", m->species},
                    {"level", m->level},   {"loyalty", m->loyalty}, {"hunger", m->hunger}, {"alive", m->alive}};
  describeParty(j);
  // For the Route UI (scripts/route-ui): flight state and other players in view.
  if (view.motion) j["motion"] = {{"mode", view.motion->mode}, {"env", view.motion->env}, {"ground", view.motion->groundHeight}};
  if (const auto* h = host())
    if (auto ps = reader().players(*h)) {
      json pl = json::array();
      for (auto& p : *ps) pl.push_back({p.position.x, p.position.z});
      j["players"] = std::move(pl);
    }
}

}  // namespace tcg::daemon
