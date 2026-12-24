#include "features/payload_executor.h"

#include <sstream>
#include <vector>

namespace tcg::features {

PayloadExecutor::PayloadExecutor(std::uint16_t port, const platform::Clock& clock, int staleAfterMs)
    : server_(port), clock_(clock), staleAfterMs_(staleAfterMs), seq_(static_cast<std::uint64_t>(clock.epochMs())) {}

std::optional<std::pair<bool, ExecutorState>> PayloadExecutor::parseState(const std::string& body) {
  std::vector<std::string> f;
  std::string cell;
  std::istringstream in(body);
  while (std::getline(in, cell, '\t')) f.push_back(cell);
  if (f.size() < 3) return std::nullopt;
  try {
    ExecutorState s;
    s.challengeVisible = f[1] == "1";
    s.lastDone = std::stoull(f[2]);
    if (f.size() > 3) s.lastError = f[3];
    if (f.size() > 4) s.lastResult = f[4];
    return std::make_pair(f[0] == "1", s);
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<ExecutorState> PayloadExecutor::poll() {
  auto frames = server_.poll();
  if (server_.generation() != generation_) {  // new connection: forget the previous peer
    generation_ = server_.generation();
    hello_ = ready_ = false;
    last_.reset();
  }
  for (auto& fr : frames) {
    if (fr.type == kPayloadHello) {
      hello_ = fr.body.rfind("tcg-payload\t" + std::to_string(kPayloadProtocol) + "\t", 0) == 0;
      peer_ = fr.body;
    } else if (fr.type == kPayloadState && hello_) {
      if (auto st = parseState(fr.body)) {
        ready_ = st->first;
        last_ = st->second;
        last_->epochS = clock_.epochMs() / 1000;
        lastStateMs_ = clock_.monoMs();
      }
    }
  }
  if (!server_.connected()) {
    hello_ = false;
    ready_ = false;
    return std::nullopt;
  }
  // Alive = verified build reporting within the window. Not ready = never execute.
  if (!last_ || !ready_ || clock_.monoMs() - lastStateMs_ > staleAfterMs_) return std::nullopt;
  return last_;
}

void PayloadExecutor::push(const std::string& verbAndArgs) {
  server_.send(kPayloadCommand, std::to_string(++seq_) + "\t" + verbAndArgs);
}

static std::string num(double v) {
  std::ostringstream ss;
  ss.precision(2);
  ss << std::fixed << v;
  return ss.str();
}

static std::string clean(std::string s) {
  for (auto& c : s)
    if (c == '\t' || c == '\n' || c == '\r') c = ' ';
  return s;
}

void PayloadExecutor::moveTo(const platform::Vec3& d) { push("moveto\t" + num(d.x) + "\t" + num(d.z) + "\t" + num(d.y)); }
void PayloadExecutor::gather(std::uint32_t id) { push("gather\t" + std::to_string(static_cast<std::int32_t>(id))); }
void PayloadExecutor::stop() { push("stop"); }
void PayloadExecutor::setItemText(const std::string& dialog, const std::string& item, const std::string& text) {
  push("settext\t" + clean(dialog) + "\t" + clean(item) + "\t" + clean(text));
}
void PayloadExecutor::dialogCommand(const std::string& dialog, const std::string& command) {
  push("command\t" + clean(dialog) + "\t" + clean(command));
}

bool PayloadExecutor::challengeImage(const std::string& path, int width, int height) {
  if (!server_.connected() || !ready_ || width <= 0 || height <= 0) return false;
  push("captcha\t" + clean(path) + "\t" + std::to_string(width) + "\t" + std::to_string(height));
  return true;
}

bool PayloadExecutor::requestMapMines(int xMin, int zMin, int xMax, int zMax) {
  if (!server_.connected() || !ready_) return false;
  push("maprequest\t" + std::to_string(xMin) + "\t" + std::to_string(zMin) + "\t" + std::to_string(xMax) + "\t" +
       std::to_string(zMax));
  return true;
}

bool PayloadExecutor::reviveInTown() {
  // C2S 0x04 sent by the Payload itself through send_game_data (re/notes/host-vitals-inventory.md).
  return raw("revive");
}

bool PayloadExecutor::raw(const std::string& verbAndArgs) {
  if (!server_.connected() || !ready_) return false;
  push(verbAndArgs);
  return true;
}

bool PayloadExecutor::selectTarget(std::uint32_t id) { return raw("select\t" + std::to_string(id)); }
bool PayloadExecutor::normalAttack() { return raw("attack"); }
bool PayloadExecutor::castSkill(int skill) { return raw("cast\t" + std::to_string(skill)); }
bool PayloadExecutor::jump() { return raw("jump"); }
bool PayloadExecutor::takeoff() { return raw("fly"); }
bool PayloadExecutor::land() { return raw("land"); }
bool PayloadExecutor::holdInput(int sub) { return sub >= -1 && sub <= 9 && raw("hold\t" + std::to_string(sub)); }
bool PayloadExecutor::flyTo(const platform::Vec3& d) { return raw("flyto\t" + num(d.x) + "\t" + num(d.z) + "\t" + num(d.y)); }
bool PayloadExecutor::useItem(int slot) { return raw("useitem\t" + std::to_string(slot)); }
bool PayloadExecutor::cancelGather() { return raw("cancelgather"); }
bool PayloadExecutor::rushFly(bool on) { return raw(on ? "rush\t1" : "rush\t0"); }
bool PayloadExecutor::sit(bool down) { return raw(down ? "sit" : "stand"); }
bool PayloadExecutor::mount(int slot) { return slot >= 0 && raw("mount\t" + std::to_string(slot)); }
bool PayloadExecutor::dismount() { return raw("dismount"); }
bool PayloadExecutor::pickup(std::uint32_t id) { return raw("pickup\t" + std::to_string(id)); }
bool PayloadExecutor::marketSearch(int mode, const std::vector<std::uint32_t>& tids) {
  std::string line = "market\t" + std::to_string(mode);
  for (auto t : tids) line += "\t" + std::to_string(t);
  return raw(line);
}
bool PayloadExecutor::npcHello(std::uint32_t npcId) { return raw("npchello\t" + std::to_string(npcId)); }
bool PayloadExecutor::taskAccept(std::uint32_t task) { return raw("taskaccept\t" + std::to_string(task)); }
bool PayloadExecutor::learnSkill(int skill) { return skill > 0 && raw("learnskill\t" + std::to_string(skill)); }
bool PayloadExecutor::hatchPet(int slot, std::uint32_t tid) {
  return slot >= 0 && tid && raw("hatch\t" + std::to_string(slot) + "\t" + std::to_string(tid));
}
bool PayloadExecutor::transmit(int index) { return index >= 0 && raw("transmit\t" + std::to_string(index)); }
bool PayloadExecutor::taskReturn(std::uint32_t task, std::uint32_t choice) {
  return raw("taskreturn\t" + std::to_string(task) + "\t" + std::to_string(choice));
}
bool PayloadExecutor::npcBuy(std::uint32_t tid, int index, int count) {
  return index >= 0 && count > 0 &&
         raw("npcbuy\t" + std::to_string(tid) + "\t" + std::to_string(index) + "\t" + std::to_string(count));
}
bool PayloadExecutor::boothBuy(std::uint32_t crc, std::uint32_t tid, int slot, int count) {
  return slot >= 0 && count > 0 &&
         raw("boothbuy\t" + std::to_string(crc) + "\t" + std::to_string(tid) + "\t" + std::to_string(slot) + "\t" +
             std::to_string(count));
}
bool PayloadExecutor::boothSell(std::uint32_t crc, const std::vector<std::array<std::uint32_t, 4>>& entries) {
  if (entries.empty()) return false;
  std::string line = "boothsell\t" + std::to_string(crc);
  for (const auto& e : entries)
    for (auto v : e) line += "\t" + std::to_string(v);
  return raw(line);
}
bool PayloadExecutor::flyFuel(int packSlot, int count) {
  return count > 0 && raw("flyfuel\t" + std::to_string(packSlot) + "\t" + std::to_string(count));
}
bool PayloadExecutor::addStatusPoints(int vit, int intel, int str, int agi) {
  return raw("points\t" + std::to_string(vit) + "\t" + std::to_string(intel) + "\t" + std::to_string(str) + "\t" +
             std::to_string(agi));
}

}  // namespace tcg::features
