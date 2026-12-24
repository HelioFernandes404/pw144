// A public quest over and over (tcg quest event), a part of JobDesk: accept at the NPC, hunt what counts
// in the current stage, back to the NPC when nothing is left to hunt, again.
#include "apps/daemon/job_desk.h"

#include <algorithm>
#include <cmath>

namespace tcg::daemon {

namespace ev = tcg::events;
using features::GuidedTrip;
using What = features::PublicStep::What;
using Report = features::QuestEngine::ErrandReport::State;
using nlohmann::json;

namespace {

constexpr double kSpawnRangeM = 260;                                 // the spawns of a stage around the nearest one
constexpr double kSeeM = 90;                                         // a monster this close is gone for
constexpr std::int64_t kRewardMs = 6'000;                            // from the end of a cycle to the reward in the bag
constexpr std::int64_t kRetryMs = 10'000, kRetryMaxMs = 5 * 60'000;  // after a refused accept, doubling

std::map<std::uint32_t, int> bagOf(const std::vector<game::InventoryItem>& items) {
  std::map<std::uint32_t, int> out;
  for (const auto& i : items) out[i.tid] += i.count;
  return out;
}

const game::TaskInfo* infoOf(const features::QuestConfig& c, std::uint32_t id) {
  auto it = std::find_if(c.catalog.begin(), c.catalog.end(), [&](const auto& t) { return t.id == id; });
  return it == c.catalog.end() ? nullptr : &*it;
}

}  // namespace

json JobDesk::startEvent(const json& req, const View& v) {
  if (!quest_.activeOnly()) return socketError("needs [quest] active_only");
  if (!quest_.factsLoaded()) return socketError("the Client has not loaded the Tasks yet");
  if (!v.host || !v.items || !v.active) return socketError("the character is not readable now");
  auto id = req.value("task", 0U);
  const auto* info = infoOf(quest_.config(), id);
  if (!info) return socketError("which Task?");
  if (std::none_of(info->steps.begin(), info->steps.end(), [](const auto& s) { return !s.contributors.empty(); }))
    return socketError("not a public quest: no stage of it counts contribution");
  int cycles = req.value("cycles", 0);
  if (cycles < 0) return socketError("cycles must be 0 (no end) or more");
  Event e;
  if (auto at = req.find("at"); at != req.end()) {
    if (!at->is_array() || at->size() != 2 || !(*at)[0].is_number() || !(*at)[1].is_number())
      return socketError("at must be [x, z], map coordinates");
    e.at = {((*at)[0].get<double>() - 400) * 10, ((*at)[1].get<double>() - 550) * 10};
  }
  auto pick = req.value("pick", std::string{"near"});
  if (pick != "near" && pick != "points") return socketError("pick must be near or points");
  e.byPoints = pick == "points";
  e.task = id;
  e.cycles = cycles;
  e.startMs = s_.clock.monoMs();
  e.bag = bagOf(*v.items);
  open("event", {{"task", id}, {"name", info->name}, {"cycles", cycles}}, v);
  event_ = std::move(e);
  return opened();
}

void JobDesk::tickEvent(const View& v) {
  if (!event_ || !v.active || !v.items) return;
  auto& e = *event_;
  auto step = features::publicStep(e.task, infoOf(quest_.config(), e.task), *v.active, v.publicQuest);
  if (e.inside && step.what == What::Accept) leaveCycle();
  if (e.leftMs >= 0 && s_.clock.monoMs() - e.leftMs >= kRewardMs) {
    json gained = json::array();
    auto now = bagOf(*v.items);
    for (const auto& [tid, n] : now)
      if (int more = n - (e.bag.contains(tid) ? e.bag.at(tid) : 0); more > 0) gained.push_back(facts_.itemJson(tid, more));
    e.last = {{"points", e.points}, {"class_rank", e.classRank}, {"gained", gained}};
    s_.bus.emit(ev::PublicQuestCycle{static_cast<int>(e.task), e.done, e.seconds, e.points, e.classRank, gained.dump()});
    e.bag = std::move(now);
    e.leftMs = -1;
    e.points = e.classRank = 0;
    if (e.cycles > 0 && e.done >= e.cycles) return close("done", "");
  }
  if (step.what == What::Accept) {
    acceptEvent(v);
  } else if (step.what != What::Unknown) {
    if (e.accepting) quest_.endErrand();
    if (!e.inside) e.startMs = s_.clock.monoMs();
    e.accepting = false;
    e.inside = true;
    e.refused = 0;
    if (const auto& q = v.publicQuest; q && q->root == e.task) e.points = q->points, e.classRank = q->classRank;
    if (step.stage != e.stage) enterStage(step, v);
    if (step.what == What::Return) standBy(v);
  }
  if (event_)
    job_.result = {{"stage", e.stage},      {"doing", publicStepName(step.what)},
                   {"points", e.points},    {"class_rank", e.classRank},
                   {"cycles_done", e.done}, {"last_cycle", e.last}};
}

// The root left the list: the cycle is over, won or not.
void JobDesk::leaveCycle() {
  if (!event_) return;
  auto& e = *event_;
  e.inside = false;
  e.stage = 0;
  e.hunt.reset();
  ++e.done;
  e.leftMs = s_.clock.monoMs();
  e.seconds = (e.leftMs - e.startMs) / 1000;
}

void JobDesk::acceptEvent(const View& v) {
  if (!event_) return;
  auto& e = *event_;
  auto now = s_.clock.monoMs();
  if (e.cycles > 0 && e.done >= e.cycles) return;  // only the reward is awaited
  if (e.accepting) {
    auto r = quest_.errand();
    if (r.state == Report::Paused || r.state == Report::Running) return setPaused(r.state == Report::Paused, r.reason);
    e.accepting = false;
    if (r.state == Report::Done) return;
    e.nextMs = now + std::min(kRetryMaxMs, kRetryMs << std::min(e.refused, 5));
    ++e.refused;
    job_.reason = "accept: " + r.reason;
    return;
  }
  if (now < e.nextMs) return standBy(v);
  if (trip_.active()) trip_.cancel();
  e.accepting = true;
  quest_.run({features::Errand::Kind::Accept, e.task});
}

void JobDesk::enterStage(const features::PublicStep& step, const View& v) {
  if (!event_) return;
  auto& e = *event_;
  e.stage = step.stage;
  s_.bus.emit(ev::PublicQuestStage{static_cast<int>(e.task), static_cast<int>(step.stage), step.name,
                                   features::publicStepName(step.what), e.points, e.classRank});
  setPaused(false, "");
  if (step.what == What::Return) e.hunt.reset();
  if (step.what != What::Hunt || !v.host) return;  // Stay: what was hunted still defends the character
  if (trip_.active()) trip_.cancel();
  const auto& c = quest_.config();
  std::vector<features::QuestPoint> spawns;
  for (auto tid : step.tids)
    if (auto it = c.mobSpawns.find(tid); it != c.mobSpawns.end())
      spawns.insert(spawns.end(), it->second.begin(), it->second.end());
  auto stops = features::crowdedSpawns(spawns);
  if (stops.empty()) return close("failed", "spawn_unknown");
  if (e.at)
    std::stable_sort(stops.begin(), stops.end(), [&](const auto& a, const auto& b) {
      return std::hypot(a.x - e.at->first, a.z - e.at->second) < std::hypot(b.x - e.at->first, b.z - e.at->second);
    });
  auto first = stops.front();
  e.hunt = features::HuntRequest{0, first.x, first.z, c.huntRadiusM, step.tids, std::move(stops), kSeeM, {}, true};
  if (e.byPoints) e.hunt->points = step.points;
}

// By the NPC until the next cycle.
void JobDesk::standBy(const View& v) {
  if (!event_) return;
  const auto* info = infoOf(quest_.config(), event_->task);
  auto it = info ? quest_.config().npcSpawns.find(info->giverNpc) : quest_.config().npcSpawns.end();
  if (it == quest_.config().npcSpawns.end() || it->second.empty() || !v.host) return;
  const auto& at = it->second.front();
  if (!trip_.active()) {
    if (features::distanceTo(v.host->position, at) <= 6) return;
    trip_.start({at.x, at.y, at.z}, GuidedTrip::Mode::Auto, v.canFly);
  }
  auto st = trip_.tick({v.host->position, v.motion}, v.move);
  setPaused(st == GuidedTrip::State::Paused, trip_.reason());
}

}  // namespace tcg::daemon
