#include "features/npc_service.h"

namespace tcg::features {

void NpcService::reset() {
  standMs_ = -1;
  tries_ = 0;
  open_ = false;
}

NpcService::Greet NpcService::greet(const platform::Vec3& here, std::uint32_t npcId) {
  auto now = clock_.monoMs();
  if (standMs_ < 0 || game::distance2d(here, standPos_) > 0.2) {
    standPos_ = here;
    standMs_ = now;
  }
  if (now - standMs_ < c_.settleMs) return Greet::Settling;
  ++tries_;
  if (!exec_.npcHello(npcId)) return Greet::Failed;
  open_ = true;
  helloMs_ = now;
  return Greet::Greeted;
}

NpcService::Send NpcService::send(const NpcRequest& r) {
  auto now = clock_.monoMs();
  if (now - helloMs_ < c_.helloGapMs) return Send::Waiting;
  bool ok = false;
  switch (r.kind) {
    case NpcRequest::Kind::Accept: ok = exec_.taskAccept(r.id); break;
    case NpcRequest::Kind::Return: ok = exec_.taskReturn(r.id, r.choice); break;
    case NpcRequest::Kind::Learn: ok = exec_.learnSkill(static_cast<int>(r.id)); break;
    case NpcRequest::Kind::Hatch: ok = exec_.hatchPet(r.bagSlot, r.id); break;
    case NpcRequest::Kind::Buy: ok = exec_.npcBuy(r.id, r.shopIndex, r.count); break;
  }
  if (!ok) return Send::Failed;
  sentMs_ = now;
  return Send::Sent;
}

NpcService::Reply NpcService::overdue() {
  if (clock_.monoMs() - sentMs_ <= c_.replyTimeoutMs) return Reply::Waiting;
  close();
  if (tries_ >= c_.tries) return Reply::Refused;
  standMs_ = -1;
  return Reply::Retry;
}

void NpcService::close() {
  if (open_) exec_.dialogCommand(kNpcDialog, "IDCANCEL");
  open_ = false;
}

const game::ServiceNpc* nearestNpc(const std::optional<std::vector<game::ServiceNpc>>& npcs, std::uint32_t tid,
                                   const platform::Vec3& from, double withinM) {
  const game::ServiceNpc* best = nullptr;
  double bestD = withinM;
  if (!npcs) return nullptr;
  for (const auto& n : *npcs) {
    if (n.tid != tid) continue;
    if (double d = game::distance2d(n.position, from); best ? d < bestD : d <= bestD) best = &n, bestD = d;
  }
  return best;
}

}  // namespace tcg::features
