#include "apps/daemon/tk_activity.h"

#include "game/quests.h"
#include "platform/desktop.h"

namespace tcg::daemon {

using nlohmann::json;
namespace ev = tcg::events;

namespace {

features::TkConfig tkConfig(const config::AccountConfig& acc, LevelKit& kit) {
  auto c = acc.tk;
  c.npcSpawns = kit.questData().npcSpawns;
  c.mobSpawns = kit.questData().mobSpawns;
  c.nav = &kit.nav();
  return c;
}

}  // namespace

TkActivity::TkActivity(const Services& s)
    : s_(s),
      kit_(s, {s.acc.tk.flyMinM, s.acc.tk.flyAltitudeM}),  // TK flies first: up, straight, down
      tk_(tkConfig(s.acc, kit_), s.exec, s.bus, s.clock),
      wanted_(s.autoStart) {
  s.bus.addHook([&incidents = s.incidents](std::string_view name, const json& f) {
    if (name != ev::TkStopped::kName) return;
    auto reason = f.value("reason", "");
    if (reason != "stopped" && reason != "tier_exit" && reason != "max_cycles" && reason != "no_money")  // need a look
      incidents.record("tk_" + reason.substr(0, reason.find(':')), reason);
    platform::notify("tcg: TK stopped", reason);
  });
}

void TkActivity::tick(const World& w, const TickState& t) {
  kit_.prepare(w);
  if (wanted_ && t.ready && !tk_.running()) tk_.start(w.character ? w.character->level : 0);
  tk_.setPaused(!t.ready || t.challengeActive);
  const auto* host = w.host();
  if (tk_.running() && host) {
    auto reader = w.reader();
    const auto& h = *host;
    features::TkView tv{w.view.host,
                        w.character,
                        w.vitals && w.vitals->dead,
                        reader.money(h),
                        game::readActiveQuests(*w.memory, h.host),
                        reader.items(h),
                        reader.serviceNpcs(h),
                        reader.motion(h)};
    if (auto ti = reader.taskItems(h); ti && tv.items) tv.items->insert(tv.items->end(), ti->begin(), ti->end());
    tk_.tick(tv);
    if (!tk_.running()) wanted_ = false;  // stopped by itself: stays stopped until tcg tk-start
    kit_.follow(hunt_, tk_.hunt(), "tk");
  } else if (hunt_ && !tk_.running()) {
    kit_.dropHunt(hunt_, "tk_stopped");
  }
  if (!hunt_ && kit_.farm().phase() != features::FarmEngine::Phase::Stopped) kit_.farm().stop("tk_service");
  kit_.runFarm(w, t, hunt_.has_value());
  kit_.serveNav(w, false);  // TK: no AI in its flow
  kit_.serveMount(t);
}

std::optional<json> TkActivity::handle(const Command& c, const World&) {
  if (c.type == "tk.start" || c.type == "tk.stop") {  // TK drives Auto Farm for its kills
    wanted_ = c.type == "tk.start" && !s_.observe;
    if (!wanted_) {
      tk_.stop();
      kit_.dropHunt(hunt_, "tk_stopped");
    }
    return json{{"type", "ok"}, {"error", ""}};
  }
  return std::nullopt;
}

void TkActivity::describe(json& j) const {
  kit_.describe(j);
  j["tk"] = tk_.status();
}

}  // namespace tcg::daemon
