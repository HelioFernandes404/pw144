#pragma once
// What to do at a Mine, in one place and in one order of priority (docs/design/route-decisions.md). Pure:
// the engine says what it sees, carries the answer out, and decides nothing of this elsewhere.
#include "features/guards.h"
#include "features/mob_book.h"

namespace tcg::features {

struct AtMine {
  bool hurtLow = false;     // hit, with HP at or under evade_hp
  bool barRunning = false;  // our gather goes on
  bool cancelled = false;   // a hit ended it, the Mine still stands
  bool turnedBack = false;  // a hit before the gather began that is not to be borne
  bool playerHasIt = false;
  MobBook::Kind attackers = MobBook::Kind::Unknown;  // the worst of those with us as target now
  bool attacked = false;                             // there is one
  Guards::Home home = Guards::Home::Unknown;         // of the attackers
  bool waitedBefore = false;                         // for this Mine
  bool recovering = false;                           // too hurt to come down again
  double nextMineS = 0, waitS = 0;                   // seconds of the best other Mine; of a wait, by its chance
};

enum class MineAction { Gather, LeaveHurt, LeaveToPlayer, GiveUp, WaitAbove };

constexpr MineAction decideAtMine(const AtMine& s) {
  if (s.hurtLow) return MineAction::LeaveHurt;
  if (s.barRunning) return MineAction::Gather;
  if (s.playerHasIt) return MineAction::LeaveToPlayer;
  bool driven = s.cancelled || s.turnedBack || (s.attacked && s.attackers == MobBook::Kind::Cancels);
  if (!driven) return MineAction::Gather;
  bool worthIt = !s.waitedBefore && !s.recovering && s.home != Guards::Home::Near && s.nextMineS > s.waitS;
  return worthIt ? MineAction::WaitAbove : MineAction::GiveUp;
}

}  // namespace tcg::features
