// tcg commands on the Client's files and memory, without the Daemon.
#include "apps/cli/cli.h"
#include "features/hunting_grounds.h"
#include "game/client_prep.h"
#include "game/mobs.h"
#include "game/obstacles.h"
#include "game/pck.h"
#include "game/reader.h"
#include "platform/dump.h"
#include "platform/files.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace tcg::cli {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
constexpr const char* kSolidsFile = "solids-world.bin";

json readState(int pid) {
  tcg::platform::ProcMemory mem(pid);
  if (!mem.ok()) return {{"error", "cannot open memory (errno " + std::to_string(mem.error()) + ")"}};
  tcg::game::GameReader r(mem);
  auto host = r.host();
  if (!host) return {{"error", "host not found (not in world, or layout changed)"}};
  json j = {{"position", {host->position.x, host->position.y, host->position.z}}};
  if (auto a = r.action(*host)) j["action"] = {{"kind", static_cast<int>(a->kind)}, {"gather_tid", a->gatherTid}};
  if (auto m = r.mines(*host)) {
    json arr = json::array();
    for (auto& x : *m)
      arr.push_back({{"id", x.id},
                     {"tid", x.tid},
                     {"name", x.info->name},
                     {"category", tcg::game::categoryName(x.info->category)},
                     {"distance_m", tcg::game::distance2d(host->position, x.position)}});
    j["mines"] = arr;
  }
  return j;
}

std::vector<std::byte> load(const fs::path& p) {
  auto s = tcg::platform::readFile(p);
  if (!s) throw std::runtime_error("cannot read " + p.string());
  std::vector<std::byte> b(s->size());
  std::memcpy(b.data(), s->data(), s->size());
  return b;
}
}  // namespace

int pckCommand(const Args& a) {
  auto& p = a.positional;
  if (p.size() >= 3 && p[1] == "list") {
    tcg::game::Pck pck(p[2]);
    json arr = json::array();
    for (auto& e : pck.entries()) arr.push_back({{"path", e.path}, {"size", e.size}, {"csize", e.csize}});
    return print(arr);
  }
  if (p.size() == 5 && p[1] == "extract") {
    tcg::game::Pck pck(p[2]);
    auto* e = pck.find(tcg::game::toLower(p[3]));
    if (!e) return print({{"error", "not found: " + p[3]}});
    auto data = pck.read(*e);
    std::ofstream(p[4], std::ios::binary)
        .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return print({{"extracted", p[3]}, {"bytes", data.size()}});
  }
  if (p.size() >= 5 && p[1] == "replace") {
    tcg::game::Pck pck(p[2]);
    std::map<std::string, std::vector<std::byte>> files;
    for (std::size_t i = 4; i < p.size(); ++i) {
      auto eq = p[i].find('=');
      if (eq == std::string::npos) return print({{"error", "expected ARCHIVE_PATH=LOCAL_FILE"}});
      files[p[i].substr(0, eq)] = load(p[i].substr(eq + 1));
    }
    pck.replace(p[3], files);
    return print({{"written", p[3]}, {"files", files.size()}});
  }
  return print({{"error", "usage: tcg pck list FILE | extract FILE PATH OUT | replace FILE OUT PATH=LOCAL..."}});
}

int huntingGroundsCommand(const Args& a) {
  auto c = account(a);
  auto data = tcg::game::loadMobData(c.original);
  tcg::features::GroundFilter f;
  f.xMin = std::stod(a.flag("x-min", "2000"));
  f.xMax = std::stod(a.flag("x-max", "3100"));
  f.zMin = std::stod(a.flag("z-min", "-3500"));
  f.zMax = std::stod(a.flag("z-max", "-2650"));
  json arr = json::array();
  for (const auto& g : tcg::features::buildHuntingGrounds(data, f)) {
    json pts = json::array();
    for (auto& [x, z] : g.points) pts.push_back({x, z});
    arr.push_back({{"id", g.id},
                   {"tid", g.tid},
                   {"name", g.name},
                   {"level", g.level},
                   {"hp", g.hp},
                   {"exp", g.exp},
                   {"aggressive", g.aggressive},
                   {"elite", g.elite},
                   {"single", g.single},
                   {"x", g.x},
                   {"z", g.z},
                   {"radius", g.radius},
                   {"points", pts}});
  }
  return print({{"monsters", data.monsters.size()}, {"spawns", data.spawns.size()}, {"grounds", arr}});
}

// Reads the original Client, about 20 s; every Account shares the file.
// tcg probe X,Y,Z [X,Y,Z ...]: world coordinates. Every floor at each point, and from the first point
// to each other one the metres to the first solid (null: clear).
int probeCommand(const Args& a) {
  auto map = tcg::game::HullMap::open(account(a).runDir.parent_path() / "shared" / kSolidsFile);
  if (!map) return print({{"error", "no solids file: run tcg world-obstacles"}});
  float from[3] = {};
  auto points = nlohmann::json::array();
  for (std::size_t i = 1; i < a.positional.size(); ++i) {  // 0 is the command
    float p[3] = {};
    if (std::sscanf(a.positional[i].c_str(), "%f,%f,%f", &p[0], &p[1], &p[2]) != 3)
      return print({{"error", "expected X,Y,Z: " + a.positional[i]}});
    if (i == 1) std::copy(std::begin(p), std::end(p), std::begin(from));
    auto levels = nlohmann::json::array();
    for (const auto& s : map->levels(p[0], p[2])) levels.push_back({s.bottom, s.top});
    auto hit = i > 1 ? map->hit(from, p) : std::nullopt;
    points.push_back({{"levels", levels}, {"hit_m", hit ? nlohmann::json(*hit) : nlohmann::json()}});
  }
  return print({{"points", points}});
}

int worldObstaclesCommand(const Args& a) {
  auto c = account(a);
  tcg::game::ObstacleStats s;
  tcg::game::HullMap solids;
  auto map = tcg::game::buildObstacles(c.original, "world", &s, &solids);
  auto path = c.runDir.parent_path() / "shared" / "obstacles-world.bin";
  if (!map.save(path)) return print({{"error", "cannot write " + path.string()}});
  auto solidsPath = path.parent_path() / kSolidsFile;
  if (!solids.save(solidsPath)) return print({{"error", "cannot write " + solidsPath.string()}});
  return print(
      {{"file", path.string()}, {"models", s.models}, {"with_hulls", s.withHulls}, {"hulls", s.hulls}, {"cells", map.covered()}});
}

int prepareClientCommand(const Args& a) {
  auto c = account(a);
  fs::path root = a.flag("root", fs::current_path().string());
  tcg::game::PrepareOptions po{
      c.original, c.copy,           root / "bridge" / "autogather.lua", root / "bridge" / "interfaces" / "autogather.xml",
      {},         c.noTreeCollision};
  if (c.executor == tcg::config::AccountConfig::Executor::Payload) {
    po.payloadDll = root / "build" / "payload" / "version.dll";
    if (!fs::exists(po.payloadDll)) return print({{"error", "build the Payload first: scripts/build-payload"}});
  }
  auto r = tcg::game::prepareClient(po);
  return print({{"copy", c.copy.string()}, {"copied", r.copied}, {"steps", r.steps}});
}

int readStateCommand(const Args& a) { return print(readState(std::stoi(a.flag("pid", "0")))); }

int dumpCommand(const Args& a) {
  auto st = tcg::platform::writeProcessDump(std::stoi(a.flag("pid", "0")), a.flag("out", "memory.tcgdump.zst"));
  return print(
      {{"regions", st.regions}, {"raw_bytes", st.rawBytes}, {"file_bytes", st.fileBytes}, {"unreadable", st.unreadableRegions}});
}

int dumpInfoCommand(const Args& a) {
  if (a.positional.size() != 2) return print({{"error", "usage: tcg dump-info FILE"}});
  auto img = tcg::platform::loadDump(a.positional[1]);
  return print({{"regions", img.regionCount()}, {"bytes", img.totalBytes()}});
}

}  // namespace tcg::cli
