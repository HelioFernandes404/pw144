#pragma once
// What the Daemon read from the Client this tick: memory, the character, the executor's state.
// Read once per tick, shared by every activity.
#include "features/executor.h"
#include "features/gathering.h"
#include "game/reader.h"
#include "platform/clock.h"
#include "platform/memory.h"

#include <nlohmann/json.hpp>

#include <memory>
#include <optional>

namespace tcg::daemon {

struct World {
  std::shared_ptr<const platform::Memory> memory;  // the Client's; a memory image in tests
  std::optional<features::ExecutorState> exec;
  features::WorldView view;  // host, action, nearby Mines, motion, hp (mapList: the Route's own)
  std::optional<game::Vitals> vitals;
  std::optional<game::Character> character;
  std::optional<game::InventorySpace> inventory;
  bool memoryOk = false;

  // Memory readable and the character found.
  bool inWorld() const { return host() != nullptr; }
  // The character when in world, else null.
  const game::HostState* host() const {
    if (!memory || !memory->ok() || !view.host) return nullptr;
    return &*view.host;
  }
  game::GameReader reader() const { return game::GameReader(*memory); }

  // Re-reads everything for the Client `pid` (nullopt: no Client).
  void refresh(std::optional<int> pid, const platform::Clock& clock);
  // Re-reads everything from `memory`.
  void readAll();
  // The character's part of the status: position, vitals, inventory, motion, players in view.
  void describe(nlohmann::json& status) const;

  // The own player id, the party and the invites waiting.
  void describeParty(nlohmann::json& out) const;

 private:
  int pid_ = 0;  // memory is of
  std::int64_t memoryWarnMs_ = 0;
};

}  // namespace tcg::daemon
