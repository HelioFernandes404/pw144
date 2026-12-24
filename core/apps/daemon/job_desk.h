#pragma once
// What a person or an AI asks the character to do, one thing at a time (docs/protocol/socket.md,
// Jobs): trips and Tasks here, wearing, using, buying, points and kills in job_actions.cpp. A job
// answers at once with its id; its outcome is read back from memory. Tasks run in the QuestEngine
// (Errand), trips in GuidedTrip, purchases and lessons in
// NpcVisit (lessons: job_lessons.cpp, pet eggs: job_pets.cpp), kills in Auto Farm.
#include "apps/daemon/level_kit.h"
#include "apps/daemon/world_facts.h"
#include "features/guided_trip.h"
#include "features/lessons.h"
#include "features/npc_visit.h"
#include "features/quest/public_quest.h"
#include "features/questing.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace tcg::daemon {

// Whether trips may use teleporters now, and what the character has for them.
struct TeleportFacts {
  std::optional<game::TeleportLimits> limits;
  bool allowed = true;
};

class JobDesk {
 public:
  JobDesk(const Services& s, LevelKit& kit, features::QuestEngine& quest, TeleportFacts& teleports, const WorldFacts& facts);

  // job.start, job.status, quest.state, .only, .choose; nullopt: not ours.
  std::optional<nlohmann::json> handle(const Command& c, const World& w, const std::optional<features::QuestView>& qv,
                                       bool questMode);
  void tick(const features::QuestView& qv);
  void cancel(const std::string& reason);
  bool busy() const { return job_.id > 0 && job_.running(); }
  // The job drives the character itself: the QuestEngine waits.
  bool guiding() const {
    return busy() && (trip_.active() || visit_.active() || kill_ || learn_ || (event_ && !event_->accepting));
  }
  // What Auto Farm must hunt for the job.
  std::optional<features::HuntRequest> hunt() const {
    if (busy() && kill_) return kill_->hunt;
    return busy() && event_ ? event_->hunt : std::nullopt;
  }
  bool errand() const;  // the QuestEngine runs a job
  void describe(nlohmann::json& status) const;

 private:
  struct Job {
    int id = 0;
    std::string kind, state = "running", reason;  // running, paused, done, failed, cancelled
    nlohmann::json what, result;
    std::int64_t startMs = 0, endMs = 0;
    std::int64_t settleMs = -1;  // done: the bag is read again a moment later
    int level = 0, exp = 0;
    std::map<std::uint32_t, int> bag;
    bool running() const { return state == "running" || state == "paused"; }
  };
  using View = features::QuestView;
  struct Kill {
    features::HuntRequest hunt;
    std::uint32_t tid = 0;
    int wanted = 1, before = 0, last = 0;
    std::int64_t progressMs = 0;
  };
  // A public quest, cycle after cycle (job_event.cpp).
  struct Event {
    std::uint32_t task = 0, stage = 0;
    int cycles = 0, done = 0;  // 0: no end
    bool accepting = false, inside = false;
    std::int64_t startMs = 0, nextMs = 0;  // of the cycle; the next try to accept
    std::int64_t seconds = 0;              // the last cycle took
    std::int64_t leftMs = -1;              // the Task left the list: the reward is still on its way
    int refused = 0, points = 0, classRank = 0;
    std::map<std::uint32_t, int> bag;
    std::optional<features::HuntRequest> hunt;
    bool byPoints = false;                        // the target: best points per HP and way; else the nearest
    std::optional<std::pair<double, double>> at;  // world x, z: the hunts of a stage start at the spawns nearest to it
    nlohmann::json last;
  };
  struct Learn {
    bool all = false;
    int skill = 0, toLevel = 0;  // the lesson in course
    std::int64_t nextMs = -1;    // the next one is chosen then: gold and spirit are up to date
    std::set<int> refused;
    nlohmann::json learned = nlohmann::json::array();
  };
  struct Hatch {
    std::uint32_t egg = 0;
    std::vector<int> had;  // corral slots taken before
  };
  struct Pending {
    std::function<std::optional<nlohmann::json>(const View&)> outcome;  // set once it shows in memory
    std::int64_t untilMs = 0;
    std::string failure;
  };

  nlohmann::json start(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json startTrip(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json startErrand(const nlohmann::json& req, const View& v);
  nlohmann::json startTeleport(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json startEquip(const nlohmann::json& req, const World& w, const View& v);
  // The bag item meant by `slot` or `item` (tid or name).
  std::optional<game::InventoryItem> bagItem(const nlohmann::json& req, const World& w, const View& v,
                                             nlohmann::json& error) const;
  nlohmann::json startUse(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json startPoints(const nlohmann::json& req, const View& v);
  nlohmann::json startBuy(const nlohmann::json& req, const World& w, const View& v);
  nlohmann::json startKill(const nlohmann::json& req, const View& v);
  nlohmann::json startLearn(const nlohmann::json& req, const View& v);
  // What to learn, in order, only what a trainer in reach teaches.
  std::vector<features::Lesson> lessonsNow(const View& v, const std::set<int>& without) const;
  std::optional<features::Lesson> lessonOf(const nlohmann::json& skill, const View& v, nlohmann::json& error) const;
  struct Trainer {
    std::uint32_t npc = 0;
    features::QuestPoint at;
    double distanceM = 0;
  };
  std::optional<Trainer> trainerFor(int skill, const View& v) const;
  // The nearest of these NPCs with a way there.
  std::optional<Trainer> nearestOf(const std::vector<std::uint32_t>& npcs, const View& v) const;
  void visitTrainer(const features::Lesson& l, const Trainer& t, const View& v);
  // The egg meant by `slot` or `item`, or the only one of the bag.
  std::optional<game::InventoryItem> eggIn(const nlohmann::json& req, const World& w, const View& v, nlohmann::json& error) const;
  nlohmann::json startHatch(const nlohmann::json& req, const World& w, const View& v);
  void tickHatch(const View& v);
  void tickLearn(const View& v);
  void lessonOver(const View& v);
  void tickTrip(const View& v);
  void tickShop(const View& v);
  void tickKill();
  nlohmann::json startEvent(const nlohmann::json& req, const View& v);
  void tickEvent(const View& v);
  void acceptEvent(const View& v);
  void leaveCycle();
  void enterStage(const features::PublicStep& step, const View& v);
  void standBy(const View& v);
  void settle(const View& v);
  nlohmann::json opened() const { return {{"type", "job"}, {"job", jobJson(job_)}}; }
  void open(const std::string& kind, nlohmann::json what, const View& v);
  void close(const std::string& state, const std::string& reason);
  void setPaused(bool paused, const std::string& reason);
  nlohmann::json jobJson(const Job& j) const;
  nlohmann::json questState(const View& v, bool questMode);
  nlohmann::json workJson(const features::ActiveWork& w, const View& v) const;
  // The NPC meant by a request: `npc` (tid or name) or `task`; fills `error` when there is none.
  std::optional<features::QuestPoint> npcPoint(const nlohmann::json& req, const View& v, nlohmann::json& what,
                                               nlohmann::json& error);
  std::uint32_t npcByName(const std::string& name, const platform::Vec3& here, nlohmann::json& error) const;
  std::uint32_t mobByName(const std::string& name, const platform::Vec3& here, nlohmann::json& error) const;
  std::string mobName(std::uint32_t tid) const;

  Services s_;
  LevelKit& kit_;
  features::QuestEngine& quest_;
  TeleportFacts& teleports_;
  bool teleportsDefault_;
  features::GuidedTrip trip_;
  features::NpcVisit visit_;
  std::uint32_t buying_ = 0;  // the item
  std::optional<Kill> kill_;
  std::optional<Learn> learn_;
  std::optional<Event> event_;
  std::optional<Hatch> hatch_;
  features::QuestConfig near_;  // the Quest config for picking a trainer: no Tasks, no search for swims (slow)
  const WorldFacts& facts_;
  std::optional<Pending> pending_;  // an action sent at once: its outcome
  std::filesystem::path choicesPath_;
  std::optional<int> money_;  // when the job began
  Job job_;                   // the last one; id 0: none yet
  std::vector<Job> past_;
  int lastId_ = 0;
};

}  // namespace tcg::daemon
