#include "features/mob_book.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace tcg::features {

using nlohmann::json;

namespace {
constexpr int kEnoughHits = 3;
constexpr double kPriorResets = 5, kPriorGathered = 4;
}  // namespace

const char* MobBook::kindName(Kind k) { return k == Kind::Harmless ? "harmless" : k == Kind::Cancels ? "cancels" : "unknown"; }

void MobBook::hit(std::uint32_t tid, const Hit& h) {
  auto& r = records_[tid];
  ++(h.cancelled ? r.cancels : r.borne);
  r.lostSum += h.lost;
  r.lostMax = std::max(r.lostMax, h.lost);
  r.farthestM = std::max(r.farthestM, h.distanceM);
  if (!h.homeKnown) return;
  ++r.homes;
  if (h.livesThere) ++r.livesThere;
}

void MobBook::reset(std::uint32_t tid, bool gathered) {
  auto& r = records_[tid];
  ++r.resets;
  if (gathered) ++r.resetGathered;
}

MobBook::Kind MobBook::kind(std::uint32_t tid) const {
  auto it = records_.find(tid);
  if (it == records_.end() || it->second.hits() < kEnoughHits) return Kind::Unknown;
  return it->second.cancels * 2 > it->second.hits() ? Kind::Cancels : Kind::Harmless;
}

double MobBook::resetChance() const {
  double all = kPriorResets, good = kPriorGathered;
  for (const auto& [tid, r] : records_) all += r.resets, good += r.resetGathered;
  return good / all;
}

std::string MobBook::dump() const {
  json mobs = json::object();
  for (const auto& [tid, r] : records_)
    mobs[std::to_string(tid)] = {{"kind", kindName(kind(tid))},
                                 {"cancels", r.cancels},
                                 {"borne", r.borne},
                                 {"lost_sum", r.lostSum},
                                 {"lost_max", r.lostMax},
                                 {"farthest_m", r.farthestM},
                                 {"homes", r.homes},
                                 {"lives_there", r.livesThere},
                                 {"resets", r.resets},
                                 {"reset_gathered", r.resetGathered}};
  return json{{"version", 1}, {"mobs", mobs}}.dump(1) + "\n";
}

bool MobBook::parse(std::string_view text) {
  records_.clear();
  try {
    auto j = json::parse(text);
    if (j.at("version") != 1) return false;
    std::map<std::uint32_t, Record> read;
    for (const auto& [tid, m] : j.at("mobs").items())
      read[static_cast<std::uint32_t>(std::stoul(tid))] =
          Record{m.at("cancels").get<int>(),     m.at("borne").get<int>(),         m.at("lost_sum").get<int>(),
                 m.at("lost_max").get<int>(),    m.at("farthest_m").get<double>(), m.at("homes").get<int>(),
                 m.at("lives_there").get<int>(), m.at("resets").get<int>(),        m.at("reset_gathered").get<int>()};
    records_ = std::move(read);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

}  // namespace tcg::features
