#include "apps/daemon/tick_watch.h"

#include "observability/events.h"  // generated

#include <algorithm>
#include <chrono>

namespace tcg::daemon {

namespace ev = tcg::events;

namespace {
std::int64_t nowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
}  // namespace

TickWatch::TickWatch(observability::EventBus& log, const std::atomic<bool>& stop, std::function<void()> giveUp,
                     TickWatchLimits limits)
    : log_(log), stop_(stop), giveUp_(std::move(giveUp)), c_(limits), startMs_(nowMs()), thread_([this] { loop(); }) {}

TickWatch::~TickWatch() {
  {
    std::lock_guard lock(mu_);
    quit_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

void TickWatch::tick() {
  startMs_ = nowMs();
  phase_ = "tick";
}

void TickWatch::loop() {
  std::int64_t reported = -1, stopMs = -1;
  std::unique_lock lock(mu_);
  while (!wake_.wait_for(lock, std::chrono::milliseconds(c_.pollMs), [&] { return quit_; })) {
    auto now = nowMs(), start = startMs_.load();
    if (stop_ && stopMs < 0) stopMs = now;
    if (now - start >= c_.stallMs && reported != start) {
      reported = start;
      log_.emit(ev::DaemonTickStalled{phase_.load(), now - start});
    }
    if (stopMs >= 0 && now - std::max(stopMs, start) >= c_.exitMs) return giveUp_();
  }
}

}  // namespace tcg::daemon
