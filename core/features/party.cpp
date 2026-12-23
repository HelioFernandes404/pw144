#include "features/party.h"

#include <algorithm>

namespace tcg::features {

std::string inviteRefusal(const game::Party& party, std::uint32_t own, std::uint32_t target) {
  constexpr std::uint32_t kLastPlayerId = 0x7fffffff;  // above: NPCs, monsters, items
  if (target == 0 || target > kLastPlayerId) return "not a player id";
  if (target == own) return "that is this character";
  if (std::any_of(party.members.begin(), party.members.end(), [&](const auto& m) { return m.id == target; }))
    return "already in the party";
  if (party.leader != 0 && party.leader != own) return "only the leader invites";
  return {};
}

InviteChoice chooseInvite(const game::Party& party, const std::vector<game::PartyInvite>& waiting, std::uint32_t expected) {
  if (expected == 0) return {std::nullopt, "from: the inviter's id is required"};
  if (party.leader != 0) return {std::nullopt, "already in a party"};
  auto it = std::find_if(waiting.rbegin(), waiting.rend(), [&](const auto& i) { return i.from == expected; });
  if (it == waiting.rend()) return {std::nullopt, waiting.empty() ? "no invite waiting" : "no invite from that player"};
  return {*it, {}};
}

}  // namespace tcg::features
