#include "platform/files.h"

#include <chrono>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace tcg::platform {

void atomicWrite(const fs::path& path, const std::string& data) {
  fs::path tmp = path;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("cannot write " + tmp.string());
    out << data;
  }
  fs::rename(tmp, path);
}

std::optional<std::string> readFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::nullopt;
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void appendLine(const fs::path& path, const std::string& line) {
  std::ofstream out(path, std::ios::binary | std::ios::app);
  out << line << '\n';
}

std::optional<double> ageSeconds(const fs::path& path) {
  std::error_code ec;
  auto t = fs::last_write_time(path, ec);
  if (ec) return std::nullopt;
  auto now = fs::file_time_type::clock::now();
  return std::chrono::duration<double>(now - t).count();
}

FileTail::FileTail(fs::path path, bool fromEnd) : path_(std::move(path)), init_(fromEnd) {}

std::string FileTail::readNew() {
  std::error_code ec;
  auto size = fs::file_size(path_, ec);
  if (ec) return {};
  if (init_) {
    offset_ = size;
    init_ = false;
    return {};
  }
  if (size < offset_) offset_ = 0;  // truncated: Client restarted
  if (size == offset_) return {};
  std::ifstream in(path_, std::ios::binary);
  in.seekg(static_cast<std::streamoff>(offset_));
  std::string data(static_cast<std::size_t>(size - offset_), '\0');
  in.read(data.data(), static_cast<std::streamsize>(data.size()));
  data.resize(static_cast<std::size_t>(in.gcount()));
  offset_ += data.size();
  return data;
}

}  // namespace tcg::platform
