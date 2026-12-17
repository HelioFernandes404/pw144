#include "platform/clock.h"

#include <chrono>
#include <cstdio>
#include <ctime>

namespace tcg::platform {

std::int64_t SystemClock::monoMs() const {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::int64_t SystemClock::epochMs() const {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

static std::tm utc(std::int64_t epochMs) {
  std::time_t t = static_cast<std::time_t>(epochMs / 1000);
  std::tm tm{};
  ::gmtime_r(&t, &tm);
  return tm;
}

std::string isoUtc(std::int64_t epochMs) {
  auto tm = utc(epochMs);
  char buf[96];
  std::snprintf(buf, sizeof buf, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                tm.tm_min, tm.tm_sec, static_cast<int>(epochMs % 1000));
  return buf;
}

std::string dateUtc(std::int64_t epochMs) {
  auto tm = utc(epochMs);
  char buf[64];
  std::snprintf(buf, sizeof buf, "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
  return buf;
}

std::string stampUtc(std::int64_t epochMs) {
  auto tm = utc(epochMs);
  char buf[80];
  std::snprintf(buf, sizeof buf, "%04d%02d%02d-%02d%02d%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
                tm.tm_sec);
  return buf;
}

}  // namespace tcg::platform
