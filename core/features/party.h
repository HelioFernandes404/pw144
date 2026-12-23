#pragma once
// Who may be invited and whose invite may be accepted (re/notes/party.md). Pure rules.
#include "game/reader.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tcg::features {

// Why `target` cannot be invited; empty: it can.
std::string inviteRefusal(const game::Party& party, std::uint32_t own, std::uint32_t target);

struct InviteChoice {
  std::optional<game::PartyInvite> invite;
  std::string error;  // set when there is no invite to accept
};
// The latest invite of `expected`, never anybody else's: an invite is a stranger's request until the
// caller names its sender.
InviteChoice chooseInvite(const game::Party& party, const std::vector<game::PartyInvite>& waiting, std::uint32_t expected);

}  // namespace tcg::features
