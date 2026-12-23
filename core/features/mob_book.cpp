#include "features/mob_book.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace tcg::features {

using nlohmann::json;

namespace {
constexpr int kEnoughHits = 3;
constexpr double kVisitS = 37, kMostS = 150;  // a visit; the most a Mine is held against its monsters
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

void MobBook::visited(const MapKey& mine, bool lost) {
  auto it = places_.find(mine);
  if (it == places_.end()) return;
  ++it->second.tries;
  if (lost) ++it->second.lost;
}

double MobBook::guardedSeconds(const MapKey& mine) const {
  auto it = places_.find(mine);
  if (it == places_.end()) return 0;
  const auto& p = it->second;
  if (std::none_of(p.guards.begin(), p.guards.end(), [&](auto tid) { return kind(tid) == Kind::Cancels; })) return 0;
  // Live, 2026-12-23: 6 of 13 such visits lost, 24 of 199 elsewhere. Starts at a half, follows the Mine's own.
  double lost = (p.lost + 1.0) / (p.tries + 2.0);
  return std::min(kVisitS * lost / (1 - lost), kMostS);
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
  json mines = json::array();
  for (const auto& [m, p] : places_)
    mines.push_back({{"x", m.x}, {"z", m.z}, {"tid", m.tid}, {"guards", p.guards}, {"tries", p.tries}, {"lost", p.lost}});
  return json{{"version", 1}, {"mobs", mobs}, {"mines", mines}}.dump(1) + "\n";
}

bool MobBook::parse(std::string_view text) {
  records_.clear();
  places_.clear();
  try {
    auto j = json::parse(text);
    if (j.at("version") != 1) return false;
    std::map<std::uint32_t, Record> read;
    for (const auto& [tid, m] : j.at("mobs").items())
      read[static_cast<std::uint32_t>(std::stoul(tid))] =
          Record{m.at("cancels").get<int>(),     m.at("borne").get<int>(),         m.at("lost_sum").get<int>(),
                 m.at("lost_max").get<int>(),    m.at("farthest_m").get<double>(), m.at("homes").get<int>(),
                 m.at("lives_there").get<int>(), m.at("resets").get<int>(),        m.at("reset_gathered").get<int>()};
    std::map<MapKey, Place> places;
    if (j.contains("mines"))  // absent in the first books
      for (const auto& m : j["mines"])
        places[{m.at("x").get<int>(), m.at("z").get<int>(), m.at("tid").get<std::uint32_t>()}] =
            Place{m.at("guards").get<std::set<std::uint32_t>>(), m.at("tries").get<int>(), m.at("lost").get<int>()};
    records_ = std::move(read);
    places_ = std::move(places);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

}  // namespace tcg::features
