#pragma once
// Watches the Daemon's loop from its own thread: a tick that takes too long emits daemon.tick_stalled with
// the phase it is in, and SIGTERM ends the process even when the loop never comes back.
#include "observability/event_bus.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

namespace tcg::daemon {

struct TickWatchLimits {
  std::int64_t stallMs = 5000;   // a tick this long is reported, once
  std::int64_t exitMs = 10'000;  // asked to stop this long ago and still in the same tick: give up
  std::int64_t pollMs = 500;
};

class TickWatch {
 public:
  // `log` must take events from another thread (EventLog does). `giveUp`: ends the process.
  TickWatch(observability::EventBus& log, const std::atomic<bool>& stop, std::function<void()> giveUp,
            TickWatchLimits limits = {});
  ~TickWatch();
  TickWatch(const TickWatch&) = delete;
  TickWatch& operator=(const TickWatch&) = delete;

  void tick();  // a new one begins
  // What the loop does now; `name` must outlive the watch (a literal).
  void phase(const char* name) { phase_ = name; }

 private:
  void loop();

  observability::EventBus& log_;
  const std::atomic<bool>& stop_;
  std::function<void()> giveUp_;
  TickWatchLimits c_;
  std::atomic<std::int64_t> startMs_;
  std::atomic<const char*> phase_{"start"};
  std::mutex mu_;
  std::condition_variable wake_;
  bool quit_ = false;
  std::thread thread_;
};

}  // namespace tcg::daemon
