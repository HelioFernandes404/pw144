#pragma once
// What to do at a Mine, in one place and in one order of priority (docs/design/route-decisions.md). Pure:
// the engine says what it sees, carries the answer out, and decides nothing of this elsewhere.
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
};

enum class MineAction { Gather, LeaveHurt, LeaveToPlayer, GiveUp };

constexpr MineAction decideAtMine(const AtMine& s) {
  if (s.hurtLow) return MineAction::LeaveHurt;
  if (s.barRunning) return MineAction::Gather;
  if (s.playerHasIt) return MineAction::LeaveToPlayer;
  bool driven = s.cancelled || s.turnedBack || (s.attacked && s.attackers == MobBook::Kind::Cancels);
  return driven ? MineAction::GiveUp : MineAction::Gather;
}

}  // namespace tcg::features
