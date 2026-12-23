#pragma once
// Read-only access to a 32-bit Client address space: live (/proc/<pid>/mem) or from a dump.
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace tcg::platform {

struct Vec3 {
  float x{}, y{}, z{};
};

class Memory {
 public:
  virtual ~Memory() = default;
  // Reads exactly out.size() bytes at address. False when any byte is unmapped.
  virtual bool read(std::uint32_t address, std::span<std::byte> out) const = 0;
  virtual bool ok() const { return true; }  // false: nothing can be read at all

  template <class T>
  std::optional<T> get(std::uint32_t address) const {
    T value{};
    if (!read(address, std::as_writable_bytes(std::span<T, 1>(&value, 1)))) return std::nullopt;
    return value;
  }
  std::optional<std::uint32_t> u32(std::uint32_t address) const { return get<std::uint32_t>(address); }
  std::optional<Vec3> vec3(std::uint32_t address) const { return get<Vec3>(address); }
};

// Live process memory. Needs ptrace access (Daemon is the Client's ancestor via subreaper,
// or kernel.yama.ptrace_scope=0).
class ProcMemory final : public Memory {
 public:
  explicit ProcMemory(int pid);
  ~ProcMemory() override;
  ProcMemory(const ProcMemory&) = delete;
  ProcMemory& operator=(const ProcMemory&) = delete;
  bool ok() const override { return fd_ >= 0; }
  int error() const { return errno_; }
  int pid() const { return pid_; }
  bool read(std::uint32_t address, std::span<std::byte> out) const override;

 private:
  int pid_;
  int fd_ = -1;
  int errno_ = 0;
};

// Memory image made of regions (from a dump file or built by tests).
class ImageMemory final : public Memory {
 public:
  void add(std::uint64_t base, std::vector<std::byte> data);
  bool read(std::uint32_t address, std::span<std::byte> out) const override;
  // Writes into an existing region or creates a new one; for test fixtures.
  void write(std::uint64_t address, std::span<const std::byte> data);
  template <class T>
  void put(std::uint64_t address, const T& value) {
    write(address, std::as_bytes(std::span<const T, 1>(&value, 1)));
  }
  std::size_t regionCount() const { return regions_.size(); }
  std::uint64_t totalBytes() const;
  const std::map<std::uint64_t, std::vector<std::byte>>& regions() const { return regions_; }

 private:
  std::map<std::uint64_t, std::vector<std::byte>> regions_;
};

}  // namespace tcg::platform
