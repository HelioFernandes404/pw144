#include "features/tk.h"

#include "observability/events.h"  // generated

#include <algorithm>
#include <cmath>
#include <map>

namespace tcg::features {

namespace ev = tcg::events;

const std::vector<TkTier>& tkTiers() {
  // re/notes/tk.md. 70-74 is the one being validated live. Envoy 14335 serves 60-79 with sell
  // list 14344 (tokens 14309..14317 at indices 0..8) [data]. 80-94 (envoy 14347): its sell list
  // was not decoded, the index is a hypothesis. 95+ (two roots, 8820/8821) is left out.
  static const std::vector<TkTier> tiers{
      {"60-64", 60, 64, 8798, 14309, 14335, 0, 12000},
      {"65-69", 65, 69, 8814, 14310, 14335, 1, 14000},
      {"70-74",
       70,
       74,
       8815,
       14311,
       14335,
       2,
       16000,
       42871,
       9426,
       {{8837, 7008}, {8838, 7059}, {8839, 7048}, {8840, 7043}, {8841, 7054}}},
      {"75-79", 75, 79, 8816, 14312, 14335, 3, 18000},
      {"80-84", 80, 84, 8817, 14313, 14347, 4, 20000},
      {"85-89", 85, 89, 8818, 14314, 14347, 5, 22000},
      {"90-94", 90, 94, 8819, 14315, 14347, 6, 24000},
  };
  return tiers;
}

std::set<std::uint32_t> tkRoots() {
  std::set<std::uint32_t> r{8820, 8821};
  for (const auto& t : tkTiers()) r.insert(t.root);
  return r;
}

const char* TkStep::kindName(Kind k) {
  switch (k) {
    case Kind::Buy: return "buy";
    case Kind::Accept: return "accept";
    case Kind::Box: return "box";
    case Kind::Hunt: return "hunt";
    case Kind::Wait: return "wait";
    case Kind::Return: return "return";
    case Kind::Closing: return "closing";
    case Kind::Stop: return "stop";
  }
  return "?";
}

std::string TkStep::key() const { return std::string(kindName(kind)) + ":" + std::to_string(task) + ":" + reason; }

namespace {

int countOf(std::uint32_t tid, const std::vector<game::InventoryItem>* items) {
  int n = 0;
  if (items)
    for (const auto& it : *items)
      if (it.tid == tid) n += it.count;
  return n;
}

TkStep stopStep(std::string reason, const TkTier* tier = nullptr) {
  TkStep s;
  s.kind = TkStep::Kind::Stop;
  s.reason = std::move(reason);
  s.tier = tier;
  return s;
}

const TkTier* tierOfRoot(std::uint32_t id) {
  for (const auto& t : tkTiers())
    if (t.root == id) return &t;
  return nullptr;
}

bool descendsFrom(const std::vector<game::ActiveQuest>& list, int i, int root) {
  for (int p = list[static_cast<std::size_t>(i)].parent, guard = 0; p >= 0 && guard < 8; ++guard) {
    if (p == root) return true;
    if (static_cast<std::size_t>(p) >= list.size()) return false;
    p = list[static_cast<std::size_t>(p)].parent;
  }
  return false;
}

int killsOf(const game::ActiveQuest& q) {
  int n = 0;
  for (const auto& m : q.monsters) n += m.killed;
  return n;
}

// Order of the parts inside one container: box, kills, talk, then the wait/turn-in.
int priority(int method) {
  switch (method) {
    case 2: return 0;
    case 1: return 1;
    case 3: return 2;
    case 5: return 3;
    default: return 4;
  }
}

TkStep rootStep(const TkFacts& f, const TkConfig& c, const std::vector<game::ActiveQuest>& list, int r) {
  const TkTier* tier = tierOfRoot(list[static_cast<std::size_t>(r)].id);
  // Units of work: every container under the root (method 0), or the root itself when its parts
  // hang straight from it. A unit's parts are its active leaves.
  std::map<int, std::vector<int>> units;  // container index -> leaf indices, list order
  for (int i = 0; i < static_cast<int>(list.size()); ++i) {
    if (!descendsFrom(list, i, r)) continue;
    const auto& q = list[static_cast<std::size_t>(i)];
    if (q.method == 0) {
      units[i];  // a container, maybe with no active part left (closing)
    } else {
      units[q.parent].push_back(i);
    }
  }
  if (units.empty()) {  // every part is gone, the root should close by itself
    TkStep s;
    s.kind = TkStep::Kind::Closing;
    s.tier = tier;
    s.task = list[static_cast<std::size_t>(r)].id;
    return s;
  }
  // The container with the most progress (fewest parts left, then most kills); ties: list order.
  // Decision 4 of docs/design/phase-0.8-tk.md stays open until the live check.
  std::size_t maxParts = 0;
  for (const auto& [u, leaves] : units) maxParts = std::max(maxParts, leaves.size());
  int best = -1;
  long long bestScore = -1;
  for (const auto& [u, leaves] : units) {
    long long score = static_cast<long long>(maxParts - leaves.size()) * 1'000'000;
    for (int i : leaves) score += killsOf(list[static_cast<std::size_t>(i)]);
    if (score > bestScore) best = u, bestScore = score;
  }
  auto leaves = units[best];
  std::stable_sort(leaves.begin(), leaves.end(), [&](int a, int b) {
    return priority(list[static_cast<std::size_t>(a)].method) < priority(list[static_cast<std::size_t>(b)].method);
  });
  TkStep s;
  s.tier = tier;
  if (leaves.empty()) {
    s.kind = TkStep::Kind::Closing;
    s.task = list[static_cast<std::size_t>(best)].id;
    return s;
  }
  const auto& q = list[static_cast<std::size_t>(leaves.front())];
  s.task = q.id;
  s.npc = q.deliverNpc;
  s.method = q.method;
  bool done = QuestEngine::complete(q, f.items, f.nowUnix);
  switch (q.method) {
    case 2:
      if (!done) return stopStep("box_missing", tier);
      s.kind = q.deliverNpc ? TkStep::Kind::Box : TkStep::Kind::Closing;
      return s;
    case 1:
      if (!done) {
        s.kind = TkStep::Kind::Hunt;
        for (const auto& m : q.monsters)
          if (m.killed < m.wanted) s.tids.insert(m.tid);
        s.killed = killsOf(q);
        if (s.tids.empty()) return stopStep("unknown_step:kill_items", tier);  // drop-item kills: not TK
        return s;
      }
      s.kind = q.deliverNpc ? TkStep::Kind::Return : TkStep::Kind::Closing;
      return s;
    case 3:
      if (!q.deliverNpc) return stopStep("unknown_step:3", tier);
      s.kind = TkStep::Kind::Return;
      return s;
    case 5: {
      // An unknown accept time (0) is tried at once: a refusal is retried for waitReturnCapMs.
      bool ready = q.waitSeconds <= 0 || q.acceptTime <= 0 || f.nowUnix >= q.acceptTime + q.waitSeconds + c.waitMarginS;
      if (!q.deliverNpc)
        s.kind = TkStep::Kind::Closing;  // closes by itself once the time is up
      else
        s.kind = ready ? TkStep::Kind::Return : TkStep::Kind::Wait;
      return s;
    }
    default: return stopStep("unknown_step:" + std::to_string(q.method), tier);
  }
}

}  // namespace

std::uint32_t chooseVariant(const TkTier& tier, const TkConfig& c) {
  if (tier.variants.empty()) return tier.root;
  for (const auto& v : tier.variants)
    if (v.monster == c.variant) return v.container;
  // The monster spawn nearest the box NPC (the box comes first, the kills right after); ties: list order.
  const auto box = c.npcSpawns.find(tier.boxNpc);
  std::uint32_t best = tier.variants.front().container;
  double bestD = 1e18;
  for (const auto& v : tier.variants) {
    auto mob = c.mobSpawns.find(v.monster);
    if (box == c.npcSpawns.end() || mob == c.mobSpawns.end()) continue;
    for (const auto& b : box->second)
      for (const auto& m : mob->second)
        if (double d = std::hypot(b.x - m.x, b.z - m.z); d < bestD) bestD = d, best = v.container;
  }
  return best;
}

TkStep decideTk(const TkFacts& f, const TkConfig& c) {
  if (f.deathsThisCycle >= c.maxDeaths) return stopStep("too_many_deaths");
  if (f.active) {
    const auto& list = *f.active;
    for (int i = 0; i < static_cast<int>(list.size()); ++i)
      if (list[static_cast<std::size_t>(i)].parent < 0 && tierOfRoot(list[static_cast<std::size_t>(i)].id))
        return rootStep(f, c, list, i);  // an active TK is finished first, whatever the level now
  }
  const TkTier* tier = nullptr;
  for (const auto& t : tkTiers())
    if (c.tiers.contains(t.name) && f.level >= t.levelMin && f.level <= t.levelMax) tier = &t;
  if (!tier) return stopStep("tier_exit");
  if (c.maxCycles > 0 && f.cyclesDone >= c.maxCycles) return stopStep("max_cycles", tier);
  TkStep s;
  s.tier = tier;
  s.npc = tier->envoy;
  if (countOf(tier->token, f.items) >= 1) {
    s.kind = TkStep::Kind::Accept;
    s.task = chooseVariant(*tier, c);
    return s;
  }
  if (f.money < tier->price + c.moneyMargin) return stopStep("no_money", tier);
  s.kind = TkStep::Kind::Buy;
  s.task = tier->token;
  return s;
}

// ---------------------------------------------------------------- engine

namespace {
double dist(const platform::Vec3& a, const QuestPoint& p) { return std::hypot(a.x - p.x, a.z - p.z); }
}  // namespace

TkEngine::TkEngine(TkConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
    : c_(std::move(config)), exec_(executor), bus_(bus), clock_(clock) {}

void TkEngine::start(int level) {
  if (running_) return;
  running_ = true;
  stopReason_.clear();
  step_ = TkStep{};
  step_.reason = "start";  // differs from any decided step: the first tick begins one
  cycles_ = deaths_ = 0;
  rootActive_ = false;
  cycleStartMs_ = exitMs_ = -1;
  cycleTier_ = nullptr;
  buyMoney_ = -1;
  wasDead_ = false;
  hunt_.reset();
  std::string tiers;
  for (const auto& t : c_.tiers) tiers += (tiers.empty() ? "" : ",") + t;
  bus_.emit(ev::TkStarted{level, tiers});
}

void TkEngine::stop(const std::string& reason) {
  if (!running_) return;
  if (sub_ == Sub::Hello || sub_ == Sub::Serving) closeDialog();
  cancelNav();
  running_ = false;
  stopReason_ = reason;
  hunt_.reset();
  bus_.emit(ev::TkStopped{reason, cycles_});
}

nlohmann::json TkEngine::status() const {
  nlohmann::json j{{"running", running_}, {"step", running_ ? TkStep::kindName(step_.kind) : "stopped"},
                   {"task", step_.task},  {"npc_tid", step_.npc},
                   {"attempt", attempt_}, {"cycles", cycles_},
                   {"deaths", deaths_}};
  if (step_.tier) j["tier"] = step_.tier->name;
  if (!running_ && !stopReason_.empty()) j["stopped"] = stopReason_;
  if (hunt_ && step_.kind == TkStep::Kind::Hunt) j["hunt"] = {{"x", hunt_->x}, {"z", hunt_->z}, {"killed", step_.killed}};
  return j;
}

void TkEngine::cancelNav() {
  if (c_.nav && navUsed_) c_.nav->cancel();
  navUsed_ = false;
}

void TkEngine::closeDialog() { exec_.dialogCommand(kNpcDialog, "IDCANCEL"); }

std::optional<QuestPoint> TkEngine::nearest(const std::vector<QuestPoint>& pts, const platform::Vec3& from) const {
  std::optional<QuestPoint> best;
  for (const auto& p : pts)
    if (!best || dist(from, p) < dist(from, *best)) best = p;
  return best;
}

void TkEngine::begin(const TkStep& s, const TkView& v) {
  if (!v.host) return;
  if (sub_ == Sub::Hello || sub_ == Sub::Serving) closeDialog();
  cancelNav();
  auto now = clock_.monoMs();
  bool sameReturn = s.kind == TkStep::Kind::Return && step_.key() == s.key();
  step_ = s;
  stepMs_ = subMs_ = now;
  serviceTry_ = 0;
  airHops_ = 0;
  approachBest_ = -1;
  standMs_ = -1;
  lastMoveMs_ = 0;
  if (!sameReturn) firstReturnMs_ = -1;
  hunt_.reset();
  std::string detail;
  const auto& here = v.host->position;
  if (s.kind == TkStep::Kind::Hunt) {
    sub_ = Sub::Hunting;
    huntOrder_.clear();
    for (auto tid : s.tids)
      if (auto it = c_.mobSpawns.find(tid); it != c_.mobSpawns.end())
        huntOrder_.insert(huntOrder_.end(), it->second.begin(), it->second.end());
    std::stable_sort(huntOrder_.begin(), huntOrder_.end(), [&](const auto& a, const auto& b) {
      auto da = dist(here, a), db = dist(here, b);
      return da != db ? da < db : (a.x != b.x ? a.x < b.x : a.z < b.z);
    });
    if (huntOrder_.empty()) return stop("unknown_step:no_spawn");
    huntSpawn_ = 0;
    huntKilled_ = s.killed;
    huntProgressMs_ = huntSpawnMs_ = now;
    const auto& p = huntOrder_.front();
    hunt_ = HuntRequest{s.task, p.x, p.z, c_.huntRadiusM, s.tids};
    detail = "x=" + std::to_string(static_cast<int>(p.x)) + " z=" + std::to_string(static_cast<int>(p.z));
  } else if (s.kind == TkStep::Kind::Closing) {
    sub_ = Sub::Closing;
  } else {
    auto it = c_.npcSpawns.find(s.npc);
    auto p = it == c_.npcSpawns.end() ? std::nullopt : nearest(it->second, here);
    if (!p) return stop("unknown_step:no_npc_spawn");
    dest_ = *p;
    sub_ = Sub::Travel;
    detail = "x=" + std::to_string(static_cast<int>(p->x)) + " z=" + std::to_string(static_cast<int>(p->z)) +
             " d=" + std::to_string(static_cast<int>(dist(here, *p)));
  }
  bus_.emit(ev::TkStep{TkStep::kindName(s.kind), s.task, s.npc, attempt_ + 1, detail});
}

void TkEngine::fail(const std::string& why, const TkView& v) {
  if (++attempt_ >= 2) return stop(std::string("step_timeout:") + TkStep::kindName(step_.kind));
  bus_.emit(ev::TkStep{TkStep::kindName(step_.kind), step_.task, step_.npc, attempt_ + 1, "retry: " + why});
  auto s = step_;
  step_.reason = "retry";  // force begin() to treat it as new
  begin(s, v);
}

void TkEngine::travel(const TkView& v) {
  if (!v.host) return;
  auto now = clock_.monoMs();
  const auto& here = v.host->position;
  if (dist(here, dest_) <= c_.approachM) {
    cancelNav();
    sub_ = Sub::Approach;
    approachBest_ = -1;
    subMs_ = now;
    return;
  }
  if (now - subMs_ > c_.travelTimeoutMs) return fail("travel_timeout", v);
  if (c_.nav) {
    if (!navUsed_) {
      c_.nav->go(dest_.x, dest_.z, "tk", here);
      navUsed_ = true;
    }
    auto st = c_.nav->tick({here, v.motion});
    if (st == Navigator::Status::Failed) {
      navUsed_ = false;
      return fail("nav_failed", v);
    }
    if (st == Navigator::Status::Arrived) {
      navUsed_ = false;
      sub_ = Sub::Approach;
      approachBest_ = -1;
      subMs_ = now;
    }
    return;
  }
  if (now - lastMoveMs_ >= c_.moveReissueMs) {
    exec_.moveTo({dest_.x, dest_.y, dest_.z});
    lastMoveMs_ = now;
  }
}

void TkEngine::approach(const TkView& v) {
  if (!v.host) return;
  auto now = clock_.monoMs();
  const auto& here = v.host->position;
  if (now - subMs_ > 90'000) return fail("approach_timeout", v);
  const game::ServiceNpc* npc = nullptr;
  if (v.npcs)
    for (const auto& n : *v.npcs)
      if (n.tid == step_.npc && game::distance2d(n.position, here) <= 40 &&
          (!npc || game::distance2d(n.position, here) < game::distance2d(npc->position, here)))
        npc = &n;
  // coord_data's spot is approximate: walk to where the NPC really stands.
  QuestPoint target = npc ? QuestPoint{npc->position.x, npc->position.y, npc->position.z} : dest_;
  double d = dist(here, target);
  // On a roof, behind a fence, on a ledge: walking does not get there. Hop over by air.
  bool other = npc && std::abs(here.y - target.y) > c_.approachMaxDyM;
  if (d > c_.npcRangeM || other) {
    standMs_ = -1;
    if (approachBest_ < 0 || d < approachBest_ - 1) approachBest_ = d, approachProgressMs_ = now;
    if ((other || now - approachProgressMs_ > c_.approachStallMs) && c_.nav) {
      if (airHops_ >= c_.airHops) return fail("approach_stuck", v);
      ++airHops_;
      c_.nav->go(target.x, target.z, "tk", here, true, c_.hopArriveM, npc ? target.y + c_.hopAboveNpcM : 0);
      navUsed_ = true;
      sub_ = Sub::AirHop;
      subMs_ = now;
      bus_.emit(ev::TkStep{TkStep::kindName(step_.kind), step_.task, step_.npc, attempt_ + 1,
                           std::string("air hop: ") + (other ? "height" : "no_progress")});
      return;
    }
    if (now - lastMoveMs_ >= c_.moveReissueMs) {
      exec_.moveTo({target.x, here.y, target.z});
      lastMoveMs_ = now;
    }
    return;
  }
  if (!npc) return fail("npc_not_found", v);
  if (step_.kind == TkStep::Kind::Wait) {  // stand by the envoy until the timer runs out
    sub_ = Sub::Stand;
    subMs_ = now;
    return;
  }
  // Stand still before the hello: one sent while moving gets the session's services ignored.
  if (standMs_ < 0 || game::distance2d(here, standPos_) > 0.2) {
    standPos_ = here;
    standMs_ = now;
  }
  if (now - standMs_ < c_.settleMs) return;
  ++serviceTry_;
  if (!exec_.npcHello(npc->id)) return fail("hello_failed", v);
  sub_ = Sub::Hello;
  subMs_ = now;
}

void TkEngine::airHop(const TkView& v) {
  if (!v.host) return;
  auto now = clock_.monoMs();
  if (now - subMs_ > c_.airHopTimeoutMs) return fail("air_hop_timeout", v);
  auto st = c_.nav->tick({v.host->position, v.motion});
  if (st == Navigator::Status::Failed) {
    navUsed_ = false;
    return fail("air_hop_failed", v);
  }
  if (st != Navigator::Status::Arrived) return;
  navUsed_ = false;
  sub_ = Sub::Approach;
  approachBest_ = -1;
  subMs_ = now;
}

void TkEngine::service(const TkView& v) {
  auto now = clock_.monoMs();
  if (sub_ == Sub::Hello) {
    if (now - subMs_ < c_.helloGapMs) return;
    bool ok = false;
    switch (step_.kind) {
      case TkStep::Kind::Buy: ok = exec_.npcBuy(step_.task, c_.shopIndex.value_or(step_.tier->shopIndex), 1); break;
      case TkStep::Kind::Accept: ok = exec_.taskAccept(step_.task); break;
      default: ok = exec_.taskReturn(step_.task, 0); break;
    }
    if (!ok) return fail("send_failed", v);
    if (step_.kind == TkStep::Kind::Buy && v.money) buyMoney_ = *v.money;
    sub_ = Sub::Serving;
    sentMs_ = now;
    return;
  }
  // Serving: success shows as a new decided step (token in the pack, Task active / gone).
  if (now - sentMs_ <= c_.replyTimeoutMs) return;
  closeDialog();
  // Coins went but no token came: another item was bought (shop index base). Never buy again.
  if (step_.kind == TkStep::Kind::Buy && v.money && buyMoney_ >= 0 && *v.money < buyMoney_) return stop("buy_mismatch");
  if (serviceTry_ < c_.serviceTries) {  // no answer: talk again, standing still
    sub_ = Sub::Approach;
    approachBest_ = -1;
    subMs_ = now;
    standMs_ = -1;
    return;
  }
  if (step_.kind == TkStep::Kind::Return && step_.method == 5) {
    // The server's timer may be longer than the data's (60 min text vs 1200 s): "not yet".
    if (firstReturnMs_ < 0) firstReturnMs_ = now;
    if (now - firstReturnMs_ > c_.waitReturnCapMs) return fail("return_refused", v);
    sub_ = Sub::Stand;
    subMs_ = now;
    return;
  }
  fail(std::string(TkStep::kindName(step_.kind)) + "_refused", v);
}

void TkEngine::huntTick(const TkView& v) {
  if (!v.host) return;
  auto now = clock_.monoMs();
  if (!hunt_) return;
  hunt_->tids = step_.tids;
  if (step_.killed != huntKilled_) {
    huntKilled_ = step_.killed;
    huntProgressMs_ = huntSpawnMs_ = now;
  }
  if (now - huntProgressMs_ > c_.huntStallMs) return fail("hunt_stalled", v);
  const auto& cur = huntOrder_[huntSpawn_];
  bool there = dist(v.host->position, cur) <= c_.huntRadiusM;
  if (!there) huntSpawnMs_ = now;  // the rotation counts from the arrival
  if (there && now - huntSpawnMs_ > c_.huntRotateMs) {
    // The next spawn in the fixed order that is not the same spot.
    for (std::size_t k = 1; k <= huntOrder_.size(); ++k) {
      auto i = (huntSpawn_ + k) % huntOrder_.size();
      const auto& p = huntOrder_[i];
      if (std::hypot(p.x - cur.x, p.z - cur.z) > c_.huntRadiusM || k == huntOrder_.size()) {
        huntSpawn_ = i;
        break;
      }
    }
    const auto& p = huntOrder_[huntSpawn_];
    hunt_->x = p.x;
    hunt_->z = p.z;
    huntSpawnMs_ = now;
    bus_.emit(
        ev::TkStep{"hunt", step_.task, 0, attempt_ + 1,
                   "next spawn x=" + std::to_string(static_cast<int>(p.x)) + " z=" + std::to_string(static_cast<int>(p.z))});
  }
}

void TkEngine::tick(const TkView& v) {
  if (!running_ || paused_) return;
  if (!v.host || !v.character || !v.active || !v.items || !v.money) return;
  auto now = clock_.monoMs();
  if (v.dead) {
    if (!wasDead_) {
      wasDead_ = true;
      ++deaths_;
      cancelNav();
    }
    return;  // HostMonitor revives in town
  }
  bool revived = wasDead_;
  wasDead_ = false;

  // Cycle bookkeeping: the root entering / leaving the active list.
  const auto roots = tkRoots();
  std::uint32_t rootNow = 0;
  for (const auto& q : *v.active)
    if (q.parent < 0 && roots.contains(q.id)) rootNow = q.id;
  if (rootActive_ && !rootNow && exitMs_ < 0) exitMs_ = now;
  if (exitMs_ >= 0) {
    // Left the list: done only if the reward came (a failed or dropped root gives nothing).
    bool rewarded = !cycleTier_ || !cycleTier_->reward || countOf(cycleTier_->reward, &*v.items) > rewardStart_;
    if (!rewarded && now - exitMs_ <= 15'000) return;  // the reward may land a little later
    exitMs_ = -1;
    rootActive_ = false;
    if (!rewarded) return stop("cycle_failed");
    ++cycles_;
    int expGain = v.character->level == cycleLevel_ ? v.character->exp - cycleExp_ : -1;
    auto dur = cycleStartMs_ >= 0 ? static_cast<int>((now - cycleStartMs_) / 1000) : -1;
    bus_.emit(ev::TkCycleDone{tierName_, cycles_, dur, v.character->level, expGain, cycleMoney_ - *v.money});
    deaths_ = 0;
    cycleStartMs_ = now;  // the next cycle starts here
    cycleLevel_ = v.character->level;
    cycleExp_ = v.character->exp;
    cycleMoney_ = *v.money;
  }
  if (!rootActive_ && rootNow) {
    cycleTier_ = tierOfRoot(rootNow);
    tierName_ = cycleTier_ ? cycleTier_->name : std::to_string(rootNow);
    if (cycleTier_ && cycleTier_->reward) rewardStart_ = countOf(cycleTier_->reward, &*v.items);
    int containers = 0;
    for (const auto& q : *v.active) containers += q.method == 0 && q.parent >= 0;
    if (step_.kind == TkStep::Kind::Accept) bus_.emit(ev::TkAccepted{tierName_, rootNow, containers});
  }
  if (cycleStartMs_ < 0) {  // first tick: before a buy, or resumed mid-cycle
    cycleStartMs_ = now;
    cycleLevel_ = v.character->level;
    cycleExp_ = v.character->exp;
    cycleMoney_ = *v.money;
  }
  rootActive_ = rootNow != 0;

  TkFacts f{v.character->level, *v.money, &*v.active, &*v.items, clock_.epochMs() / 1000, cycles_, deaths_};
  auto s = decideTk(f, c_);
  if (s.kind == TkStep::Kind::Stop) return stop(s.reason);
  if (s.key() != step_.key()) {
    if (step_.kind == TkStep::Kind::Buy && s.kind == TkStep::Kind::Accept && step_.tier)
      bus_.emit(ev::TkBought{step_.tier->name, step_.task, step_.npc, *v.money});
    attempt_ = 0;
    return begin(s, v);
  }
  step_.tids = s.tids;
  step_.killed = s.killed;
  if (revived) {  // back in town: the same step, from here
    auto cur = step_;
    step_.reason = "revived";
    return begin(cur, v);
  }
  switch (sub_) {
    case Sub::Travel: return travel(v);
    case Sub::Approach: return approach(v);
    case Sub::AirHop: return airHop(v);
    case Sub::Hello:
    case Sub::Serving: return service(v);
    case Sub::Hunting: return huntTick(v);
    case Sub::Stand:
      if (step_.kind == TkStep::Kind::Return && now - subMs_ >= c_.waitReturnRetryMs) {
        serviceTry_ = 0;
        standMs_ = -1;
        sub_ = Sub::Approach;
        approachBest_ = -1;
        approachBest_ = -1;
        subMs_ = now;
      }
      return;
    case Sub::Closing:
      if (now - stepMs_ > c_.closeTimeoutMs) fail("not_closed", v);
      return;
  }
}

}  // namespace tcg::features
