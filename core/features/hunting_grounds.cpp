#include "features/hunting_grounds.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>

namespace tcg::features {

std::vector<HuntingGround> buildHuntingGrounds(const game::MobData& data, const GroundFilter& f) {
  std::unordered_map<std::uint32_t, const game::MonsterTemplate*> byTid;
  for (const auto& m : data.monsters) byTid.emplace(m.tid, &m);
  std::map<std::uint32_t, std::vector<std::pair<double, double>>> pts;
  for (const auto& s : data.spawns) {
    if (s.map != f.map || s.x < f.xMin || s.x > f.xMax || s.z < f.zMin || s.z > f.zMax) continue;
    auto it = byTid.find(s.tid);
    if (it == byTid.end() || it->second->exp < f.minExp) continue;
    pts[s.tid].emplace_back(s.x, s.z);
  }
  std::vector<HuntingGround> out;
  for (auto& [tid, ps] : pts) {
    const auto& t = *byTid.at(tid);
    // single-linkage clustering
    std::vector<int> label(ps.size(), -1);
    int clusters = 0;
    for (std::size_t i = 0; i < ps.size(); ++i) {
      if (label[i] >= 0) continue;
      std::vector<std::size_t> stack{i};
      label[i] = clusters;
      while (!stack.empty()) {
        auto c = stack.back();
        stack.pop_back();
        for (std::size_t j = 0; j < ps.size(); ++j)
          if (label[j] < 0 && std::hypot(ps[c].first - ps[j].first, ps[c].second - ps[j].second) <= f.linkM) {
            label[j] = clusters;
            stack.push_back(j);
          }
      }
      ++clusters;
    }
    for (int k = 0; k < clusters; ++k) {
      HuntingGround g;
      g.id = std::to_string(tid) + "-" + std::to_string(k + 1);
      g.tid = tid;
      g.name = t.name;
      g.level = t.level;
      g.hp = t.hp;
      g.exp = t.exp;
      g.aggressive = t.aggressive;
      g.xMin = g.zMin = 1e9;
      g.xMax = g.zMax = -1e9;
      for (std::size_t i = 0; i < ps.size(); ++i) {
        if (label[i] != k) continue;
        g.points.push_back(ps[i]);
        g.x += ps[i].first;
        g.z += ps[i].second;
        g.xMin = std::min(g.xMin, ps[i].first);
        g.xMax = std::max(g.xMax, ps[i].first);
        g.zMin = std::min(g.zMin, ps[i].second);
        g.zMax = std::max(g.zMax, ps[i].second);
      }
      g.x /= double(g.points.size());
      g.z /= double(g.points.size());
      for (auto& p : g.points) g.radius = std::max(g.radius, std::hypot(p.first - g.x, p.second - g.z));
      g.single = g.points.size() == 1;
      out.push_back(std::move(g));
    }
  }
  std::map<int, int> weakest;  // level -> lowest HP among grounds of that level
  for (const auto& g : out) {
    auto [it, fresh] = weakest.emplace(g.level, g.hp);
    if (!fresh) it->second = std::min(it->second, g.hp);
  }
  for (auto& g : out) g.elite = g.hp >= 2 * weakest[g.level];
  std::sort(out.begin(), out.end(),
            [](const auto& a, const auto& b) { return a.level != b.level ? a.level < b.level : a.id < b.id; });
  return out;
}

}  // namespace tcg::features
