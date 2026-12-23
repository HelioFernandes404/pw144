#pragma once
// Auto Quest with [quest] active_only: the user accepts Tasks and hands them in, Auto Quest does the
// objectives of the active ones (and the hand-in, with hand_in = "auto"). This part says what each active Task needs, picks the
// nearest one that can be worked on, and knows when everything is done and when the user is through accepting.
#include "features/quest/config.h"
#include "features/quest/refusals.h"
#include "features/quest/rules.h"
#include "observability/event_bus.h"
#include "platform/clock.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace tcg::features {

// What closes when an active entry is returned at its NPC. Root is the final hand-in.
enum class Closes { Step, Root, Unknown };
// Follows the Client's own rule for a finished step, 0x924650 (re/notes/quest-awards.md).
Closes closesOnReturn(const std::vector<game::ActiveQuest>& all, std::size_t index);

// Which returns are ours to make, and the reward to take.
struct HandInRules {
  bool automatic = false;                          // every final hand-in
  std::uint32_t root = 0;                          // and this Task's, asked for by name
  std::map<std::uint32_t, std::uint32_t> choices;  // Task or step -> 0-based reward
};
// The reward index a return sends now. nullopt: not known, `why` says so (needs_choice, choice_unknown).
std::optional<std::uint32_t> rewardChoice(const std::vector<game::ActiveQuest>& all, std::size_t index, const HandInRules& rules,
                                          std::string& why);

// What an active Task (its current step) needs.
struct ActiveWork {
  // Hunt, Talk, Visit, HandIn: ours. Closing, Waiting: the server or time ends it. Ready: the user hands it in.
  enum class State { Hunt, Talk, Visit, HandIn, Closing, Waiting, Ready, Blocked };
  std::uint32_t task = 0, root = 0;
  std::string name;  // of the root
  State state = State::Blocked;
  std::string reason;                           // Blocked: why; Ready: why it is not ours, when it would be
  double distanceM = -1;                        // to where the work is; -1: nowhere to go
  std::uint32_t tid = 0;                        // the NPC to talk to or the monster to kill next; 0: none
  QuestPoint at{};                              // where that is (Visit: the site's centre); known when tid or Visit
  std::optional<game::TeleportRoute> teleport;  // Blocked "needs_teleport"
  std::vector<game::AwardChoice> choices;       // Ready "needs_choice"
  bool workable() const {
    return state == State::Hunt || state == State::Talk || state == State::Visit || state == State::HandIn;
  }
};
// Blocked for now: whether there is a way is still being searched.
inline constexpr const char* kSearching = "searching";
// Where to go for the nearest spawn of `tid`, by wing or on foot; reason: why not (npc_unknown,
// needs_teleport, unreachable, searching, far).
struct Way {
  QuestPoint at;
  std::string reason;
  std::optional<game::TeleportRoute> teleport;
};
Way wayTo(const QuestConfig& c, const SpawnMap& spawns, std::uint32_t tid, const QuestView& v);
const char* activeStateName(ActiveWork::State s);

// `v` needs host, character and active; `index` is an entry without children.
ActiveWork activeWork(const QuestConfig& c, const QuestView& v, std::size_t index, bool cross, std::int64_t nowUnix,
                      const HandInRules& rules = {});

class ActiveTasks {
 public:
  ActiveTasks(const QuestConfig& config, const Refusals& refusals, observability::EventBus& bus, const platform::Clock& clock)
      : c_(config), refusals_(refusals), bus_(bus), clock_(clock) {
    handIn_.automatic = config.handIn;
  }

  void reset();
  // Looks at every active Task again; `hunted`: the kill task Auto Farm is on (0: none).
  void survey(const QuestView& v, std::uint32_t hunted);
  // The Task to work on: the one in progress while it can be worked on, else the nearest.
  const ActiveWork* next();
  bool crossing() const { return cross_; }  // the work is on another island
  // Idle: the user stopped accepting Tasks and moving for resumeDelayMs, so the character is free.
  void userActed() { userMs_ = clock_.monoMs(); }
  bool userDone() const { return clock_.monoMs() - userMs_ >= c_.resumeDelayMs; }
  // No work: true once that has lasted (between two steps the list is empty for a moment).
  bool settled();
  // Entering or staying idle: reports once that everything is done. Returns the idle reason.
  std::string rest();
  // Work on these Tasks only (root or step ids); empty: all of them.
  void setOnly(std::set<std::uint32_t> only) { only_ = std::move(only); }
  const std::set<std::uint32_t>& only() const { return only_; }
  const std::vector<ActiveWork>& works() const { return works_; }
  // The reward index when returning `task` now is ours to do, else nullopt.
  std::optional<std::uint32_t> returnChoice(const QuestView& v, std::uint32_t task) const;
  HandInRules& handIn() { return handIn_; }
  const HandInRules& handIn() const { return handIn_; }
  nlohmann::json describe() const;  // {"working": [...], "ready": [...], "blocked": [...]}

 private:
  void watchUser(const QuestView& v);
  void overlay(ActiveWork& w, std::uint32_t hunted);
  int count(ActiveWork::State s) const;

  const QuestConfig& c_;
  const Refusals& refusals_;
  observability::EventBus& bus_;
  const platform::Clock& clock_;
  std::vector<ActiveWork> works_;
  std::set<std::uint32_t> only_;
  HandInRules handIn_;
  bool cross_ = false;
  std::uint32_t current_ = 0;
  std::map<std::uint32_t, std::int64_t> closingMs_;  // finished step without deliverer -> seen since
  std::int64_t nothingMs_ = -1;                      // no work since
  bool announced_ = false;
  std::set<std::uint32_t> ids_;
  platform::Vec3 at_{};
  std::int64_t userMs_ = 0;  // last sign of the user
};

}  // namespace tcg::features
