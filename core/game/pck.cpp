#include "game/pck.h"

#include <iconv.h>
#include <zlib.h>
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace tcg::game {

namespace {

constexpr std::uint32_t kKey1 = 0xa8937462, kKey2 = 0xf1a43653, kVersion = 0x00020002;
constexpr std::size_t kTrailer = 280, kRecord = 0x114, kPathLen = 260;

std::uint32_t u32at(const std::vector<std::byte>& b, std::size_t pos) {
  std::uint32_t v;
  std::memcpy(&v, b.data() + pos, 4);
  return v;
}

void putU32(std::vector<std::byte>& b, std::size_t pos, std::uint32_t v) { std::memcpy(b.data() + pos, &v, 4); }

std::vector<std::byte> inflate(const std::byte* data, std::size_t n, std::size_t expected) {
  std::vector<std::byte> out(expected ? expected : n * 8 + 1024);
  uLongf len = static_cast<uLongf>(out.size());
  int rc = ::uncompress(reinterpret_cast<Bytef*>(out.data()), &len, reinterpret_cast<const Bytef*>(data), static_cast<uLong>(n));
  if (rc != Z_OK) throw std::runtime_error("pck: inflate failed");
  out.resize(len);
  return out;
}

std::vector<std::byte> deflate(const std::vector<std::byte>& data, int level) {
  uLongf len = ::compressBound(static_cast<uLong>(data.size()));
  std::vector<std::byte> out(len);
  if (::compress2(reinterpret_cast<Bytef*>(out.data()), &len, reinterpret_cast<const Bytef*>(data.data()),
                  static_cast<uLong>(data.size()), level) != Z_OK)
    throw std::runtime_error("pck: deflate failed");
  out.resize(len);
  return out;
}

std::string gbkToUtf8(const std::string& in) {
  iconv_t cd = ::iconv_open("UTF-8", "GBK");
  if (cd == reinterpret_cast<iconv_t>(-1)) return in;
  std::string out(in.size() * 4 + 4, '\0');
  char* src = const_cast<char*>(in.data());
  std::size_t srcLeft = in.size(), dstLeft = out.size();
  char* dst = out.data();
  if (::iconv(cd, &src, &srcLeft, &dst, &dstLeft) == static_cast<std::size_t>(-1)) {
    ::iconv_close(cd);
    return in;
  }
  ::iconv_close(cd);
  out.resize(out.size() - dstLeft);
  return out;
}

std::vector<std::byte> encodeRecord(const std::string& rawPath, std::uint32_t offset, std::uint32_t size, std::uint32_t csize) {
  if (rawPath.size() >= kPathLen) throw std::runtime_error("pck: path too long: " + rawPath);
  std::vector<std::byte> rec(kRecord);
  std::memcpy(rec.data(), rawPath.data(), rawPath.size());
  putU32(rec, 260, offset);
  putU32(rec, 264, size);
  putU32(rec, 268, csize);
  auto packed = deflate(rec, 1);
  const auto& body = packed.size() < kRecord ? packed : rec;
  std::vector<std::byte> out(8);
  putU32(out, 0, static_cast<std::uint32_t>(body.size()) ^ kKey1);
  putU32(out, 4, static_cast<std::uint32_t>(body.size()) ^ kKey2);
  out.insert(out.end(), body.begin(), body.end());
  return out;
}

}  // namespace

std::string toLower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::vector<std::byte> Pck::readAt(std::uint64_t pos, std::size_t n) {
  std::vector<std::byte> b(n);
  std::size_t done = 0;
  auto part = [&](std::ifstream& in, std::uint64_t from, std::uint64_t left) {
    auto want = static_cast<std::size_t>(std::min<std::uint64_t>(n - done, left));
    in.clear();
    in.seekg(static_cast<std::streamoff>(from));
    in.read(reinterpret_cast<char*>(b.data() + done), static_cast<std::streamsize>(want));
    done += static_cast<std::size_t>(in.gcount());
  };
  if (pos < firstSize_) part(in_, pos, firstSize_ - pos);
  if (done < n && rest_.is_open() && pos + done >= firstSize_) part(rest_, pos + done - firstSize_, size_ - pos - done);
  if (done != n) throw std::runtime_error("pck: short read");
  return b;
}

Pck::Pck(const std::filesystem::path& file) : file_(file), in_(file, std::ios::binary) {
  if (!in_) throw std::runtime_error("pck: cannot open " + file.string());
  size_ = firstSize_ = std::filesystem::file_size(file);
  auto rest = file;
  rest.replace_extension(".pkx");
  if (rest != file && std::filesystem::exists(rest)) {
    rest_.open(rest, std::ios::binary);
    size_ += std::filesystem::file_size(rest);
  }
  trailer_ = readAt(size_ - kTrailer, kTrailer);
  std::uint32_t count = u32at(trailer_, kTrailer - 8);
  if (u32at(trailer_, kTrailer - 4) != kVersion) throw std::runtime_error("pck: unsupported version");
  tableStart_ = u32at(trailer_, 8) ^ kKey1;
  if (tableStart_ > size_ - kTrailer) throw std::runtime_error("pck: table beyond the file");
  auto table = readAt(tableStart_, static_cast<std::size_t>(size_ - kTrailer - tableStart_));
  std::size_t pos = 0;
  for (std::uint32_t i = 0; i < count; ++i) {
    if (table.size() - pos < 8) throw std::runtime_error("pck: table cut short");
    std::uint32_t len = u32at(table, pos) ^ kKey1;
    if (len != (u32at(table, pos + 4) ^ kKey2)) throw std::runtime_error("pck: entry size check failed");
    if (len > table.size() - pos - 8) throw std::runtime_error("pck: table cut short");
    PckEntry e;
    e.block.assign(table.begin() + static_cast<std::ptrdiff_t>(pos), table.begin() + static_cast<std::ptrdiff_t>(pos + 8 + len));
    auto rec =
        len < kRecord ? inflate(e.block.data() + 8, len, kRecord) : std::vector<std::byte>(e.block.begin() + 8, e.block.end());
    if (rec.size() < kRecord) throw std::runtime_error("pck: short entry");
    auto nul = std::find(rec.begin(), rec.begin() + kPathLen, std::byte{0});
    e.rawPath.assign(reinterpret_cast<const char*>(rec.data()), static_cast<std::size_t>(nul - rec.begin()));
    e.path = gbkToUtf8(e.rawPath);
    e.offset = u32at(rec, 260);
    e.size = u32at(rec, 264);
    e.csize = u32at(rec, 268);
    entries_.push_back(std::move(e));
    pos += 8 + len;
  }
  if (pos != table.size()) throw std::runtime_error("pck: trailing bytes in table");
}

std::vector<std::byte> Pck::read(const PckEntry& e) {
  auto data = readAt(e.offset, e.csize);
  return e.csize < e.size ? inflate(data.data(), data.size(), e.size) : data;
}

const PckEntry* Pck::find(const std::string& pathLower) const {
  for (auto& e : entries_)
    if (toLower(e.path) == pathLower) return &e;
  return nullptr;
}

void Pck::replace(const std::filesystem::path& out, const std::map<std::string, std::vector<std::byte>>& files) {
  if (std::filesystem::absolute(out) == std::filesystem::absolute(file_))
    throw std::runtime_error("pck: out must differ from in");
  if (rest_.is_open()) throw std::runtime_error("pck: cannot rewrite an archive split in .pck and .pkx");
  std::filesystem::copy_file(file_, out, std::filesystem::copy_options::overwrite_existing);
  std::filesystem::resize_file(out, tableStart_);
  std::fstream o(out, std::ios::binary | std::ios::in | std::ios::out);
  std::vector<std::vector<std::byte>> blocks;
  for (auto& e : entries_) blocks.push_back(e.block);
  std::uint64_t pos = tableStart_;
  o.seekp(static_cast<std::streamoff>(pos));
  for (auto& [path, data] : files) {
    auto packed = deflate(data, 1);
    const auto& stored = packed.size() < data.size() ? packed : data;
    o.write(reinterpret_cast<const char*>(stored.data()), static_cast<std::streamsize>(stored.size()));
    std::string lower = toLower(path);
    std::size_t idx = entries_.size();
    for (std::size_t i = 0; i < entries_.size(); ++i)
      if (toLower(entries_[i].path) == lower) idx = i;
    std::string raw = idx < entries_.size() ? entries_[idx].rawPath : lower;
    auto block = encodeRecord(raw, static_cast<std::uint32_t>(pos), static_cast<std::uint32_t>(data.size()),
                              static_cast<std::uint32_t>(stored.size()));
    if (idx < entries_.size())
      blocks[idx] = block;
    else
      blocks.push_back(block);
    pos += stored.size();
  }
  if (pos > 0x7fffffff) throw std::runtime_error("pck: package would exceed 2 GB");
  std::uint64_t tablePos = pos;
  for (auto& b : blocks) {
    o.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    pos += b.size();
  }
  auto trailer = trailer_;
  putU32(trailer, 8, static_cast<std::uint32_t>(tablePos) ^ kKey1);
  putU32(trailer, kTrailer - 8, static_cast<std::uint32_t>(blocks.size()));
  o.write(reinterpret_cast<const char*>(trailer.data()), static_cast<std::streamsize>(trailer.size()));
  pos += trailer.size();
  std::uint32_t total = static_cast<std::uint32_t>(pos);
  o.seekp(4);
  o.write(reinterpret_cast<const char*>(&total), 4);
}

}  // namespace tcg::game
