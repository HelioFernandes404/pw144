#pragma once
// mode = "tk": TK (docs/design/phase-0.8-tk.md), deterministic, no AI in its flow. TkEngine
// decides each step from memory; Auto Farm does its kills.
#include "apps/daemon/level_kit.h"
#include "features/tk.h"

namespace tcg::daemon {

class TkActivity final : public Activity {
 public:
  explicit TkActivity(const Services& s);
  const char* name() const override { return "tk"; }
  void tick(const World& world, const TickState& t) override;
  std::optional<nlohmann::json> handle(const Command& c, const World& world) override;
  void describe(nlohmann::json& status) const override;
  bool drivesCharacter() const override { return wanted_; }
  void shutdown() override { kit_.shutdown(); }

 private:
  Services s_;
  LevelKit kit_;
  features::TkEngine tk_;
  bool wanted_;
  std::optional<features::HuntRequest> hunt_;
};

}  // namespace tcg::daemon
