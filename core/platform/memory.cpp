#include "platform/memory.h"

#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <string>

namespace tcg::platform {

ProcMemory::ProcMemory(int pid) : pid_(pid) {
  std::string path = "/proc/" + std::to_string(pid) + "/mem";
  fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd_ < 0) errno_ = errno;
}

ProcMemory::~ProcMemory() {
  if (fd_ >= 0) ::close(fd_);
}

bool ProcMemory::read(std::uint32_t address, std::span<std::byte> out) const {
  if (fd_ < 0 || out.empty()) return fd_ >= 0;
  std::size_t done = 0;
  while (done < out.size()) {
    ssize_t n = ::pread(fd_, out.data() + done, out.size() - done, static_cast<off_t>(address) + static_cast<off_t>(done));
    if (n <= 0) return false;
    done += static_cast<std::size_t>(n);
  }
  return true;
}

void ImageMemory::add(std::uint64_t base, std::vector<std::byte> data) { regions_[base] = std::move(data); }

bool ImageMemory::read(std::uint32_t address, std::span<std::byte> out) const {
  std::uint64_t a = address;
  std::size_t done = 0;
  while (done < out.size()) {
    auto it = regions_.upper_bound(a + done);
    if (it == regions_.begin()) return false;
    --it;
    std::uint64_t start = it->first;
    std::uint64_t end = start + it->second.size();
    std::uint64_t cur = a + done;
    if (cur >= end) return false;
    std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(end - cur, out.size() - done));
    std::memcpy(out.data() + done, it->second.data() + (cur - start), n);
    done += n;
  }
  return true;
}

void ImageMemory::write(std::uint64_t address, std::span<const std::byte> data) {
  auto it = regions_.upper_bound(address);
  if (it != regions_.begin()) {
    --it;
    std::uint64_t end = it->first + it->second.size();
    if (address >= it->first && address + data.size() <= end) {
      std::memcpy(it->second.data() + (address - it->first), data.data(), data.size());
      return;
    }
  }
  regions_[address] = std::vector<std::byte>(data.begin(), data.end());
}

std::uint64_t ImageMemory::totalBytes() const {
  std::uint64_t t = 0;
  for (auto& [b, d] : regions_) t += d.size();
  return t;
}

}  // namespace tcg::platform
