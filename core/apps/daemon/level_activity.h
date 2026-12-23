#pragma once
// mode = "farm": Auto Farm (tcg farm-start) and Auto Quest (tcg quest-start), which drives Auto
// Farm for its kills and asks the quest-planner AI for the order of its tasks (ADR 0009).
#include "apps/daemon/character_queries.h"
#include "apps/daemon/job_desk.h"
#include "apps/daemon/level_kit.h"
#include "apps/daemon/world_facts.h"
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
  bool drivesCharacter() const override { return farmWanted_ || questWanted_ || desk_.busy(); }
  void shutdown() override { kit_.shutdown(); }

 private:
  void loadFacts(const World& w, const TickState& t);
  void tickQuest(const World& w, const features::QuestView& qv);
  void halt();
  features::QuestView questView(const World& w, const game::HostState& h) const;
  // Quest Planner: asked again whenever the candidate list changes.
  void askPlanner(const World& w, const features::QuestView& qv);

  Services s_;
  LevelKit kit_;
  TeleportFacts teleports_;
  std::int64_t limitsMs_ = -1000;
  features::QuestEngine quest_;
  WorldFacts facts_;
  JobDesk desk_;
  CharacterQueries queries_;
  bool farmWanted_;
  bool questWanted_ = false;
  std::optional<features::HuntRequest> questHunt_, jobHunt_;
  std::filesystem::path skipsPath_;
  int refusals_ = 0;
  std::int64_t factsTriedMs_ = -60'000;
  int planId_ = 0;
  std::string lastPlanSig_;
};

}  // namespace tcg::daemon
