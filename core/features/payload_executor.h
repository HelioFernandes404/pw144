#pragma once
// Payload executor (0.2): the in-Client VERSION.dll proxy runs commands with native calls on
// the UI thread. Protocol: docs/protocol/payload.md.
#include "features/executor.h"
#include "platform/clock.h"
#include "platform/tcp.h"

#include <cstdint>
#include <optional>
#include <string>

namespace tcg::features {

inline constexpr std::uint8_t kPayloadHello = 1, kPayloadCommand = 2, kPayloadState = 3;
inline constexpr int kPayloadProtocol = 1;

class PayloadExecutor final : public ActionExecutor {
 public:
  PayloadExecutor(std::uint16_t port, const platform::Clock& clock, int staleAfterMs = 5000);
  std::optional<ExecutorState> poll() override;
  void moveTo(const platform::Vec3& destination) override;
  void gather(std::uint32_t mineId) override;
  void stop() override;
  void setItemText(const std::string& dialog, const std::string& item, const std::string& text) override;
  void dialogCommand(const std::string& dialog, const std::string& command) override;
  bool supportsChallengeImage() const override { return true; }
  bool challengeImage(const std::string& path, int width, int height) override;
  bool requestMapMines(int xMin, int zMin, int xMax, int zMax) override;
  bool reviveInTown() override;
  bool raw(const std::string& verbAndArgs) override;
  bool selectTarget(std::uint32_t id) override;
  bool normalAttack() override;
  bool castSkill(int skill) override;
  bool jump() override;
  bool takeoff() override;
  bool land() override;
  bool holdInput(int sub) override;
  bool flyTo(const platform::Vec3& destination) override;
  bool useItem(int slot) override;
  bool rushFly(bool on) override;
  bool cancelGather() override;
  bool flyFuel(int packSlot, int count) override;
  bool sit(bool down) override;
  bool mount(int slot) override;
  bool dismount() override;
  bool pickup(std::uint32_t itemId) override;
  bool addStatusPoints(int vit, int intel, int str, int agi) override;
  bool marketSearch(int mode, const std::vector<std::uint32_t>& tids) override;
  bool npcHello(std::uint32_t npcId) override;
  bool taskAccept(std::uint32_t task) override;
  bool learnSkill(int skill) override;
  bool hatchPet(int slot, std::uint32_t tid) override;
  bool taskReturn(std::uint32_t task, std::uint32_t choice) override;
  bool npcBuy(std::uint32_t tid, int index, int count) override;
  bool boothBuy(std::uint32_t crc, std::uint32_t tid, int slot, int count) override;
  bool boothSell(std::uint32_t crc, const std::vector<std::array<std::uint32_t, 4>>& entries) override;
  bool transmit(int index) override;

  bool helloSeen() const { return hello_; }
  const std::string& peerInfo() const { return peer_; }
  // "<ready>\t<challenge>\t<last seq>\t<error>"; nullopt if malformed.
  static std::optional<std::pair<bool, ExecutorState>> parseState(const std::string& body);

 private:
  void push(const std::string& verbAndArgs);
  platform::TcpFrameServer server_;
  const platform::Clock& clock_;
  int staleAfterMs_;
  std::uint64_t seq_;
  std::uint64_t generation_ = 0;
  bool hello_ = false;
  std::string peer_;
  std::optional<ExecutorState> last_;
  bool ready_ = false;
  std::int64_t lastStateMs_ = 0;
};

}  // namespace tcg::features
