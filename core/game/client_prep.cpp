#include "game/client_prep.h"

#include "game/navigator_blob.h"  // generated: assembled core/inject/patches/navigator.s
#include "game/offsets.h"         // generated
#include "game/pck.h"
#include "platform/files.h"
#include "platform/process.h"

#include <openssl/evp.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace tcg::game {

namespace fs = std::filesystem;
namespace off = tcg::offsets;

namespace {

std::vector<std::byte> fromHex(std::string_view hex) {
  std::vector<std::byte> out;
  std::string digits;
  for (char c : hex)
    if (c != ' ') digits += c;
  for (std::size_t i = 0; i + 1 < digits.size(); i += 2)
    out.push_back(static_cast<std::byte>(std::stoi(digits.substr(i, 2), nullptr, 16)));
  return out;
}

std::vector<std::byte> readBytes(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in) throw std::runtime_error("cannot read " + p.string());
  std::vector<char> raw((std::istreambuf_iterator<char>(in)), {});
  std::vector<std::byte> out(raw.size());
  std::memcpy(out.data(), raw.data(), raw.size());
  return out;
}

void writeBytes(const fs::path& p, const std::vector<std::byte>& data) {
  fs::path tmp = p;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!out) throw std::runtime_error("cannot write " + tmp.string());
  }
  fs::rename(tmp, p);
}

std::size_t countOf(const std::vector<std::byte>& hay, const std::vector<std::byte>& needle, std::size_t* first) {
  std::size_t n = 0;
  auto it = hay.begin();
  while ((it = std::search(it, hay.end(), needle.begin(), needle.end())) != hay.end()) {
    if (n == 0 && first) *first = static_cast<std::size_t>(it - hay.begin());
    ++n;
    ++it;
  }
  return n;
}

std::vector<std::byte> toBytes(const std::string& s) {
  std::vector<std::byte> b(s.size());
  std::memcpy(b.data(), s.data(), s.size());
  return b;
}

std::string toString(const std::vector<std::byte>& b) { return std::string(reinterpret_cast<const char*>(b.data()), b.size()); }

std::string utf16le(const std::string& ascii) {
  std::string out;
  for (char c : ascii) {
    out += c;
    out += '\0';
  }
  return out;
}

bool clientRunningIn(const fs::path& dir) {
  for (auto& e : fs::directory_iterator("/proc")) {
    auto name = e.path().filename().string();
    if (name.empty() || !std::all_of(name.begin(), name.end(), ::isdigit)) continue;
    int pid = std::stoi(name);
    auto comm = platform::readComm(pid);
    std::transform(comm.begin(), comm.end(), comm.begin(), ::tolower);
    if (comm.rfind("elementclient", 0) != 0) continue;
    std::error_code ec;
    if (fs::equivalent(fs::read_symlink(e.path() / "cwd", ec), dir, ec)) return true;
  }
  return false;
}

}  // namespace

std::string sha256Hex(const std::vector<std::byte>& data) {
  unsigned char md[EVP_MAX_MD_SIZE];
  unsigned int len = 0;
  EVP_Digest(data.data(), data.size(), md, &len, EVP_sha256(), nullptr);
  static const char* k = "0123456789abcdef";
  std::string out;
  for (unsigned i = 0; i < len; ++i) {
    out += k[md[i] >> 4];
    out += k[md[i] & 15];
  }
  return out;
}

std::vector<std::byte> patchExecutable(const std::vector<std::byte>& original) {
  if (sha256Hex(original) != off::kClientSha256) throw std::runtime_error("executable is not build 2457");
  auto image = original;
  auto before = fromHex(off::patches::pickup_arity_before);
  auto after = fromHex(off::patches::pickup_arity_after);
  std::size_t at = 0;
  if (before.size() != after.size() || countOf(image, before, &at) != 1)
    throw std::runtime_error("Pickup call site not found exactly once");
  std::copy(after.begin(), after.end(), image.begin() + static_cast<std::ptrdiff_t>(at));

  std::size_t fileOff = off::patches::navigator_address - off::kTextVaToFile;
  auto expect = fromHex(off::patches::navigator_expect);
  if (tcg::embedded::kNavigatorPatch.size() != off::patches::navigator_size)
    throw std::runtime_error("navigator blob size mismatch");
  if (fileOff + off::patches::navigator_size > image.size() ||
      !std::equal(expect.begin(), expect.end(), image.begin() + static_cast<std::ptrdiff_t>(fileOff)))
    throw std::runtime_error("MoveTo body does not match build 2457");
  for (std::size_t i = 0; i < tcg::embedded::kNavigatorPatch.size(); ++i)
    image[fileOff + i] = static_cast<std::byte>(tcg::embedded::kNavigatorPatch[i]);
  return image;
}

namespace {

// The copy's executable is the original, ours, or the older one-patch state written by the retired
// Python tool; anything else is not ours to overwrite.
void checkExecutable(const std::vector<std::byte>& original, const std::vector<std::byte>& patched,
                     const std::vector<std::byte>& current) {
  if (current != original && current != patched && sha256Hex(current) != sha256Hex(patched)) {
    auto onlyPickup = original;
    auto before = fromHex(off::patches::pickup_arity_before);
    auto after = fromHex(off::patches::pickup_arity_after);
    std::size_t at = 0;
    countOf(onlyPickup, before, &at);
    std::copy(after.begin(), after.end(), onlyPickup.begin() + static_cast<std::ptrdiff_t>(at));
    if (current != onlyPickup) throw std::runtime_error("Client copy executable was modified by someone else");
  }
}

// trees.pck <-> grasses.pck (reflink copies of the originals; never renames the originals).
void placeTrees(const PrepareOptions& o, PrepareReport& r) {
  auto place = [&](const char* from, const char* to) {
    fs::path tmp = o.copy / (std::string(to) + ".tcgtmp");
    fs::copy_file(o.original / from, tmp, fs::copy_options::overwrite_existing);
    fs::rename(tmp, o.copy / to);
  };
  bool swapped = fs::file_size(o.copy / "trees.pck") == fs::file_size(o.original / "grasses.pck");
  if (o.swapTreesGrasses != swapped) {
    place("trees.pck", o.swapTreesGrasses ? "grasses.pck" : "trees.pck");
    place("grasses.pck", o.swapTreesGrasses ? "trees.pck" : "grasses.pck");
  }
  r.steps.push_back(o.swapTreesGrasses ? "trees.pck/grasses.pck swapped (no tree collision)" : "trees.pck/grasses.pck original");
}

// Payload: pristine archives, no Bridge script, proxy DLL next to the executable.
void installPayload(const PrepareOptions& o, const fs::path& script) {
  for (const char* pck : {"interfaces.pck", "configs.pck"}) {
    fs::copy_file(o.original / pck, o.copy / (std::string(pck) + ".tcgtmp"), fs::copy_options::overwrite_existing);
    fs::rename(o.copy / (std::string(pck) + ".tcgtmp"), o.copy / pck);
  }
  fs::remove(script);
  fs::copy_file(o.payloadDll, o.copy / "version.dll", fs::copy_options::overwrite_existing);
}

// interfaces.pck: register the hidden Bridge dialog.
void registerBridgeWindow(const PrepareOptions& o, PrepareReport& r) {
  Pck pck(o.original / "interfaces.pck");
  std::map<std::string, std::vector<std::byte>> files;
  for (const char* dcf : {"interfaces\\ingame.dcf", "interfaces\\ingame-v1.dcf"}) {
    auto* e = pck.find(dcf);
    if (!e) throw std::runtime_error(std::string("missing ") + dcf);
    auto text = toString(pck.read(*e));
    if (toLower(text).find("autogather.xml") != std::string::npos)
      throw std::runtime_error("Bridge window already registered in original");
    while (!text.empty() && (text.back() == '\r' || text.back() == '\n')) text.pop_back();
    text += "\r\nautogather.xml -10000 -10000 1\r\n";
    files[dcf] = toBytes(text);
  }
  files["interfaces\\autogather.xml"] = readBytes(o.bridgeXml);
  fs::path tmp = o.copy / "interfaces.pck.tcgtmp";
  pck.replace(tmp, files);
  fs::rename(tmp, o.copy / "interfaces.pck");
  r.steps.push_back("interfaces.pck: Bridge window registered");
}

// configs.pck: register_script = 1 under [Settings] (UTF-16LE file).
void enableScripts(const PrepareOptions& o, PrepareReport& r) {
  Pck pck(o.original / "configs.pck");
  const std::string path = "configs\\element_client.cfg";
  auto* e = pck.find(path);
  if (!e) throw std::runtime_error("missing " + path);
  auto text = toString(pck.read(*e));
  auto section = utf16le("[Settings]");
  auto first = text.find(section);
  if (first == std::string::npos || text.find(section, first + 1) != std::string::npos ||
      toLower(text).find(utf16le("register_script")) != std::string::npos)
    throw std::runtime_error("unexpected element_client.cfg layout");
  text.insert(first + section.size(), utf16le("\r\nregister_script = 1"));
  fs::path tmp = o.copy / "configs.pck.tcgtmp";
  pck.replace(tmp, {{path, toBytes(text)}});
  fs::rename(tmp, o.copy / "configs.pck");
  r.steps.push_back("configs.pck: scripts enabled");
}

}  // namespace

PrepareReport prepareClient(const PrepareOptions& o) {
  PrepareReport r;
  if (fs::is_symlink(o.copy)) throw std::runtime_error("Client copy must not be a symlink");
  if (!fs::exists(o.copy)) {
    fs::create_directories(o.copy.parent_path());
    auto res = platform::run({"cp", "-a", "--reflink=auto", fs::canonical(o.original).string(), o.copy.string()},
                             std::chrono::minutes(30));
    if (res.exitCode != 0) throw std::runtime_error("copying the Client failed");
    r.copied = true;
    r.steps.push_back("copied original install");
  }
  if (clientRunningIn(fs::canonical(o.copy))) throw std::runtime_error("a Client is running from this copy; close it first");

  const fs::path exe = "ELEMENTCLIENT.EXE";
  auto original = readBytes(o.original / exe);
  auto patched = patchExecutable(original);
  checkExecutable(original, patched, readBytes(o.copy / exe));
  placeTrees(o, r);
  const bool payload = !o.payloadDll.empty();
  fs::path script = o.copy / "script" / "interfaces" / "autogather.lua";
  if (payload) {
    installPayload(o, script);
    writeBytes(o.copy / exe, patched);
    r.steps.push_back("executable patched (Pickup arity, navigator)");
    r.steps.push_back("Payload installed (version.dll); Lua Bridge removed");
    return r;
  }
  fs::remove(o.copy / "version.dll");
  registerBridgeWindow(o, r);
  enableScripts(o, r);
  writeBytes(o.copy / exe, patched);
  r.steps.push_back("executable patched (Pickup arity, navigator)");
  fs::create_directories(script.parent_path());
  fs::copy_file(o.bridgeLua, script, fs::copy_options::overwrite_existing);
  r.steps.push_back("Bridge script installed");
  return r;
}

}  // namespace tcg::game
