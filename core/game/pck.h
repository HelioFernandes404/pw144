#pragma once
// Angelica PCK v0x00020002 archives (configs.pck, interfaces.pck). Port of the former pck.js.
// Layout: [12-byte header 0x4DCA23EF, file size, 0x56A089B7][data][entry table][280-byte trailer]
// Trailer: 0xFDFDFEEE, version, tableOffset^KEY1, description, 0xF00DBEEF, entry count, version.
// Entry: u32 len^KEY1, u32 len^KEY2, 276-byte record (zlib when shorter): path[260] GBK,
// offset, size, compressed size, reserved.
// An archive over 2 GB goes on in a .pkx next to it: one byte stream cut in two.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace tcg::game {

struct PckEntry {
  std::string path;     // UTF-8 (decoded from GBK)
  std::string rawPath;  // as stored
  std::uint32_t offset = 0, size = 0, csize = 0;
  std::vector<std::byte> block;  // encoded table entry, kept verbatim for untouched entries
};

class Pck {
 public:
  explicit Pck(const std::filesystem::path& file);
  const std::vector<PckEntry>& entries() const { return entries_; }
  std::vector<std::byte> read(const PckEntry& e);
  const PckEntry* find(const std::string& pathLower) const;

  // Writes `out`: every original byte and untouched record kept; `files` (archive path with
  // backslashes -> content) replace or add entries appended after the old data.
  void replace(const std::filesystem::path& out, const std::map<std::string, std::vector<std::byte>>& files);

 private:
  std::vector<std::byte> readAt(std::uint64_t pos, std::size_t n);

  std::filesystem::path file_;
  std::ifstream in_, rest_;  // the .pck and its .pkx (closed when there is none)
  std::uint64_t firstSize_ = 0;
  std::uint64_t size_ = 0;
  std::uint32_t tableStart_ = 0;
  std::vector<std::byte> trailer_;
  std::vector<PckEntry> entries_;
};

std::string toLower(std::string s);

}  // namespace tcg::game
