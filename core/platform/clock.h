#pragma once
#include <cstdint>
#include <string>

namespace tcg::platform {

// Injected time source so state machines are testable.
class Clock {
 public:
  virtual ~Clock() = default;
  virtual std::int64_t monoMs() const = 0;   // monotonic
  virtual std::int64_t epochMs() const = 0;  // wall clock, UTC
};

class SystemClock final : public Clock {
 public:
  std::int64_t monoMs() const override;
  std::int64_t epochMs() const override;
};

class FakeClock final : public Clock {
 public:
  std::int64_t monoMs() const override { return mono_; }
  std::int64_t epochMs() const override { return epoch_ + mono_; }
  void advance(std::int64_t ms) { mono_ += ms; }
  void setEpochBase(std::int64_t ms) { epoch_ = ms; }

 private:
  std::int64_t mono_ = 1'000'000;
  std::int64_t epoch_ = 1'797'400'000'000;
};

std::string isoUtc(std::int64_t epochMs);    // 2026-12-17T12:24:12.311Z
std::string dateUtc(std::int64_t epochMs);   // 2026-12-17
std::string stampUtc(std::int64_t epochMs);  // 20261217-122412

}  // namespace tcg::platform
