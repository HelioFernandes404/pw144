#include "observability/event_log.h"
#include "platform/files.h"

#include <catch_amalgamated.hpp>
#include <fstream>
#include <unistd.h>

using namespace tcg;

TEST_CASE("events are JSON lines with the common envelope") {
  auto dir = std::filesystem::temp_directory_path() / ("tcg-ev-" + std::to_string(::getpid()));
  std::filesystem::remove_all(dir);
  platform::FakeClock clock;
  observability::EventLog log({dir, 3, 30, 120'000, 100ull << 30, 600'000, false}, clock);
  log.emit(events::GatheringGathered{"G1", 7, 3079, "Minério de Ferro", "metal", 1200});
  auto text = *platform::readFile(dir / ("events-" + platform::dateUtc(clock.epochMs()) + ".jsonl"));
  auto j = nlohmann::json::parse(text);
  CHECK(j["event"] == "gathering.gathered");
  CHECK(j["component"] == "gathering");
  CHECK(j["account"] == 3);
  CHECK(j["name"] == "Minério de Ferro");
  CHECK(observability::isKnownEvent("challenge.closed"));
  CHECK_FALSE(observability::isKnownEvent("made.up"));

  log.snapshot({{"x", 1}});
  auto id = log.recordIncident("disconnect", "test", 0);
  REQUIRE_FALSE(id.empty());
  CHECK(std::filesystem::exists(dir / "incidents" / id / "events.jsonl"));
  CHECK(std::filesystem::exists(dir / "incidents" / id / "snapshots.jsonl"));
  CHECK(log.recordIncident("disconnect", "again", 0).empty());  // debounced
  std::filesystem::remove_all(dir);
}

TEST_CASE("incident cap deletes the oldest bundles first") {
  auto dir = std::filesystem::temp_directory_path() / ("tcg-cap-" + std::to_string(::getpid()));
  std::filesystem::remove_all(dir);
  platform::FakeClock clock;
  observability::EventLog log({dir, 1, 30, 120'000, 3000, 0, false}, clock);
  for (auto name : {"20260101-000000-a", "20260102-000000-b"}) {
    std::filesystem::create_directories(dir / "incidents" / name);
    std::ofstream(dir / "incidents" / name / "blob") << std::string(2000, 'x');
  }
  log.recordIncident("c", "", 0);  // triggers the cap
  CHECK_FALSE(std::filesystem::exists(dir / "incidents" / "20260101-000000-a"));
  CHECK(std::filesystem::exists(dir / "incidents" / "20260102-000000-b"));
  std::filesystem::remove_all(dir);
}
