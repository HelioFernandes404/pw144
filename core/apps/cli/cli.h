#pragma once
// Shared by the tcg commands: arguments, the Account, JSON output, one request to the Daemon.
#include "config/config.h"

#include <nlohmann/json.hpp>

#include <map>
#include <string>
#include <vector>

namespace tcg::cli {

struct Args {
  std::vector<std::string> positional;
  std::map<std::string, std::string> flags;
  std::string flag(const std::string& k, const std::string& def = "") const {
    auto it = flags.find(k);
    return it == flags.end() ? def : it->second;
  }
};

config::AccountConfig account(const Args& a);
int print(const nlohmann::json& j);  // the exit code: 1 when it carries an error
nlohmann::json ask(const config::AccountConfig& c, const nlohmann::json& req);

// Each returns the exit code.
int statsCommand(const Args& a);
int routeSeedCommand(const Args& a);
int worldObstaclesCommand(const Args& a);
int marketCommand(const Args& a);
int boothCommand(const Args& a);
int boothSellCommand(const Args& a);
int boothBuyCommand(const Args& a);
int refuelCommand(const Args& a);
int huntingGroundsCommand(const Args& a);
int prepareClientCommand(const Args& a);
int readStateCommand(const Args& a);
int dumpCommand(const Args& a);
int dumpInfoCommand(const Args& a);
int pckCommand(const Args& a);

}  // namespace tcg::cli
