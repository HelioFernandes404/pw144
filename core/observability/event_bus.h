#pragma once
// Typed event emission (ADR 0007). Events are the structs generated from events.toml; the
// bus only ever sees (name, component, fields), so an undeclared event cannot be emitted.
#include "observability/events.h"  // generated

#include <nlohmann/json.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace tcg::observability {

class EventBus {
 public:
  virtual ~EventBus() = default;
  virtual void publish(std::string_view name, std::string_view component, nlohmann::json fields) = 0;

  template <class Event>
  void emit(const Event& event) {
    nlohmann::json j = nlohmann::json::object();
    event.write(j);
    publish(Event::kName, Event::kComponent, std::move(j));
  }
};

// True when `name` is declared in events.toml (used to validate events relayed by the solver).
bool isKnownEvent(std::string_view name);

// Keeps events in memory; for tests.
class RecordingBus final : public EventBus {
 public:
  struct Entry {
    std::string name, component;
    nlohmann::json fields;
  };
  void publish(std::string_view name, std::string_view component, nlohmann::json fields) override {
    entries.push_back({std::string(name), std::string(component), std::move(fields)});
  }
  std::vector<Entry> named(std::string_view name) const {
    std::vector<Entry> out;
    for (auto& e : entries)
      if (e.name == name) out.push_back(e);
    return out;
  }
  std::vector<Entry> entries;
};

}  // namespace tcg::observability
