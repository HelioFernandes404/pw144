#pragma once
// Navigator (docs/design/phase-0.5-navigation.md): walks the character to a point anywhere in the
// world in short legs of a plan (movemap, else terrain), watches for no progress, falls, slides
// and unplanned swims, and climbs a recovery ladder before giving up:
//   1. re-plan with the blocked spot as a hazard   2. step aside   3. jump forward
//   4. back to the last good waypoint   5. Portal da Cidade (cooldown tracked)   6. Failed
// The caller then picks another goal or asks the Navigator advisor (applyAdvice).
#include "features/executor.h"
#include "game/movemap.h"
#include "game/reader.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace tcg::features {

struct NavLeg {
  float x = 0, z = 0;
  bool swim = false;
};

struct NavConfig {
  // Plan from a to b around the hazards; empty = unknown ground (walk straight).
  std::function<std::vector<NavLeg>(float ax, float az, float bx, float bz, const std::vector<game::Hazard>& avoid)> plan;
  double arriveM = 3;
  double legReachM = 4;
  std::int64_t moveReissueMs = 3000;
  std::int64_t progressMs = 10'000;  // no progressM closer to the leg end this long: stuck
  double progressM = 2;
  double movingM = 6;           // moved this far in the window without closing in: a detour, not a wall
  std::int64_t slideMs = 4000;  // sliding this long without getting closer: stuck (short slides are normal)
  int maxDetours = 3;           // per leg
  double fallDy = 5;            // dropped this much between ticks: fell off something
  float hazardR = 5;            // a learned obstacle
  float hazardAhead = 4;        // its centre ahead of the stuck character
  std::int64_t stepAsideMs = 4000;
  double stepAsideM = 8;
  bool allowRecall = true;
  int recallSkill = 167;
  std::int64_t recallHoldMs = 15'000;
  std::int64_t recallCooldownMs = 30 * 60'000;  // assumed after a cast that did not teleport
  double recallJumpM = 20;                      // moved this far: the recall worked
  int maxAdvicePerTrip = 3;
  std::int64_t adviceTimeoutMs = 90'000;
};

struct NavView {
  platform::Vec3 position;
  std::optional<game::Motion> motion;
};

// What the advisor sees (structured facts, never the screen) and may answer.
struct NavSituation {
  std::string purpose;
  platform::Vec3 position, destination;
  std::vector<std::string> attempts;  // recovery steps already taken this trip
  std::string signal;                 // last stuck signal: no_progress, fell, slide, swim
  bool recallReady = true;
  std::vector<game::Hazard> hazards;  // near the character
};
struct NavAdvice {
  std::string action;  // walk_to, swim_to, jump, recall, mark_hazard, wait, change_goal, give_up
  float x = 0, z = 0, r = 0;
  std::int64_t ms = 0;
};

class Navigator {
 public:
  // Advising: the ladder is exhausted and the advisor was asked (until advice or a timeout).
  enum class Status { Idle, Moving, Arrived, Advising, Failed };

  Navigator(NavConfig config, ActionExecutor& executor, observability::EventBus& bus, const platform::Clock& clock);

  void go(float x, float z, const std::string& purpose, const platform::Vec3& from);
  void cancel();
  Status tick(const NavView& v);
  Status status() const { return status_; }
  const std::string& purpose() const { return purpose_; }
  bool active() const { return status_ == Status::Moving; }
  const platform::Vec3& destination() const { return dest_; }

  // Learned hazards (shared per map; the Daemon persists them).
  const std::vector<game::Hazard>& hazards() const { return hazards_; }
  void addHazard(const game::Hazard& h, const std::string& reason);
  void setHazards(std::vector<game::Hazard> h) { hazards_ = std::move(h); }
  bool takeHazardsChanged();

  // After Failed: the facts for the advisor, and its answer (validated here).
  NavSituation situation(const NavView& v) const;
  bool applyAdvice(const NavAdvice& a, const NavView& v, std::string& reason);
  bool recallReady() const { return clock_.monoMs() >= recallReadyMs_; }
  // The Daemon says whether the advisor is connected; a failed trip then waits for its answer.
  void setAdvisor(bool available) { advisor_ = available; }
  // True once per Advising episode: the Daemon sends situation() to the advisor.
  bool takeAdviceRequest();

 private:
  void replan(const platform::Vec3& from);
  void issue(float x, float z, std::int64_t now);
  void recover(const NavView& v, const std::string& signal);
  void fail(const std::string& reason, const platform::Vec3& at);
  double legDist(const platform::Vec3& p) const;

  NavConfig c_;
  ActionExecutor& exec_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;

  Status status_ = Status::Idle;
  std::string purpose_;
  platform::Vec3 dest_{};
  std::vector<NavLeg> legs_;
  std::size_t leg_ = 0;
  std::optional<platform::Vec3> lastGood_;
  std::int64_t startMs_ = 0, lastMoveMs_ = 0, progressMs_ = 0, holdUntilMs_ = 0, recallReadyMs_ = 0;
  double best_ = 0;
  float lastY_ = 0;
  bool haveY_ = false;
  int step_ = 0, recoveries_ = 0, detours_ = 0;
  platform::Vec3 windowStart_{};
  std::int64_t windowMs_ = -1;
  std::optional<platform::Vec3> recallFrom_;
  std::vector<std::string> attempts_;
  std::string signal_;
  std::optional<NavLeg> detour_;  // step aside / back / advice target before resuming the plan
  std::vector<game::Hazard> hazards_;
  bool hazardsChanged_ = false;
  bool advisor_ = false, adviceWanted_ = false;
  int advices_ = 0;
  std::int64_t adviceAskedMs_ = 0;
};

}  // namespace tcg::features
