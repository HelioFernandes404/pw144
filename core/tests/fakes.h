#pragma once
#include "features/challenge.h"
#include "features/executor.h"
#include "features/session.h"

#include <string>
#include <vector>

namespace tcg::test {

struct FakeExecutor : features::ActionExecutor {
  std::vector<std::string> log;
  std::optional<features::ExecutorState> state = features::ExecutorState{};
  std::optional<features::ExecutorState> poll() override { return state; }
  float lastY = -1;
  void moveTo(const platform::Vec3& d) override {
    lastY = d.y;
    log.push_back("moveto " + std::to_string(int(d.x)) + " " + std::to_string(int(d.z)));
  }
  void gather(std::uint32_t id) override { log.push_back("gather " + std::to_string(id)); }
  void stop() override { log.push_back("stop"); }
  void setItemText(const std::string& d, const std::string& i, const std::string& t) override {
    log.push_back("settext " + d + " " + i + " " + t);
  }
  void dialogCommand(const std::string& d, const std::string& c) override { log.push_back("command " + d + " " + c); }
  bool combat = true;  // supports the combat verbs
  bool selectTarget(std::uint32_t id) override { return combat && (log.push_back("select " + std::to_string(id)), true); }
  bool normalAttack() override { return combat && (log.push_back("attack"), true); }
  bool castSkill(int s) override { return combat && (log.push_back("cast " + std::to_string(s)), true); }
  bool jump() override { return combat && (log.push_back("jump"), true); }
  bool fly = true;
  bool takeoff() override { return fly && (log.push_back("takeoff"), true); }
  bool land() override { return fly && (log.push_back("land"), true); }
  bool holdInput(int sub) override { return fly && (log.push_back("hold " + std::to_string(sub)), true); }
  bool climbAlong = true;
  bool flyTo(const platform::Vec3& d) override {
    return fly && climbAlong &&
           (log.push_back("flyto " + std::to_string(int(d.x)) + " " + std::to_string(int(d.y)) + " " + std::to_string(int(d.z))),
            true);
  }
  bool cancelGather() override { return fly && (log.push_back("cancelgather"), true); }
  bool rushFly(bool on) override { return fly && (log.push_back(on ? "rush on" : "rush off"), true); }
  bool useItem(int slot) override { return combat && (log.push_back("useitem " + std::to_string(slot)), true); }
  bool sit(bool down) override { return combat && (log.push_back(down ? "sit" : "stand"), true); }
  bool mount(int slot) override { return combat && (log.push_back("mount " + std::to_string(slot)), true); }
  bool dismount() override { return combat && (log.push_back("dismount"), true); }
  bool addStatusPoints(int vit, int intel, int str, int agi) override {
    return combat && (log.push_back("points " + std::to_string(vit) + " " + std::to_string(intel) + " " + std::to_string(str) +
                                    " " + std::to_string(agi)),
                      true);
  }
  bool pickup(std::uint32_t id) override { return combat && (log.push_back("pickup " + std::to_string(id)), true); }
  bool npcHello(std::uint32_t id) override { return combat && (log.push_back("hello " + std::to_string(id)), true); }
  bool transmit(int i) override { return combat && (log.push_back("transmit " + std::to_string(i)), true); }
  bool taskAccept(std::uint32_t t) override { return combat && (log.push_back("accept " + std::to_string(t)), true); }
  bool taskReturn(std::uint32_t t, std::uint32_t c) override {
    return combat && (log.push_back("return " + std::to_string(t) + " " + std::to_string(c)), true);
  }
  bool learnSkill(int s) override { return combat && (log.push_back("learn " + std::to_string(s)), true); }
  bool hatchPet(int slot, std::uint32_t tid) override {
    return combat && (log.push_back("hatch " + std::to_string(slot) + " " + std::to_string(tid)), true);
  }
  bool npcBuy(std::uint32_t tid, int index, int count) override {
    return combat &&
           (log.push_back("buy " + std::to_string(tid) + " " + std::to_string(index) + " " + std::to_string(count)), true);
  }
  std::string last() const { return log.empty() ? "" : log.back(); }
  int count(const std::string& prefix) const {
    int n = 0;
    for (auto& l : log) n += l.rfind(prefix, 0) == 0;
    return n;
  }
};

struct FakeSolver final : features::SolverLink {
  bool up = true;
  std::vector<nlohmann::json> requests;
  bool available() const override { return up; }
  void requestSolve(const nlohmann::json& r) override { requests.push_back(r); }
};

struct FakeClient final : features::ClientControl {
  int launches = 0, closes = 0, clicks = 0, exits = 0;
  bool exitWorks = true;
  std::optional<int> pid;
  int nextPid = 100;
  bool startsProcess = true;
  int launch() override {
    ++launches;
    if (startsProcess) pid = nextPid++;
    return 1;
  }
  std::optional<int> clientPid() override { return pid; }
  void closeClient() override {
    ++closes;
    pid.reset();
  }
  bool exitClient() override {
    ++exits;
    if (exitWorks) pid.reset();
    return exitWorks;
  }
  void clickChoose() override { ++clicks; }
};

}  // namespace tcg::test
