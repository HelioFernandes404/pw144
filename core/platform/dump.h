#pragma once
// Full process memory dumps (Incidents, replay fixtures). Format "TCGDUMP1", zstd-compressed:
//   header: magic[8] "TCGDUMP1", u32 version (1), u32 reserved
//   region*: u64 start, u64 size, u32 perms (bit0 r, bit1 w, bit2 x), u32 nameLen, name, data
//   end:     u64 0, u64 0
#include "platform/memory.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace tcg::platform {

struct DumpStats {
  std::uint64_t regions = 0;
  std::uint64_t rawBytes = 0;
  std::uint64_t fileBytes = 0;
  std::uint64_t unreadableRegions = 0;
};

// Dumps every readable mapping of `pid` (skips [vvar]/[vsyscall]). Throws on I/O errors.
DumpStats writeProcessDump(int pid, const std::filesystem::path& out, int zstdLevel = 3);
// Dumps an in-memory image (used by tests and to cut fixtures).
DumpStats writeImageDump(const ImageMemory& image, const std::filesystem::path& out, int zstdLevel = 3);
ImageMemory loadDump(const std::filesystem::path& in);

}  // namespace tcg::platform
