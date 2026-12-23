#include "features/quest/errand.h"

#include "features/quest/rules.h"

namespace tcg::features {

using What = ErrandStep::What;
using State = ActiveWork::State;

std::string acceptBlock(const game::TaskInfo& t, const QuestView& v) {
  if (!v.character || !v.active || !v.finished) return "unreadable";
  if (!t.giverNpc) return "no_giver";
  if (findActive(*v.active, t.id)) return "active";
  if (v.finished->contains(t.id)) return "finished";
  if (v.failed && v.failed->contains(t.id) && !t.retakeFailed) return "failed";
  if (t.levelMin > v.character->level) return "level";
  if (t.levelMax > 0 && v.character->level > t.levelMax) return "level_above";
  if (!classAllowed(t, v.character->classId)) return "class";
  if (!premisesMet(t, *v.finished)) return "prerequisite";
  std::uint32_t missing = 0;
  return missingNeeded(t, v.items ? &*v.items : nullptr, missing) > 0 ? "missing_item" : "";
}

ErrandStep errandStep(const Errand& e, const game::TaskInfo* info, const QuestView& v, const std::vector<ActiveWork>& works) {
  if (!v.active) return {What::Wait, ""};
  if (!findActive(*v.active, e.task)) {
    // Handed in, or closed by itself; the finished list says when it was not a success.
    if (e.seenActive)
      return v.failed && v.failed->contains(e.task) && !(v.finished && v.finished->contains(e.task))
                 ? ErrandStep{What::Fail, "task_failed"}
                 : ErrandStep{What::Done, ""};
    if (e.kind == Errand::Kind::Deliver) return {What::Fail, "not_active"};
    if (!info) return {What::Fail, "unknown_task"};
    auto why = acceptBlock(*info, v);
    return why.empty() ? ErrandStep{What::Accept, ""} : ErrandStep{What::Fail, why};
  }
  if (e.kind == Errand::Kind::Accept) return {What::Done, ""};
  const ActiveWork* open = nullptr;  // the most telling one that nobody can work on
  bool waiting = false, other = false;
  for (const auto& w : works) {
    if (w.root != e.task) continue;
    if (w.workable()) {
      if (e.kind == Errand::Kind::Do || w.state == State::HandIn) return {What::Work, ""};
      other = true;
    } else if (w.state == State::Closing || w.state == State::Waiting || w.reason == kSearching) {
      waiting = true;
    } else if (!open || w.state == State::Ready) {
      open = &w;
    }
  }
  if (e.kind == Errand::Kind::Deliver && (other || waiting)) return {What::Fail, "not_done"};
  if (open) return {What::Fail, open->reason.empty() ? "not_ours" : open->reason};
  return {What::Wait, ""};  // between two steps
}

}  // namespace tcg::features
