// The party (re/notes/party.md): state, invite, accept, leave. They do not move the character, so they
// work while an activity runs.
#include "features/party.h"
#include "apps/daemon/commands/commands.h"

#include <string>

namespace tcg::daemon {

using nlohmann::json;

namespace {

struct Now {
  game::Party party;
  std::vector<game::PartyInvite> invites;
  std::uint32_t own = 0;
};

std::optional<Now> readNow(const World& w) {
  const auto* host = w.host();
  if (!host || !w.character) return std::nullopt;
  auto party = w.reader().party(*host);
  auto invites = w.reader().partyInvites();
  if (!party || !invites) return std::nullopt;
  return Now{*party, *invites, w.character->id};
}

json refused(const char* type, const std::string& why) { return {{"type", type}, {"sent", false}, {"error", why}}; }

}  // namespace

void addPartyCommands(CommandTable& table, const Services& s) {
  table["party.state"] = [](const Command&, const World& w) -> Reply {
    json out{{"type", "party.state"}};
    if (!readNow(w)) out["error"] = "unreadable";
    w.describeParty(out);
    return out;
  };
  table["party.invite"] = [s](const Command& c, const World& w) -> Reply {
    auto now = readNow(w);
    if (!now) return refused("party.invite", "unreadable");
    const auto id = c.req.value("id", std::uint32_t{0});
    if (auto why = features::inviteRefusal(now->party, now->own, id); !why.empty()) return refused("party.invite", why);
    return json{{"type", "party.invite"}, {"id", id}, {"sent", s.exec.raw("teaminvite\t" + std::to_string(id))}};
  };
  // Only the invite of the player named in `from`: never a stranger's.
  table["party.accept"] = [s](const Command& c, const World& w) -> Reply {
    auto now = readNow(w);
    if (!now) return refused("party.accept", "unreadable");
    auto choice = features::chooseInvite(now->party, now->invites, c.req.value("from", std::uint32_t{0}));
    if (!choice.invite) return refused("party.accept", choice.error);
    const auto line = "teamagree\t" + std::to_string(choice.invite->from) + "\t" + std::to_string(choice.invite->sequence);
    return json{{"type", "party.accept"}, {"from", choice.invite->from}, {"sent", s.exec.raw(line)}};
  };
  table["party.leave"] = [s](const Command&, const World& w) -> Reply {
    auto now = readNow(w);
    if (!now) return refused("party.leave", "unreadable");
    if (now->party.leader == 0) return refused("party.leave", "not in a party");
    return json{{"type", "party.leave"}, {"sent", s.exec.raw("teamleave")}};
  };
}

}  // namespace tcg::daemon
