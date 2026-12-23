#pragma once
// Socket commands every mode has (docs/protocol/socket.md), by domain. A new command is one entry
// in its domain's file; commands of one activity stay in that Activity.
#include "apps/daemon/activity.h"

#include <functional>
#include <map>
#include <optional>
#include <string>

namespace tcg::daemon {

// nullopt: not for this client, look further; a null json: handled, no reply.
using Reply = std::optional<nlohmann::json>;
using CommandTable = std::map<std::string, std::function<Reply(const Command&, const World&)>>;
// Whether the activity drives the character now: commands that move it are refused.
using Busy = std::function<bool()>;

void addMapCommands(CommandTable& table, const Services& s);                      // map.mines, map.request
void addMarketCommands(CommandTable& table, const Services& s);                   // market.search, market.results
void addBoothCommands(CommandTable& table, const Services& s, const Busy& busy);  // booth.open, .sell, .read
void addPartyCommands(CommandTable& table, const Services& s);                    // party.state, .invite, .accept, .leave
void addDebugCommands(CommandTable& table, const Services& s, const Busy& busy);  // move.to, payload.cmd, mem.read

}  // namespace tcg::daemon
