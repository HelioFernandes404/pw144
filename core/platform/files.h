#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace tcg::platform {

namespace fs = std::filesystem;

// Write to <path>.tmp then rename: readers never see a partial file.
void atomicWrite(const fs::path& path, const std::string& data);
std::optional<std::string> readFile(const fs::path& path);
void appendLine(const fs::path& path, const std::string& line);
// Seconds since last modification; nullopt when missing.
std::optional<double> ageSeconds(const fs::path& path);

// Incremental reader of a growing log; restarts from 0 if the file shrinks (Client restart).
class FileTail {
 public:
  explicit FileTail(fs::path path, bool fromEnd = true);
  std::string readNew();
  void rewind() { offset_ = 0; }
  const fs::path& path() const { return path_; }

 private:
  fs::path path_;
  std::uint64_t offset_ = 0;
  bool init_;
};

}  // namespace tcg::platform
