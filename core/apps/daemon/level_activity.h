#pragma once
// mode = "farm": Auto Farm (tcg farm-start) and Auto Quest (tcg quest-start), which drives Auto
// Farm for its kills and asks the quest-planner AI for the order of its tasks (ADR 0009).
#include "apps/daemon/level_kit.h"
#include "features/questing.h"

#include <filesystem>
#include <optional>
#include <string>

namespace tcg::daemon {

class LevelActivity final : public Activity {
 public:
  explicit LevelActivity(const Services& s);
  const char* name() const override { return "farm"; }
  void tick(const World& world, const TickState& t) override;
  std::optional<nlohmann::json> handle(const Command& c, const World& world) override;
  void describe(nlohmann::json& status) const override;
  void describeQuests(const features::QuestView& qv, nlohmann::json& out) const override;
  void onAiGone(const std::string& role) override;
  bool drivesCharacter() const override { return farmWanted_ || questWanted_; }
  void shutdown() override { kit_.shutdown(); }

 private:
  void loadFacts(const World& w, const TickState& t);
  void tickQuest(const World& w);
  // Quest Planner: asked again whenever the candidate list changes.
  void askPlanner(const World& w, const features::QuestView& qv);

  Services s_;
  LevelKit kit_;
  features::QuestEngine quest_;
  bool farmWanted_;
  bool questWanted_ = false;
  std::optional<features::HuntRequest> questHunt_;
  std::filesystem::path skipsPath_;
  int refusals_ = 0;
  std::int64_t factsTriedMs_ = -60'000;
  int planId_ = 0;
  std::string lastPlanSig_;
};

}  // namespace tcg::daemon
