#include "features/quest/hunt_tracker.h"

#include "features/quest/rules.h"
#include "observability/events.h"  // generated

#include <algorithm>
#include <string>

namespace tcg::features {

namespace ev = tcg::events;

std::optional<QuestPoint> HuntTracker::spawn(const HuntRequest& h, const platform::Vec3& here, bool& same,
                                             const Nearest& nearest) {
  auto closest = [&] {
    std::optional<QuestPoint> out;
    for (auto tid : h.tids) {
      auto p = nearest(tid, tried_);
      if (p && (!out || distanceTo(here, *p) < distanceTo(here, *out))) out = p;
    }
    return out;
  };
  if (!same || !hunt_) return closest();
  if (!hunt_->stops.empty()) return QuestPoint{static_cast<float>(hunt_->x), 0, static_cast<float>(hunt_->z)};  // a patrol
  QuestPoint current{static_cast<float>(hunt_->x), 0, static_cast<float>(hunt_->z)};
  auto now = clock_.monoMs();
  if (groundMs_ < 0 && distanceTo(here, current) <= c_.huntRadiusM) groundMs_ = now;
  if (groundMs_ < 0 || now - std::max(groundMs_, progressMs_) <= c_.huntRotateMs) return current;
  tried_.push_back(current);
  auto next = closest();
  if (!next) {  // all tried: start over
    tried_ = {current};
    next = closest();
  }
  same = !next || distanceTo(here, *next) > c_.giverMaxDistM;
  groundMs_ = same ? now : -1;
  return same ? current : next;
}

HuntTracker::Result HuntTracker::watch(const HuntRequest& h, const platform::Vec3& here, int progress, int exp) {
  auto now = clock_.monoMs();
  bool fresh = !hunt_ || hunt_->task != h.task;
  if (fresh) {
    startMs_ = now;
    arrived_ = false;
  }
  auto near = [&](const QuestPoint& p) { return distanceTo(here, p) <= h.radiusM; };
  if (!arrived_ &&
      (near({static_cast<float>(h.x), 0, static_cast<float>(h.z)}) || std::any_of(h.stops.begin(), h.stops.end(), near))) {
    arrived_ = true;  // the wait counts from here, not from the start of the trip
    progressMs_ = now;
  }
  if (fresh || progress != progress_) {
    progress_ = progress;
    progressMs_ = now;
    tried_.clear();
    return Result::Hunting;
  }
  auto wait = std::clamp(static_cast<std::int64_t>(exp / c_.waitExpPerMin * 60'000), c_.huntStallMs,
                         std::max(c_.huntStallMs, c_.huntStallMaxMs));
  if (arrived_ ? now - progressMs_ <= wait : now - startMs_ <= c_.navTimeoutMs) return Result::Hunting;
  hunt_.reset();
  progress_ = -1;
  return arrived_ ? Result::Stalled : Result::Unreachable;
}

HuntTracker::Result HuntTracker::update(const game::ActiveQuest& q, const QuestView& v, int exp, const Nearest& nearest) {
  if (!v.host) return Result::None;
  const auto& here = v.host->position;
  const auto* items = v.items ? &*v.items : nullptr;
  HuntRequest h{q.id, 0, 0, c_.huntRadiusM, {}, {}, 0};
  // Only what is still missing: each finished objective moves the hunt to the next monster.
  for (const auto& m : q.monsters)
    if (!objectiveDone(m, items)) h.tids.insert(m.tid);
  bool same = hunt_ && hunt_->task == q.id && hunt_->tids == h.tids;  // keep it while the character moves around
  if (!same) tried_.clear(), groundMs_ = -1;
  auto at = spawn(h, here, same, nearest);
  if (!at || (!same && distanceTo(here, *at) > c_.giverMaxDistM)) return Result::None;
  h.x = at->x;
  h.z = at->z;
  if (same && hunt_)
    h = *hunt_;
  else if (c_.activeOnly)
    h.stops = spawnsAround(c_, h.tids, *at, c_.huntRangeM), h.rangeM = c_.huntRangeM;
  if (auto r = watch(h, here, huntProgress(q, items), exp); r != Result::Hunting) return r;
  if (!hunt_ || !(*hunt_ == h)) {
    std::string tids;
    for (auto t : h.tids) tids += (tids.empty() ? "" : ",") + std::to_string(t);
    bus_.emit(ev::QuestHunting{q.id, tids, h.x, h.z});
  }
  hunt_ = h;
  return Result::Hunting;
}

}  // namespace tcg::features
