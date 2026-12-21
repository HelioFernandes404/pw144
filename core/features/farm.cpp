#include "features/farm.h"

#include "observability/events.h"  // generated

#include <algorithm>
#include <cmath>

namespace tcg::features {

namespace ev = tcg::events;

FarmEngine::FarmEngine(FarmConfig config, std::unordered_map<std::uint32_t, game::MonsterTemplate> templates,
                       ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock)
    : c_(std::move(config)), templates_(std::move(templates)), exec_(executor), bus_(bus), clock_(clock) {}

const char* FarmEngine::phaseName(Phase p) {
  switch (p) {
    case Phase::Stopped: return "stopped";
    case Phase::Paused: return "paused";
    case Phase::Seeking: return "seeking";
    case Phase::Fighting: return "fighting";
    case Phase::Resting: return "resting";
    case Phase::Returning: return "returning";
    case Phase::Looting: return "looting";
    case Phase::Fleeing: return "fleeing";
    case Phase::Dead: return "dead";
  }
  return "?";
}

void FarmEngine::start(int level) {
  if (phase_ != Phase::Stopped) return;
  phase_ = Phase::Seeking;
  paused_ = false;
  recallHoldUntilMs_ = 0;
  startedMs_ = clock_.monoMs();
  kills_ = 0;
  expTotal_ = 0;
  lastLevel_ = level;
  target_ = 0;
  skipUntil_.clear();
  killSpots_.clear();
  lootIgnored_.clear();
  lootId_ = 0;
  looted_ = 0;
  deathsInRow_ = 0;
  groundCheckedLevel_ = -1;
  killsSinceDeath_ = 0;
  penaltyUntilMs_ = 0;
  bus_.emit(ev::FarmStarted{c_.x, c_.z, c_.radiusM, level});
}

void FarmEngine::stop(const std::string& reason) {
  if (phase_ == Phase::Stopped) return;
  phase_ = Phase::Stopped;
  target_ = 0;
  // Only our own trip: the quest engine may already be walking with the same Navigator.
  if (c_.nav && navUsed_ && c_.nav->purpose() == "farm") c_.nav->cancel();
  navUsed_ = navSwitched_ = false;
  navRetryAtMs_ = 0;
  bus_.emit(ev::FarmStopped{reason, kills_, expTotal_, (clock_.monoMs() - startedMs_) / 1000});
}

void FarmEngine::setPaused(bool paused) { paused_ = paused; }

void FarmEngine::setGround(double x, double z) {
  if (phase_ != Phase::Stopped) return;
  c_.x = x;
  c_.z = z;
  avoidTraps();
}

void FarmEngine::startEscape(const platform::Vec3& p, std::int64_t now) {
  double a = (escapes_++ % 8) * 0.7853981633974483;
  exec_.moveTo(
      {p.x + c_.escapeStepM * static_cast<float>(std::cos(a)), p.y, p.z + c_.escapeStepM * static_cast<float>(std::sin(a))});
  escapeUntilMs_ = now + c_.escapeMs;
  escapeFrom_ = p;
}

void FarmEngine::avoidTraps() {
  // A ground centred next to a spot that walled the character in leads back into it: move the
  // centre away from each such spot until it is clear.
  // The whole hunting circle stays trapRadiusM clear of the spot, not just its centre.
  double clear = std::max<double>(c_.trapClearM, c_.radiusM + c_.trapRadiusM);
  for (const auto& t : traps_) {
    double dx = c_.x - t.x, dz = c_.z - t.z, d = std::hypot(dx, dz);
    if (d >= clear) continue;
    if (d < 1) dx = 1, dz = 0, d = 1;
    c_.x = t.x + dx / d * clear;
    c_.z = t.z + dz / d * clear;
  }
}

void FarmEngine::setTargets(std::set<std::uint32_t> tids) {
  if (phase_ == Phase::Stopped) onlyTids_ = std::move(tids);
}

std::string FarmEngine::nameOf(std::uint32_t tid) const {
  auto it = templates_.find(tid);
  return it == templates_.end() ? std::string() : it->second.name;
}

bool FarmEngine::skipped(std::uint32_t id) const {
  auto it = skipUntil_.find(id);
  return it != skipUntil_.end() && it->second > clock_.monoMs();
}

void FarmEngine::skip(std::uint32_t id, std::uint32_t tid, const std::string& reason, std::int64_t forMs) {
  skipUntil_[id] = clock_.monoMs() + (forMs > 0 ? forMs : c_.skipMs);
  bus_.emit(ev::FarmTargetSkipped{id, tid, reason});
  if (id == target_) target_ = 0;
  phase_ = Phase::Seeking;
}

static double dist2d(const platform::Vec3& a, double x, double z) { return std::hypot(a.x - x, a.z - z); }

bool FarmEngine::usePotion(const FarmView& v) {
  if (!v.vitals) return false;
  const auto& vit = *v.vitals;
  auto now = clock_.monoMs();
  if (vit.maxHp <= 0 || vit.hp * 100.0 >= c_.potionHpPct * vit.maxHp) return false;
  if (now - lastPotionMs_ < c_.potionGapMs || !v.items) return false;
  for (auto tid : c_.hpPotions) {
    for (const auto& it : *v.items) {
      if (it.tid != tid) continue;
      if (!exec_.useItem(it.slot)) return false;
      outOfPotions_ = false;
      lastPotionMs_ = now;
      bus_.emit(ev::FarmPotionUsed{tid, vit.hp, vit.maxHp, it.count - 1});
      return true;
    }
  }
  if (!outOfPotions_) bus_.emit(ev::FarmOutOfPotions{vit.hp, vit.maxHp});  // once; meditation covers it
  outOfPotions_ = true;
  lastPotionMs_ = now;
  return false;
}

std::optional<FarmEngine::Candidate> FarmEngine::best(const FarmView& v, const game::Character& me) const {
  if (!v.monsters || !v.host) return std::nullopt;
  std::optional<Candidate> out;
  for (const auto& m : *v.monsters) {
    if (!m.selectable || skipped(m.id)) continue;
    if (!onlyTids_.empty() && !onlyTids_.contains(m.tid)) continue;
    if (std::any_of(traps_.begin(), traps_.end(), [&](const platform::Vec3& t) {
          return std::hypot(m.position.x - t.x, m.position.z - t.z) <= c_.trapRadiusM;
        }))
      continue;
    if (m.maxHp > 0 && m.hp <= 0) continue;            // dead
    if (m.hasTarget() && m.target != me.id) continue;  // someone else's fight
    int band = c_.maxLevelAbove - (clock_.monoMs() < penaltyUntilMs_ ? 1 : 0);
    if (m.level > me.level + band) continue;
    if (dist2d(m.position, c_.x, c_.z) > c_.radiusM) continue;
    // Courtesy, except for a quest's monster: people camp its only spawn (its own fight is still respected).
    if (onlyTids_.empty() && v.players && std::any_of(v.players->begin(), v.players->end(), [&](const game::OtherPlayer& p) {
          return game::distance2d(p.position, m.position) < c_.playerAvoidM;
        }))
      continue;  // another player farms there
    auto t = templates_.find(m.tid);
    if (t == templates_.end() || t->second.exp <= 0 || t->second.hp <= 0) continue;  // critters, unknown
    double d = game::distance2d(m.position, v.host->position);
    double score = (static_cast<double>(t->second.exp) / t->second.hp) / (1.0 + d / 30.0);
    if (!out || score > out->score) out = Candidate{&m, score, d};
  }
  return out;
}

void FarmEngine::engage(const game::Monster& m, const game::Character& me, const game::HostState& host, bool defending) {
  auto now = clock_.monoMs();
  target_ = m.id;
  targetTid_ = m.tid;
  targetLevel_ = m.level;
  targetPos_ = m.position;
  lastTargetHp_ = 0;
  bestDist_ = game::distance2d(m.position, host.position);
  lastProgressMs_ = now;
  engagedMs_ = lastSelectMs_ = lastAttackMs_ = now;
  selects_ = 1;
  selectedOnce_ = false;
  expAtEngage_ = me.exp;
  exec_.selectTarget(m.id);
  exec_.normalAttack();
  phase_ = Phase::Fighting;
  bus_.emit(ev::FarmTargetChosen{m.id, m.tid, nameOf(m.tid), m.level, game::distance2d(m.position, host.position), defending});
}

void FarmEngine::fight(const FarmView& v, const game::Character& me) {
  if (!v.monsters || !v.host) return;
  auto now = clock_.monoMs();
  const game::Monster* m = nullptr;
  for (const auto& x : *v.monsters)
    if (x.id == target_) m = &x;
  if (m) targetPos_ = m->position;
  // Death: the Client clears the selection and the mob's HP reads 0/0 again (the server only sends
  // HP for the selected target), so a cleared selection with an exp gain is a kill.
  bool died = !m || (m->maxHp > 0 && m->hp <= 0) || (selectedOnce_ && me.selectedTarget != target_ && me.exp > expAtEngage_);
  if (died) {
    if (!selectedOnce_) return skip(target_, targetTid_, "vanished");
    int gain = std::max(0, me.exp - expAtEngage_);
    expTotal_ += gain;
    ++kills_;
    unreachableRow_ = 0;
    if (++killsSinceDeath_ >= c_.killsToClearDeaths) deathsInRow_ = 0;
    bus_.emit(ev::FarmKill{targetTid_, nameOf(targetTid_), targetLevel_, gain, now - engagedMs_});
    killSpots_.push_back({targetPos_, now});
    target_ = 0;
    phase_ = Phase::Seeking;
    return;
  }
  if (me.selectedTarget == target_) {
    selectedOnce_ = true;
  } else if (now - lastSelectMs_ >= c_.selectTimeoutMs) {
    // The Client refuses while the mob's unselectable bit is on (it toggles): wait for it, up to the
    // fight timeout, without spending attempts.
    if (!m->selectable) return;
    if (selects_ >= c_.selectAttempts) return skip(target_, targetTid_, selectedOnce_ ? "lost" : "select_refused");
    ++selects_;
    lastSelectMs_ = lastAttackMs_ = now;
    exec_.selectTarget(target_);
    exec_.normalAttack();
    return;
  }
  // Another player hit it first (it is not at full HP and fights someone else).
  if (m->hasTarget() && m->target != me.id && m->maxHp > 0 && m->hp < m->maxHp) return skip(target_, targetTid_, "taken");
  if (now - engagedMs_ > c_.fightTimeoutMs) return skip(target_, targetTid_, "timeout");
  // Stuck (behind a wall, unreachable spot): no damage dealt and not getting closer.
  double d = game::distance2d(m->position, v.host->position);
  bool damaged = m->maxHp > 0 && lastTargetHp_ > 0 && m->hp < lastTargetHp_;
  if (m->maxHp > 0) lastTargetHp_ = m->hp;
  if (damaged || d < bestDist_ - 1.0) lastProgressMs_ = now;
  bestDist_ = std::min(bestDist_, d);
  if (now - lastProgressMs_ > c_.stuckMs) {
    if (++unreachableRow_ >= c_.unreachableToEscape) {
      // Rocks, crystal spikes: every target is unreachable from here, so step out first.
      unreachableRow_ = 0;
      startEscape(v.host->position, now);
      bus_.emit(ev::FarmTargetSkipped{target_, targetTid_, "escape"});
    }
    return skip(target_, targetTid_, "unreachable", c_.unreachableSkipMs);
  }
  if (me.selectedTarget != target_) return;
  if (v.skills && m->maxHp > 0 && now - lastCastMs_ >= c_.skillGapMs && now >= nextCastMs_) {
    for (int id : rotation(v)) {
      if (exec_.castSkill(id)) {
        lastCastMs_ = lastAttackMs_ = now;
        auto info = c_.skillTable.find(id);
        nextCastMs_ = now + (info != c_.skillTable.end() ? info->second.executeMs : 0);
        return;
      }
    }
  }
  bool idle = v.action && v.action->kind == game::ActionKind::Idle;
  if (idle && now - lastAttackMs_ >= c_.attackReissueMs) {
    lastAttackMs_ = now;
    exec_.normalAttack();
  }
}

void FarmEngine::tick(const FarmView& v) {
  if (phase_ == Phase::Stopped || paused_) return;
  if (!v.host || !v.character || !v.vitals || !v.monsters) return;
  const auto& me = *v.character;
  const auto& vit = *v.vitals;
  if (vit.dead) {
    if (phase_ != Phase::Dead) {
      if (killsSinceDeath_ >= c_.killsToClearDeaths) deathsInRow_ = 0;
      ++deathsInRow_;
      killsSinceDeath_ = 0;
      target_ = 0;
      lootId_ = 0;
      phase_ = Phase::Dead;
      bus_.emit(ev::FarmDied{deathsInRow_, me.level});
      if (deathsInRow_ >= c_.maxDeathsInRow) stop("died_" + std::to_string(deathsInRow_) + "_in_a_row");
    }
    return;  // HostMonitor revives in town
  }
  if (phase_ == Phase::Dead) {
    penaltyUntilMs_ = clock_.monoMs() + c_.deathPenaltyMs;
    bus_.emit(ev::FarmRecovered{vit.hp, c_.maxLevelAbove - 1, c_.deathPenaltyMs / 1000});
    startRest(vit);
    return;
  }
  auto now = clock_.monoMs();
  if (lastLevel_ && me.level > lastLevel_) bus_.emit(ev::FarmLevelUp{me.level});
  lastLevel_ = me.level;
  spendPoints(me);

  usePotion(v);
  if (phase_ == Phase::Fighting) useMpPotion(v);
  watchCrowd(v);

  // Skills and attacks are refused in the air ("status atual"): outside a flight of the Navigator's
  // own, land first and fight on the ground.
  if (v.motion && v.motion->env == 2 && !(c_.nav && c_.nav->flying())) {
    if (now - lastLandMs_ >= c_.landRetryMs) {
      lastLandMs_ = now;
      exec_.stop();
      exec_.land();
    }
    return;
  }

  const game::Monster* attacker = nullptr;
  double attackerD = 1e9;
  int attackers = 0;
  platform::Vec3 attackersAt{};
  for (const auto& m : *v.monsters) {
    if (m.target != me.id || (m.maxHp > 0 && m.hp <= 0)) continue;
    ++attackers;
    attackersAt.x += m.position.x;
    attackersAt.z += m.position.z;
    if (skipped(m.id)) continue;
    double d = game::distance2d(m.position, v.host->position);
    if (d < attackerD) attacker = &m, attackerD = d;
  }
  if (attackers) {
    attackersAt.x /= static_cast<float>(attackers);
    attackersAt.z /= static_cast<float>(attackers);
  }
  bool critical = vit.maxHp > 0 && vit.hp * 100.0 <= c_.fleeHpPct * vit.maxHp;
  if (phase_ != Phase::Fleeing && critical && attackers > 0 && !hasHpPotion(v)) return startFlee(v, attackers, attackersAt);
  if (phase_ == Phase::Fleeing) {
    bool safe = attackers == 0;
    if (safe || now - fleeStartMs_ > c_.fleeMaxMs) {
      bus_.emit(ev::FarmFleeEnded{vit.hp, now - fleeStartMs_, safe ? "safe" : "timeout"});
      return startRest(vit);
    }
    if (now - lastMoveMs_ >= c_.moveReissueMs) {
      lastMoveMs_ = now;
      exec_.moveTo(fleeDest_);
    }
    return;
  }

  if (now < recallHoldUntilMs_) return;  // Portal da Cidade is casting
  switch (phase_) {
    case Phase::Fighting: return fight(v, me);
    case Phase::Resting: {
      bool recovered =
          vit.hp * 100.0 >= c_.restUntilPct * vit.maxHp && (c_.restMpPct <= 0 || vit.mp * 100.0 >= c_.restUntilPct * vit.maxMp);
      if (attacker || recovered) {
        bus_.emit(ev::FarmRestEnded{vit.hp, vit.mp, now - restStartMs_, attacker ? "attacked" : "recovered"});
        if (vit.sitting && !attacker) exec_.sit(false);  // the attack stands up by itself
        phase_ = Phase::Seeking;
        if (attacker) engage(*attacker, me, *v.host, true);
        return;
      }
      if (!vit.sitting && now - lastSitMs_ >= c_.sitRetryMs) {  // the server refuses right after a fight
        lastSitMs_ = now;
        exec_.sit(true);
      }
      return;
    }
    case Phase::Returning: {
      if (attacker) {
        returnProgressMs_ = 0;
        route_.clear();
        return engage(*attacker, me, *v.host, true);
      }
      if (c_.nav && navUsed_ && c_.nav->flying()) {
        // A flight of ours: let the Navigator finish it (straight to the ground, then land).
      } else if (dist2d(v.host->position, c_.x, c_.z) <= c_.radiusM * 0.5) {
        phase_ = Phase::Seeking;
        returnProgressMs_ = 0;
        returnStalls_ = 0;
        route_.clear();
        if (c_.nav && navUsed_) c_.nav->cancel();
        navUsed_ = navSwitched_ = false;
        return;
      }
      if (c_.nav) return navigateBack(v, me, now);
      // Following a walkable route around an obstacle: one waypoint at a time.
      while (routeIdx_ < route_.size() &&
             dist2d(v.host->position, route_[routeIdx_].first, route_[routeIdx_].second) <= c_.waypointM) {
        ++routeIdx_;
        returnProgressMs_ = 0;
      }
      if (routeIdx_ >= route_.size()) route_.clear();
      double tx = route_.empty() ? c_.x : route_[routeIdx_].first, tz = route_.empty() ? c_.z : route_[routeIdx_].second;
      double d = dist2d(v.host->position, tx, tz);
      if (returnProgressMs_ == 0 || d < returnBest_ - 3) returnProgressMs_ = now, returnBest_ = d;
      if (now - returnProgressMs_ > c_.returnStuckMs) {
        // Against a wall on the way back: walk around it on the movemap; else step aside; at last,
        // hunt somewhere near or go back to town.
        returnProgressMs_ = 0;
        ++returnStalls_;
        if (returnStalls_ == 1 && c_.route) {
          route_ = c_.route(v.host->position.x, v.host->position.z, static_cast<float>(c_.x), static_cast<float>(c_.z));
          routeIdx_ = 0;
          if (!route_.empty()) {
            lastMoveMs_ = now - c_.moveReissueMs;
            bus_.emit(ev::FarmTargetSkipped{0, 0, "route"});
            return;
          }
        }
        route_.clear();
        phase_ = Phase::Seeking;
        if (returnStalls_ >= 3) {
          returnStalls_ = 0;
          if (groundNear(v, me)) return;  // the way back is blocked: hunt where we are instead
          exec_.castSkill(c_.recallSkill);
          recallHoldUntilMs_ = now + c_.recallHoldMs;  // any move cancels the cast
          bus_.emit(ev::FarmTargetSkipped{0, 0, "recall"});
          return;
        }
        startEscape(v.host->position, now);
        returnEscape_ = true;  // a wall on the way, not a pit: no trap if it fails
        bus_.emit(ev::FarmTargetSkipped{0, 0, "escape"});
        return;
      }
      if (now - lastMoveMs_ >= c_.moveReissueMs) {
        lastMoveMs_ = now;
        exec_.moveTo({static_cast<float>(tx), v.host->position.y, static_cast<float>(tz)});
      }
      return;
    }
    case Phase::Looting:
      if (attacker) {
        lootId_ = 0;
        return engage(*attacker, me, *v.host, true);
      }
      return loot(v);
    case Phase::Seeking: break;
    default: return;
  }
  if (now < escapeUntilMs_ && !attacker) return;  // walking out of a stuck spot
  if (escapeUntilMs_ > 0 && returnEscape_) {
    escapeUntilMs_ = 0;
    returnEscape_ = false;
  }
  if (escapeUntilMs_ > 0) {
    escapeUntilMs_ = 0;
    const auto& p = v.host->position;
    if (std::hypot(p.x - escapeFrom_.x, p.z - escapeFrom_.z) >= 3) {
      escapeFailures_ = 0;
    } else if (++escapeFailures_ >= 2) {
      // Walled in (a pit among rocks): no walk gets out. Back to town; never hunt near here again.
      escapeFailures_ = 0;
      traps_.push_back(p);
      avoidTraps();
      exec_.castSkill(c_.recallSkill);
      recallHoldUntilMs_ = now + c_.recallHoldMs;  // any move cancels the cast
      bus_.emit(ev::FarmTargetSkipped{0, 0, "recall"});
      return;
    }
  }

  if (attacker) return engage(*attacker, me, *v.host, true);
  if (auto* item = lootCandidate(v)) {
    lootId_ = item->id;
    lootTid_ = item->tid;
    lootStartMs_ = lastPickupMs_ = now;
    exec_.pickup(item->id);
    phase_ = Phase::Looting;
    return;
  }
  if ((c_.restHpPct > 0 && vit.hp * 100.0 <= c_.restHpPct * vit.maxHp) ||
      (c_.restMpPct > 0 && vit.maxMp > 0 && vit.mp * 100.0 < c_.restMpPct * vit.maxMp))
    return startRest(vit);
  if (dist2d(v.host->position, c_.x, c_.z) > c_.radiusM) {
    phase_ = Phase::Returning;
    lastMoveMs_ = now - c_.moveReissueMs;
    return;
  }
  if (changeGround(v, me)) return;
  if (castBuff(v)) return;
  if (auto b = best(v, me)) engage(*b->mob, me, *v.host, false);
}

bool FarmEngine::changeGround(const FarmView& v, const game::Character& me) {
  if (!v.host) return false;
  if (!onlyTids_.empty() || !c_.autoGround || c_.grounds.empty() || groundCheckedLevel_ == me.level) return false;
  groundCheckedLevel_ = me.level;
  // Level of the current ground: the candidate nearest its center.
  const FarmConfig::GroundCandidate* here = nullptr;
  double hd = 1e18;
  for (const auto& g : c_.grounds) {
    double d = dist2d({static_cast<float>(g.x), 0, static_cast<float>(g.z)}, c_.x, c_.z);
    if (d < hd) hd = d, here = &g;
  }
  if (!here || hd > std::max(here->radius, c_.radiusM) + 30) return false;  // unknown ground: leave it
  if (me.level - here->level < c_.groundTooLowBy) return false;
  int band = c_.maxLevelAbove - (clock_.monoMs() < penaltyUntilMs_ ? 1 : 0);
  const FarmConfig::GroundCandidate* best = nullptr;
  double bestScore = 1e18, bestD = 0;
  for (const auto& g : c_.grounds) {
    int rel = g.level - me.level;
    if (rel < 0 || rel > std::min(2, band) || g.points < c_.groundMinPoints) continue;
    double d = dist2d(v.host->position, g.x, g.z);
    if (d > c_.groundMaxDistM || !reachable(v, g)) continue;
    double score = d + (rel == 1 ? 0 : 150);
    if (score < bestScore) bestScore = score, best = &g, bestD = d;
  }
  if (!best) return false;
  c_.x = best->x;
  c_.z = best->z;
  c_.radiusM = std::max(c_.groundMinRadiusM, best->radius + 15);
  avoidTraps();
  bus_.emit(ev::FarmGroundChanged{me.level, best->level, best->name, best->x, best->z, c_.radiusM, bestD});
  phase_ = Phase::Returning;
  lastMoveMs_ = clock_.monoMs() - c_.moveReissueMs;
  return true;
}

void FarmEngine::navigateBack(const FarmView& v, const game::Character& me, std::int64_t now) {
  if (!v.host) return;
  auto& nav = *c_.nav;
  if (now < navRetryAtMs_) return;  // a trip failed: stand a while (hazards learned, maybe a recall)
  if (!navUsed_ && c_.reachable &&
      !c_.reachable(v.host->position.x, v.host->position.z, static_cast<float>(c_.x), static_cast<float>(c_.z))) {
    // The ground is on another island (e.g. the configured one): hunt at the nearest reachable one.
    double save = c_.groundNearM;
    c_.groundNearM = c_.groundMaxDistM;
    bool switched = groundNear(v, me);
    c_.groundNearM = save;
    if (switched) return;
  }
  if (!navUsed_ || navX_ != c_.x || navZ_ != c_.z) {
    nav.go(static_cast<float>(c_.x), static_cast<float>(c_.z), "farm", v.host->position);
    navUsed_ = true;
    navX_ = c_.x;
    navZ_ = c_.z;
  }
  auto st = nav.tick({v.host->position, v.motion});
  if (st == Navigator::Status::Arrived) {
    navUsed_ = false;
    phase_ = Phase::Seeking;
  } else if (st == Navigator::Status::Failed) {
    navUsed_ = false;
    nav.cancel();
    bus_.emit(ev::FarmTargetSkipped{0, 0, "nav_failed"});
    if (!navSwitched_ && groundNear(v, me)) {  // once: hunt somewhere reachable from here
      navSwitched_ = true;
      return;
    }
    navRetryAtMs_ = now + c_.navRetryMs;
  }
}

bool FarmEngine::reachable(const FarmView& v, const FarmConfig::GroundCandidate& g) const {
  if (!v.host) return false;
  return !c_.reachable || c_.reachable(v.host->position.x, v.host->position.z, static_cast<float>(g.x), static_cast<float>(g.z));
}

bool FarmEngine::groundNear(const FarmView& v, const game::Character& me) {
  if (!v.host) return false;
  if (!onlyTids_.empty() || !c_.autoGround) return false;
  int band = std::min(2, c_.maxLevelAbove);
  const FarmConfig::GroundCandidate* best = nullptr;
  double bestD = c_.groundNearM;
  for (const auto& g : c_.grounds) {
    int rel = g.level - me.level;
    if (rel < -c_.groundTooLowBy || rel > band || g.points < c_.groundMinPoints) continue;
    if (dist2d({static_cast<float>(g.x), 0, static_cast<float>(g.z)}, c_.x, c_.z) <= c_.radiusM) continue;  // same ground
    double d = dist2d(v.host->position, g.x, g.z);
    if (d < bestD && reachable(v, g)) bestD = d, best = &g;
  }
  if (!best) return false;
  c_.x = best->x;
  c_.z = best->z;
  c_.radiusM = std::max(c_.groundMinRadiusM, best->radius + 15);
  avoidTraps();
  bus_.emit(ev::FarmGroundChanged{me.level, best->level, best->name, best->x, best->z, c_.radiusM, bestD});
  phase_ = Phase::Returning;
  lastMoveMs_ = clock_.monoMs() - c_.moveReissueMs;
  return true;
}

namespace {
constexpr int venomancer = 3, mercenary = 5;  // class ids (re/data/skills.jsonl cls)
}  // namespace

void FarmEngine::spendPoints(const game::Character& me) {
  if (!c_.autoPoints || me.unspentPoints <= 0) {
    pointsFor_ = -1;
    return;
  }
  auto now = clock_.monoMs();
  if (me.unspentPoints != pointsFor_) pointsFor_ = me.unspentPoints, pointsTries_ = 0;
  if (pointsTries_ > c_.pointsAttempts || (pointsTries_ && now - lastPointsMs_ < c_.pointsRetryMs)) return;
  if (pointsTries_ == c_.pointsAttempts) {  // still unspent after the last send
    ++pointsTries_;
    bus_.emit(ev::FarmPointsFailed{me.level, me.unspentPoints});
    return;
  }
  int target = 0;
  game::PointSplit split;
  if (c_.classId == venomancer) {
    target = std::min(game::strengthTarget(c_.arcaneArmor, me.level, game::armor_essence::venomancer_mask), c_.mageStrCap);
    split = game::mageSplit(me.unspentPoints, me.str, target);
  } else if (c_.classId == mercenary) {
    target = game::strengthTarget(c_.weapons, me.level, c_.classMask);
    split = game::fullDexSplit(me.unspentPoints, me.str, target);
  } else {
    return;  // no rule for this class (or not detected yet)
  }
  if (!exec_.addStatusPoints(0, split.intelligence, split.strength, split.agility)) return;
  lastPointsMs_ = now;
  if (++pointsTries_ == 1) bus_.emit(ev::FarmPointsSpent{me.level, split.strength, split.agility, split.intelligence, target});
}

std::vector<int> FarmEngine::rotation(const FarmView& v) const {
  if (!v.skills) return {};
  if (!c_.combo.empty()) {
    std::vector<int> out;
    int mana = v.vitals ? v.vitals->mp : 0;
    for (int id : c_.combo) {
      auto s = std::find_if(v.skills->begin(), v.skills->end(), [&](const game::Skill& k) { return k.id == id; });
      if (s == v.skills->end() || s->level <= 0 || s->cooldownMs > 0) continue;
      auto it = c_.skillTable.find(id);
      if (it != c_.skillTable.end() && it->second.mp > mana) continue;
      out.push_back(id);
    }
    return out;
  }
  struct C {
    int id, priority, cooldown;
  };
  std::vector<C> cands;
  int mp = v.vitals ? v.vitals->mp : 0;
  for (const auto& s : *v.skills) {
    if (s.cooldownMs > 0 || s.level <= 0) continue;
    if (std::find(c_.excludeSkills.begin(), c_.excludeSkills.end(), s.id) != c_.excludeSkills.end()) continue;
    bool listed = std::find(c_.skills.begin(), c_.skills.end(), s.id) != c_.skills.end();
    auto it = c_.skillTable.find(s.id);
    const game::SkillInfo* info = it != c_.skillTable.end() ? &it->second : nullptr;
    if (info && info->mp > mp) continue;
    bool offensive = info && (info->type == game::skill_type::attack || info->type == game::skill_type::curse) &&
                     (info->cls == c_.classId || info->cls == -1 || info->cls == 255);
    if (!listed && !(c_.autoRotation && offensive)) continue;
    int priority = info && info->type == game::skill_type::curse ? 0 : 1;
    cands.push_back({s.id, priority, info ? info->cooldownMs : 0});
  }
  std::sort(cands.begin(), cands.end(), [](const C& a, const C& b) {
    if (a.priority != b.priority) return a.priority < b.priority;
    if (a.cooldown != b.cooldown) return a.cooldown > b.cooldown;
    return a.id < b.id;
  });
  std::vector<int> out;
  for (auto& c : cands) out.push_back(c.id);
  return out;
}

bool FarmEngine::castBuff(const FarmView& v) {
  if (c_.buffs.empty() || !v.skills || !v.vitals) return false;
  auto now = clock_.monoMs();
  if (now < nextCastMs_) return false;
  for (int id : c_.buffs) {
    auto s = std::find_if(v.skills->begin(), v.skills->end(), [&](const game::Skill& k) { return k.id == id; });
    if (s == v.skills->end() || s->cooldownMs > 0) continue;
    auto info = c_.skillTable.find(id);
    if (info != c_.skillTable.end() && info->second.mp > v.vitals->mp) continue;
    auto last = lastBuffMs_.find(id);
    if (last != lastBuffMs_.end() && now - last->second < c_.buffEveryMs) continue;
    if (!exec_.castSkill(id)) continue;
    lastBuffMs_[id] = now;
    nextCastMs_ = now + (info != c_.skillTable.end() ? info->second.executeMs : 0) + 300;
    return true;
  }
  return false;
}

void FarmEngine::useMpPotion(const FarmView& v) {
  if (!v.vitals) return;
  const auto& vit = *v.vitals;
  auto now = clock_.monoMs();
  if (c_.mpPotionPct <= 0 || vit.maxMp <= 0 || vit.mp * 100.0 >= c_.mpPotionPct * vit.maxMp || !v.items) return;
  if (now - lastMpPotionMs_ < c_.potionGapMs) return;
  for (auto tid : c_.mpPotions)
    for (const auto& it : *v.items)
      if (it.tid == tid && exec_.useItem(it.slot)) {
        lastMpPotionMs_ = now;
        return;
      }
}

bool FarmEngine::hasHpPotion(const FarmView& v) const {
  if (!v.items) return false;
  return std::any_of(v.items->begin(), v.items->end(), [&](const game::InventoryItem& it) {
    return std::find(c_.hpPotions.begin(), c_.hpPotions.end(), it.tid) != c_.hpPotions.end();
  });
}

void FarmEngine::startFlee(const FarmView& v, int attackers, const platform::Vec3& from) {
  if (!v.host || !v.vitals) return;
  auto now = clock_.monoMs();
  const auto& me = v.host->position;
  double dx = me.x - from.x, dz = me.z - from.z;
  double len = std::hypot(dx, dz);
  if (len < 0.5) {  // on top of them: run away from the ground center instead
    dx = me.x - c_.x;
    dz = me.z - c_.z;
    len = std::hypot(dx, dz);
    if (len < 0.5) dx = 1, dz = 0, len = 1;
  }
  fleeDest_ = {static_cast<float>(me.x + dx / len * c_.fleeDistM), me.y, static_cast<float>(me.z + dz / len * c_.fleeDistM)};
  fleeStartMs_ = lastMoveMs_ = now;
  target_ = 0;
  phase_ = Phase::Fleeing;
  bus_.emit(ev::FarmFleeStarted{v.vitals->hp, v.vitals->maxHp, attackers});
  if (v.vitals->sitting) exec_.sit(false);
  exec_.moveTo(fleeDest_);
}

void FarmEngine::startRest(const game::Vitals& vit) {
  auto now = clock_.monoMs();
  phase_ = Phase::Resting;
  restStartMs_ = now;
  lastSitMs_ = now - c_.sitRetryMs;  // sit on the next tick
  bus_.emit(ev::FarmRestStarted{vit.hp, vit.mp});
}

void FarmEngine::watchCrowd(const FarmView& v) {
  if (!v.players) return;
  auto now = clock_.monoMs();
  std::map<std::uint32_t, std::int64_t> still;
  playersNear_ = 0;
  for (const auto& p : *v.players) {
    double d = dist2d(p.position, c_.x, c_.z);
    if (d > c_.radiusM) continue;
    ++playersNear_;
    auto since = crowdSince_.count(p.id) ? crowdSince_[p.id] : now;
    still[p.id] = since;
    if (now - since >= c_.crowdedMs && !crowdReported_[p.id]) {
      crowdReported_[p.id] = true;
      bus_.emit(ev::FarmGroundCrowded{p.id, d, (now - since) / 1000});
    }
  }
  crowdSince_ = std::move(still);
}

const game::GroundItem* FarmEngine::lootCandidate(const FarmView& v) const {
  if (!v.groundItems || !v.host || killSpots_.empty()) return nullptr;
  auto now = clock_.monoMs();
  const game::GroundItem* best = nullptr;
  double bestD = 1e9;
  for (const auto& it : *v.groundItems) {
    if (std::find(c_.lootTids.begin(), c_.lootTids.end(), it.tid) == c_.lootTids.end()) continue;
    if (lootIgnored_.count(it.id)) continue;
    bool nearKill = std::any_of(killSpots_.begin(), killSpots_.end(), [&](const KillSpot& k) {
      return now - k.ms <= c_.lootWindowMs && game::distance2d(k.pos, it.position) <= c_.lootRadiusM;
    });
    if (!nearKill) continue;
    double d = game::distance2d(it.position, v.host->position);
    if (d < bestD) best = &it, bestD = d;
  }
  return best;
}

void FarmEngine::loot(const FarmView& v) {
  auto now = clock_.monoMs();
  if (!v.groundItems) return;
  bool present =
      std::any_of(v.groundItems->begin(), v.groundItems->end(), [&](const game::GroundItem& g) { return g.id == lootId_; });
  if (!present) {
    ++looted_;
    bus_.emit(ev::FarmLooted{lootId_, lootTid_, now - lootStartMs_});
    lootId_ = 0;
    phase_ = Phase::Seeking;
    return;
  }
  if (now - lootStartMs_ > c_.lootTimeoutMs) {
    lootIgnored_[lootId_] = now;
    bus_.emit(ev::FarmLootSkipped{lootId_, lootTid_, "timeout"});
    lootId_ = 0;
    phase_ = Phase::Seeking;
    return;
  }
  bool idle = v.action && v.action->kind == game::ActionKind::Idle;
  if (idle && now - lastPickupMs_ >= c_.pickupReissueMs) {
    lastPickupMs_ = now;
    exec_.pickup(lootId_);
  }
}

nlohmann::json FarmEngine::status() const {
  nlohmann::json j{{"phase", phaseName(phase_)},
                   {"paused", paused_},
                   {"kills", kills_},
                   {"looted", looted_},
                   {"players_near", playersNear_},
                   {"exp", expTotal_},
                   {"ground", {{"x", c_.x}, {"z", c_.z}, {"radius_m", c_.radiusM}}}};
  if (target_) j["target"] = {{"id", target_}, {"tid", targetTid_}, {"name", nameOf(targetTid_)}};
  return j;
}

}  // namespace tcg::features
