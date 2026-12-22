#include "features/air_path.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace tcg::features {
namespace {

double dist(Point2 a, Point2 b) { return std::hypot(a.x - b.x, a.z - b.z); }

// Parameter t along a-b where it crosses c-d, if it does (u along c-d in 0..1 too).
std::optional<std::pair<double, double>> cross(Point2 a, Point2 b, Point2 c, Point2 d) {
  double rx = b.x - a.x, rz = b.z - a.z, sx = d.x - c.x, sz = d.z - c.z;
  double den = rx * sz - rz * sx;
  if (std::fabs(den) < 1e-9) return std::nullopt;  // parallel
  double t = ((c.x - a.x) * sz - (c.z - a.z) * sx) / den;
  double u = ((c.x - a.x) * rz - (c.z - a.z) * rx) / den;
  if (t < 0 || t > 1 || u < 0 || u > 1) return std::nullopt;
  return std::pair{t, u};
}

constexpr double kJunctionM = 25;  // trail ends this close to another trail's point meet there

}  // namespace

bool segmentClear(const AirLayers& l, Point2 a, Point2 b) {
  for (auto& poly : l.avoid) {
    if (poly.size() < 3 || insidePolygon(poly, a) || insidePolygon(poly, b)) continue;
    for (std::size_t i = 0; i < poly.size(); ++i)
      if (cross(a, b, poly[i], poly[(i + 1) % poly.size()])) return false;
  }
  return true;
}

std::vector<AirPoint> airPath(const AirLayers& l, Point2 from, Point2 to) {
  AirPoint goalPoint{to.x, to.z, 0};
  if (segmentClear(l, from, to)) return {goalPoint};
  // Trail graph: every trail point, plus a node where two trail segments cross.
  std::vector<Point2> nodes;
  std::vector<double> alts;
  std::vector<std::vector<std::pair<std::size_t, double>>> adj;
  auto addNode = [&](Point2 p, double alt = 0) {
    nodes.push_back(p);
    alts.push_back(alt);
    adj.emplace_back();
    return nodes.size() - 1;
  };
  auto link = [&](std::size_t a, std::size_t b) {
    if (a == b) return;
    double d = dist(nodes[a], nodes[b]);
    adj[a].push_back({b, d});
    adj[b].push_back({a, d});
  };
  struct Seg {
    std::size_t a, b;
    std::vector<std::pair<double, std::size_t>> splits;  // (t, node)
  };
  std::vector<Seg> segs;
  for (auto& t : l.trails) {
    if (t.size() < 2) continue;
    std::size_t prev = addNode({t[0].x, t[0].z}, t[0].alt);
    for (std::size_t i = 1; i < t.size(); ++i) {
      std::size_t cur = addNode({t[i].x, t[i].z}, t[i].alt);
      segs.push_back({prev, cur, {}});
      prev = cur;
    }
  }
  std::size_t trailNodes = nodes.size();
  for (std::size_t i = 0; i < segs.size(); ++i)
    for (std::size_t j = i + 1; j < segs.size(); ++j) {
      auto& s = segs[i];
      auto& u = segs[j];
      if (s.a == u.a || s.a == u.b || s.b == u.a || s.b == u.b) continue;  // neighbours on one trail
      if (auto c = cross(nodes[s.a], nodes[s.b], nodes[u.a], nodes[u.b])) {
        Point2 p{nodes[s.a].x + c->first * (nodes[s.b].x - nodes[s.a].x),
                 nodes[s.a].z + c->first * (nodes[s.b].z - nodes[s.a].z)};
        std::size_t n = addNode(p, std::max({alts[s.a], alts[s.b], alts[u.a], alts[u.b]}));
        s.splits.push_back({c->first, n});
        u.splits.push_back({c->second, n});
      }
    }
  for (auto& s : segs) {
    std::sort(s.splits.begin(), s.splits.end());
    std::size_t prev = s.a;
    for (auto& [t, n] : s.splits) {
      link(prev, n);
      prev = n;
    }
    link(prev, s.b);
  }
  for (std::size_t i = 0; i < trailNodes; ++i)  // drawn ends that almost touch another trail
    for (std::size_t j = i + 1; j < trailNodes; ++j)
      if (dist(nodes[i], nodes[j]) <= kJunctionM) link(i, j);
  if (nodes.empty()) return {goalPoint};
  // Start and goal reach every trail node they see without crossing a zone.
  std::size_t start = addNode(from), goal = addNode(to);
  for (std::size_t i = 0; i < start; ++i) {
    if (segmentClear(l, from, nodes[i])) link(start, i);
    if (segmentClear(l, nodes[i], to)) link(i, goal);
  }
  // Dijkstra (a few hundred nodes at most).
  std::vector<double> best(nodes.size(), std::numeric_limits<double>::infinity());
  std::vector<std::size_t> back(nodes.size(), nodes.size());
  std::vector<bool> done(nodes.size(), false);
  best[start] = 0;
  for (;;) {
    std::size_t u = nodes.size();
    for (std::size_t i = 0; i < nodes.size(); ++i)
      if (!done[i] && std::isfinite(best[i]) && (u == nodes.size() || best[i] < best[u])) u = i;
    if (u == nodes.size() || u == goal) break;
    done[u] = true;
    for (auto [v, d] : adj[u])
      if (best[u] + d < best[v]) {
        best[v] = best[u] + d;
        back[v] = u;
      }
  }
  if (!std::isfinite(best[goal])) return {goalPoint};
  std::vector<std::size_t> chain;
  for (std::size_t n = goal; n != start; n = back[n]) chain.push_back(n);
  std::reverse(chain.begin(), chain.end());
  std::vector<AirPoint> out;
  std::size_t prev = start;
  for (std::size_t n : chain) {
    // On the trail, the leg flies at the higher of its two ends; the legs onto and off it, at the end's own.
    bool onTrail = prev != start && n != goal;
    double alt = onTrail ? std::max(alts[prev], alts[n]) : n == goal ? 0 : alts[n];
    out.push_back({nodes[n].x, nodes[n].z, alt});
    prev = n;
  }
  return out;
}

double pathLengthM(Point2 from, const std::vector<AirPoint>& path) {
  double total = 0;
  for (const auto& p : path) {
    total += dist(from, {p.x, p.z});
    from = {p.x, p.z};
  }
  return total;
}

}  // namespace tcg::features
