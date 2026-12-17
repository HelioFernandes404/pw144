#include "features/host_monitor.h"

namespace tcg::features {

namespace ev = tcg::events;

HostMonitor::HostMonitor(HostMonitorConfig config, ActionExecutor& executor, observability::EventBus& bus,
                         const platform::Clock& clock)
    : c_(config), exec_(executor), bus_(bus), clock_(clock) {}

bool HostMonitor::takeRelogRequest() {
  bool r = relog_;
  relog_ = false;
  return r;
}

void HostMonitor::tick(const std::optional<game::Vitals>& v, const std::optional<game::InventorySpace>& inv) {
  auto now = clock_.monoMs();
  if (v) {
    if (!dead_ && v->dead) {
      dead_ = true;
      diedMs_ = now;
      lastReviveMs_ = 0;
      revives_ = 0;
      bus_.emit(ev::HostDied{v->maxHp});
    } else if (dead_ && !v->dead) {
      dead_ = false;
      bus_.emit(ev::HostRevived{(now - diedMs_) / 1000});
    }
    if (dead_) {
      bool due = lastReviveMs_ ? now - lastReviveMs_ >= c_.reviveRetryMs : now - diedMs_ >= c_.reviveAfterMs;
      if (due) {
        if (revives_ < c_.maxRevives && exec_.reviveInTown()) {
          ++revives_;
          lastReviveMs_ = now;
          bus_.emit(ev::HostReviveRequested{revives_});
        } else if (!relog_ && revives_ >= c_.maxRevives) {
          relog_ = true;
          revives_ = 0;
          lastReviveMs_ = now;
        }
      }
    } else {
      if (lastHp_ >= 0 && v->hp < lastHp_) {
        if (!lostInWindow_) windowStartMs_ = now;
        lostInWindow_ += lastHp_ - v->hp;
      }
      if (lostInWindow_ && now - windowStartMs_ >= c_.damageWindowMs) {
        bus_.emit(ev::HostDamaged{v->hp, v->maxHp, lostInWindow_});
        lostInWindow_ = 0;
      }
    }
    lastHp_ = v->hp;
  }
  if (inv) {
    if (!full_ && inv->free == 0) {
      full_ = true;
      bus_.emit(ev::InventoryFull{inv->capacity});
    } else if (full_ && inv->free >= c_.resumeFree) {
      full_ = false;
      low_ = false;
      bus_.emit(ev::InventoryFreed{inv->free, inv->capacity});
    }
    if (!low_ && !full_ && inv->free <= c_.lowFree) {
      low_ = true;
      bus_.emit(ev::InventoryLow{inv->free, inv->capacity});
    } else if (low_ && inv->free > c_.lowFree) {
      low_ = false;
    }
  }
}

nlohmann::json HostMonitor::status() const {
  return {{"dead", dead_}, {"revives", revives_}, {"inventory_full", full_}, {"inventory_low", low_}};
}

}  // namespace tcg::features
