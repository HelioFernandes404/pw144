#include "platform/dump.h"

#include <array>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unistd.h>
#include <vector>
#include <zstd.h>

namespace tcg::platform {

namespace {

constexpr char kMagic[8] = {'T', 'C', 'G', 'D', 'U', 'M', 'P', '1'};

class ZstdWriter {
 public:
  ZstdWriter(const std::filesystem::path& path, int level) : out_(path, std::ios::binary | std::ios::trunc) {
    if (!out_) throw std::runtime_error("cannot write " + path.string());
    ctx_ = ZSTD_createCCtx();
    ZSTD_CCtx_setParameter(ctx_, ZSTD_c_compressionLevel, level);
    ZSTD_CCtx_setParameter(ctx_, ZSTD_c_nbWorkers, 2);  // ignored when zstd lacks MT
    buf_.resize(ZSTD_CStreamOutSize());
  }
  ~ZstdWriter() { ZSTD_freeCCtx(ctx_); }
  void write(const void* data, std::size_t n) { pump(data, n, ZSTD_e_continue); }
  std::uint64_t finish() {
    pump(nullptr, 0, ZSTD_e_end);
    out_.flush();
    return static_cast<std::uint64_t>(out_.tellp());
  }

 private:
  void pump(const void* data, std::size_t n, ZSTD_EndDirective mode) {
    ZSTD_inBuffer in{data, n, 0};
    bool done = false;
    while (!done) {
      ZSTD_outBuffer o{buf_.data(), buf_.size(), 0};
      std::size_t rem = ZSTD_compressStream2(ctx_, &o, &in, mode);
      if (ZSTD_isError(rem)) throw std::runtime_error(std::string("zstd: ") + ZSTD_getErrorName(rem));
      out_.write(reinterpret_cast<const char*>(buf_.data()), static_cast<std::streamsize>(o.pos));
      done = mode == ZSTD_e_end ? rem == 0 : in.pos == in.size;
    }
  }
  std::ofstream out_;
  ZSTD_CCtx* ctx_;
  std::vector<std::byte> buf_;
};

template <class T>
void put(ZstdWriter& w, T v) {
  w.write(&v, sizeof v);
}

void writeRegion(ZstdWriter& w, std::uint64_t start, std::uint64_t size, std::uint32_t perms, const std::string& name,
                 const std::byte* data) {
  put(w, start);
  put(w, size);
  put(w, perms);
  put(w, static_cast<std::uint32_t>(name.size()));
  w.write(name.data(), name.size());
  w.write(data, static_cast<std::size_t>(size));
}

}  // namespace

DumpStats writeProcessDump(int pid, const std::filesystem::path& outPath, int level) {
  std::ifstream maps("/proc/" + std::to_string(pid) + "/maps");
  if (!maps) throw std::runtime_error("no maps for pid " + std::to_string(pid));
  int fd = ::open(("/proc/" + std::to_string(pid) + "/mem").c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) throw std::runtime_error("cannot open memory of pid " + std::to_string(pid));
  DumpStats st;
  ZstdWriter w(outPath, level);
  w.write(kMagic, sizeof kMagic);
  put(w, std::uint32_t{1});
  put(w, std::uint32_t{0});
  std::string line;
  std::vector<std::byte> chunk;
  while (std::getline(maps, line)) {
    std::istringstream ls(line);
    std::string range, perms, off, dev, inode, name;
    ls >> range >> perms >> off >> dev >> inode;
    std::getline(ls >> std::ws, name);
    if (perms.empty() || perms[0] != 'r' || name == "[vvar]" || name == "[vsyscall]" || name == "[vvar_vclock]") continue;
    auto dash = range.find('-');
    std::uint64_t start = std::stoull(range.substr(0, dash), nullptr, 16);
    std::uint64_t end = std::stoull(range.substr(dash + 1), nullptr, 16);
    std::uint32_t p = (perms[0] == 'r' ? 1u : 0u) | (perms[1] == 'w' ? 2u : 0u) | (perms[2] == 'x' ? 4u : 0u);
    chunk.resize(static_cast<std::size_t>(end - start));
    std::size_t done = 0;
    while (done < chunk.size()) {
      ssize_t n = ::pread(fd, chunk.data() + done, chunk.size() - done, static_cast<off_t>(start + done));
      if (n <= 0) break;
      done += static_cast<std::size_t>(n);
    }
    if (done != chunk.size()) {
      ++st.unreadableRegions;
      continue;
    }
    writeRegion(w, start, end - start, p, name, chunk.data());
    ++st.regions;
    st.rawBytes += end - start;
  }
  ::close(fd);
  put(w, std::uint64_t{0});
  put(w, std::uint64_t{0});
  st.fileBytes = w.finish();
  return st;
}

DumpStats writeImageDump(const ImageMemory& image, const std::filesystem::path& outPath, int level) {
  DumpStats st;
  ZstdWriter w(outPath, level);
  w.write(kMagic, sizeof kMagic);
  put(w, std::uint32_t{1});
  put(w, std::uint32_t{0});
  for (auto& [start, data] : image.regions()) {
    writeRegion(w, start, data.size(), 3, "", data.data());
    ++st.regions;
    st.rawBytes += data.size();
  }
  put(w, std::uint64_t{0});
  put(w, std::uint64_t{0});
  st.fileBytes = w.finish();
  return st;
}

ImageMemory loadDump(const std::filesystem::path& inPath) {
  std::ifstream in(inPath, std::ios::binary);
  if (!in) throw std::runtime_error("cannot read " + inPath.string());
  std::string compressed((std::istreambuf_iterator<char>(in)), {});
  ZSTD_DCtx* ctx = ZSTD_createDCtx();
  std::vector<std::byte> raw;
  std::vector<std::byte> buf(ZSTD_DStreamOutSize());
  ZSTD_inBuffer zin{compressed.data(), compressed.size(), 0};
  while (zin.pos < zin.size) {
    ZSTD_outBuffer o{buf.data(), buf.size(), 0};
    std::size_t rc = ZSTD_decompressStream(ctx, &o, &zin);
    if (ZSTD_isError(rc)) {
      ZSTD_freeDCtx(ctx);
      throw std::runtime_error(std::string("zstd: ") + ZSTD_getErrorName(rc));
    }
    raw.insert(raw.end(), buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(o.pos));
  }
  ZSTD_freeDCtx(ctx);
  std::size_t pos = 0;
  auto take = [&](void* dst, std::size_t n) {
    if (pos + n > raw.size()) throw std::runtime_error("truncated dump");
    std::memcpy(dst, raw.data() + pos, n);
    pos += n;
  };
  char magic[8];
  take(magic, 8);
  if (std::memcmp(magic, kMagic, 8) != 0) throw std::runtime_error("not a TCGDUMP1 file");
  std::uint32_t version = 0, reserved = 0;
  take(&version, 4);
  take(&reserved, 4);
  if (version != 1) throw std::runtime_error("unsupported dump version");
  ImageMemory image;
  while (true) {
    std::uint64_t start = 0, size = 0;
    take(&start, 8);
    take(&size, 8);
    if (start == 0 && size == 0) break;
    std::uint32_t perms = 0, nameLen = 0;
    take(&perms, 4);
    take(&nameLen, 4);
    pos += nameLen;
    if (pos + size > raw.size()) throw std::runtime_error("truncated region");
    image.add(start, std::vector<std::byte>(raw.begin() + static_cast<std::ptrdiff_t>(pos),
                                            raw.begin() + static_cast<std::ptrdiff_t>(pos + size)));
    pos += static_cast<std::size_t>(size);
  }
  return image;
}

}  // namespace tcg::platform
