// SPDX-License-Identifier: Apache-2.0
// The mock run of docs/STRUCTURES.md (issue #110), without a simulator.
//
// Two matrices, a periodic lattice and a random fibre network, are remodelled
// at random by cuts, deposits and cross-links, and written after every round
// in three layouts through abm-io's own checkpoint writer:
//   N3  a structure kind: a node table and a segment table, each row with its
//       own identifier; written in identifier order and in spatial order;
//   N1  nodes as an agent type and segments as a relation (an edge table,
//       which has no identifier of its own);
//   F   fields on a grid: density and orientation tensor per voxel.
// It measures bytes, identity stability, exact restore and resume, segments
// cut by partitions of 2 to 64 subdomains, segments examined by a local
// query (counted), and what F loses of alignment and connectivity. Times are
// printed and are indicative only. Results: docs/FINDINGS.md.
//
// Everything random comes from SplitMix64 and arithmetic that IEEE 754 rounds
// exactly (no std:: distributions, no transcendental functions), so the same
// options give the same networks on every platform.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <queue>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/schema.h"

namespace mock {

// --- what a simulator would hold, and what the layouts write ---------------

struct Node {  // N3's node table and N1's agent type
  uint64_t uid = 0;
  double position[3] = {0, 0, 0};
};

struct Segment {  // N3's segment table
  uint64_t uid = 0;
  uint64_t nodes[2] = {0, 0};
  double radius = 0;
  int32_t kind = 0;  // 0 fibre or strut, 1 cross-link, 2 deposited
  int32_t born = 0;  // round of creation
};

struct Edge {  // N1's relation: source, target, then attributes
  uint64_t source = 0;
  uint64_t target = 0;
  double radius = 0;
  int32_t kind = 0;
  int32_t born = 0;
};

struct Voxel {            // F: one row per voxel
  double density = 0;     // segment length per volume, um^-2
  double orientation[6];  // length-weighted mean of d d^T: xx yy zz xy xz yz
};

struct Counters {  // the next identifiers, written to abm-io's table of them
  uint64_t next_node = 1;
  uint64_t next_segment = 1;
};

}  // namespace mock

namespace abmio {

template <>
struct TypeTraits<mock::Node> {
  static constexpr const char* kName = "mock::MatrixNode";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("uid").Reference(), &mock::Node::uid);
    v(Field("position").Unit("um"), &mock::Node::position);
  }
};

template <>
struct TypeTraits<mock::Segment> {
  static constexpr const char* kName = "mock::MatrixSegment";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("uid").Reference(), &mock::Segment::uid);
    v(Field("nodes").Reference(), &mock::Segment::nodes);
    v(Field("radius").Unit("um"), &mock::Segment::radius);
    v(Field("kind"), &mock::Segment::kind);
    v(Field("born"), &mock::Segment::born);
  }
};

template <>
struct TypeTraits<mock::Edge> {
  static constexpr const char* kName = "mock::MatrixFibre";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("source").Reference(), &mock::Edge::source);
    v(Field("target").Reference(), &mock::Edge::target);
    v(Field("radius").Unit("um"), &mock::Edge::radius);
    v(Field("kind"), &mock::Edge::kind);
    v(Field("born"), &mock::Edge::born);
  }
};

template <>
struct TypeTraits<mock::Voxel> {
  static constexpr const char* kName = "mock::MatrixField";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("density").Unit("um^-2"), &mock::Voxel::density);
    v(Field("orientation"), &mock::Voxel::orientation);
  }
};

}  // namespace abmio

namespace mock {
namespace {

using Vec = std::array<double, 3>;

Vec Sub(const Vec& a, const Vec& b) {
  return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
Vec Add(const Vec& a, const Vec& b) {
  return {a[0] + b[0], a[1] + b[1], a[2] + b[2]};
}
Vec Mul(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
double Dot(const Vec& a, const Vec& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
double Norm(const Vec& a) { return std::sqrt(Dot(a, a)); }
Vec Pos(const Node& n) { return {n.position[0], n.position[1], n.position[2]}; }

// --- random numbers ----------------------------------------------------------

struct Rng {
  uint64_t state;
  explicit Rng(uint64_t seed) : state(seed) {}
  uint64_t Next() {
    uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
  }
  double Uniform() { return static_cast<double>(Next() >> 11) * 0x1.0p-53; }
  double Uniform(double lo, double hi) { return lo + (hi - lo) * Uniform(); }
  uint64_t Below(uint64_t n) { return Next() % n; }
  Vec InBall(double r) {  // uniform in a ball, by rejection
    for (;;) {
      Vec v = {Uniform(-1, 1), Uniform(-1, 1), Uniform(-1, 1)};
      if (Dot(v, v) <= 1) {
        return Mul(v, r);
      }
    }
  }
  Vec Direction() {  // uniform on the sphere, by rejection
    for (;;) {
      Vec v = InBall(1);
      double n = Norm(v);
      if (n > 1e-3) {
        return Mul(v, 1 / n);
      }
    }
  }
  // Isotropic, tilted towards `axis` by `bias` (0 isotropic; large, aligned).
  Vec Biased(const Vec& axis, double bias) {
    Vec v = Add(Direction(), Mul(axis, bias));
    double n = Norm(v);
    return n > 1e-9 ? Mul(v, 1 / n) : axis;
  }
};

uint64_t RoundSeed(uint64_t seed, int round) {
  Rng r(seed ^ (0xd1b54a32d192ed03ULL * static_cast<uint64_t>(round + 1)));
  return r.Next();
}

// --- geometry
// -----------------------------------------------------------------

double PointSegment(const Vec& p, const Vec& a, const Vec& b) {
  Vec ab = Sub(b, a);
  double l2 = Dot(ab, ab);
  double t = l2 > 0 ? std::clamp(Dot(Sub(p, a), ab) / l2, 0.0, 1.0) : 0.0;
  return Norm(Sub(p, Add(a, Mul(ab, t))));
}

// Closest points of segments p1 + s d1 and p2 + t d2, s and t in [0, 1]
// (Ericson, Real-Time Collision Detection, 5.1.9). Returns the distance.
double SegmentSegment(const Vec& p1, const Vec& q1, const Vec& p2,
                      const Vec& q2, double* s_out, double* t_out) {
  Vec d1 = Sub(q1, p1), d2 = Sub(q2, p2), r = Sub(p1, p2);
  double a = Dot(d1, d1), e = Dot(d2, d2), f = Dot(d2, r);
  double s = 0, t = 0;
  double c = Dot(d1, r), b = Dot(d1, d2), denom = a * e - b * b;
  s = denom > 1e-12 ? std::clamp((b * f - c * e) / denom, 0.0, 1.0) : 0.0;
  t = (b * s + f) / e;
  if (t < 0) {
    t = 0;
    s = std::clamp(-c / a, 0.0, 1.0);
  } else if (t > 1) {
    t = 1;
    s = std::clamp((b - c) / a, 0.0, 1.0);
  }
  *s_out = s;
  *t_out = t;
  return Norm(Sub(Add(p1, Mul(d1, s)), Add(p2, Mul(d2, t))));
}

// Clips the line c + u d to the box [0, L]^3; false if it misses.
bool ClipToBox(const Vec& c, const Vec& d, double half, double L, double* u0,
               double* u1) {
  double lo = -half, hi = half;
  for (int k = 0; k < 3; ++k) {
    if (std::fabs(d[k]) < 1e-12) {
      if (c[k] < 0 || c[k] > L) {
        return false;
      }
      continue;
    }
    double a = (0 - c[k]) / d[k], b = (L - c[k]) / d[k];
    if (a > b) {
      std::swap(a, b);
    }
    lo = std::max(lo, a);
    hi = std::min(hi, b);
  }
  *u0 = lo;
  *u1 = hi;
  return hi - lo > 1e-6;
}

uint64_t Spread(uint64_t x) {  // 21 bits to every third bit
  x &= 0x1fffff;
  x = (x | x << 32) & 0x1f00000000ffffULL;
  x = (x | x << 16) & 0x1f0000ff0000ffULL;
  x = (x | x << 8) & 0x100f00f00f00f00fULL;
  x = (x | x << 4) & 0x10c30c30c30c30c3ULL;
  x = (x | x << 2) & 0x1249249249249249ULL;
  return x;
}

uint64_t Morton(const Vec& p, double L) {
  uint64_t key = 0;
  for (int k = 0; k < 3; ++k) {
    double q = std::clamp(p[k] / L, 0.0, 1.0 - 1e-12) * 2097152.0;
    key |= Spread(static_cast<uint64_t>(q)) << k;
  }
  return key;
}

// Eigenvalues (descending) and the first eigenvector of a symmetric 3x3
// matrix, by cyclic Jacobi rotations.
void Eigen3(const double t6[6], double lambda[3], Vec* first) {
  double a[3][3] = {
      {t6[0], t6[3], t6[4]}, {t6[3], t6[1], t6[5]}, {t6[4], t6[5], t6[2]}};
  double v[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  for (int sweep = 0; sweep < 32; ++sweep) {
    double off = a[0][1] * a[0][1] + a[0][2] * a[0][2] + a[1][2] * a[1][2];
    if (off < 1e-30) {
      break;
    }
    for (int p = 0; p < 2; ++p) {
      for (int q = p + 1; q < 3; ++q) {
        if (std::fabs(a[p][q]) < 1e-300) {
          continue;
        }
        double theta = (a[q][q] - a[p][p]) / (2 * a[p][q]);
        double t = (theta >= 0 ? 1.0 : -1.0) /
                   (std::fabs(theta) + std::sqrt(theta * theta + 1));
        double c = 1 / std::sqrt(t * t + 1), s = t * c;
        for (int k = 0; k < 3; ++k) {
          double akp = a[k][p], akq = a[k][q];
          a[k][p] = c * akp - s * akq;
          a[k][q] = s * akp + c * akq;
        }
        for (int k = 0; k < 3; ++k) {
          double apk = a[p][k], aqk = a[q][k];
          a[p][k] = c * apk - s * aqk;
          a[q][k] = s * apk + c * aqk;
        }
        for (int k = 0; k < 3; ++k) {
          double vkp = v[k][p], vkq = v[k][q];
          v[k][p] = c * vkp - s * vkq;
          v[k][q] = s * vkp + c * vkq;
        }
      }
    }
  }
  int order[3] = {0, 1, 2};
  std::sort(order, order + 3, [&a](int x, int y) { return a[x][x] > a[y][y]; });
  for (int k = 0; k < 3; ++k) {
    lambda[k] = a[order[k]][order[k]];
  }
  *first = {v[0][order[0]], v[1][order[0]], v[2][order[0]]};
}

// --- a uniform grid of bins, compressed rows ------------------------------

struct Grid {
  double cell = 1;
  int n = 1;  // bins per side
  std::vector<uint32_t> start;
  std::vector<uint32_t> items;
  int Bin(double x) const {
    return std::clamp(static_cast<int>(x / cell), 0, n - 1);
  }
  size_t Index(int i, int j, int k) const {
    return (static_cast<size_t>(i) * n + j) * n + k;
  }
  // Builds from items given as boxes [lo, hi] (a point is a box of size 0).
  void Build(double L, double c, size_t count,
             const std::function<void(size_t, Vec*, Vec*)>& box) {
    cell = c;
    n = std::max(1, static_cast<int>(std::ceil(L / c)));
    std::vector<uint32_t> counts(static_cast<size_t>(n) * n * n + 1, 0);
    auto each = [&](size_t id, const std::function<void(size_t)>& f) {
      Vec lo, hi;
      box(id, &lo, &hi);
      for (int i = Bin(lo[0]); i <= Bin(hi[0]); ++i)
        for (int j = Bin(lo[1]); j <= Bin(hi[1]); ++j)
          for (int k = Bin(lo[2]); k <= Bin(hi[2]); ++k)
            f(Index(i, j, k));
    };
    for (size_t id = 0; id < count; ++id)
      each(id, [&](size_t b) { ++counts[b + 1]; });
    for (size_t b = 1; b < counts.size(); ++b)
      counts[b] += counts[b - 1];
    start = counts;
    items.assign(counts.back(), 0);
    for (size_t id = 0; id < count; ++id)
      each(id,
           [&](size_t b) { items[counts[b]++] = static_cast<uint32_t>(id); });
  }
  // Calls f(item) for every item in bins overlapping the ball (p, r).
  template <class F>
  uint64_t Around(const Vec& p, double r, F&& f) const {
    uint64_t visited = 0;
    for (int i = Bin(p[0] - r); i <= Bin(p[0] + r); ++i)
      for (int j = Bin(p[1] - r); j <= Bin(p[1] + r); ++j)
        for (int k = Bin(p[2] - r); k <= Bin(p[2] + r); ++k) {
          size_t b = Index(i, j, k);
          for (uint32_t x = start[b]; x < start[b + 1]; ++x) {
            ++visited;
            f(items[x]);
          }
        }
    return visited;
  }
};

// --- the network, as a simulator would keep it ---------------------------

struct Network {
  double L = 0;  // box side, um
  std::vector<Node> nodes;
  std::vector<Segment> segments;
  Counters next;
  // Derived, rebuilt by Reindex().
  std::unordered_map<uint64_t, uint32_t> node_at;
  std::vector<uint32_t> degree;
  std::unordered_set<uint64_t> pairs;  // node-uid pairs joined by a segment

  static uint64_t PairKey(uint64_t a, uint64_t b) {
    if (a > b)
      std::swap(a, b);
    return a << 32 | b;  // node identifiers stay below 2^32 in this mock
  }
  uint64_t AddNode(const Vec& p) {
    Node n;
    n.uid = next.next_node++;
    for (int k = 0; k < 3; ++k)
      n.position[k] = std::clamp(p[k], 0.0, L);
    node_at[n.uid] = static_cast<uint32_t>(nodes.size());
    nodes.push_back(n);
    degree.push_back(0);
    return n.uid;
  }
  void AddSegment(uint64_t a, uint64_t b, double radius, int32_t kind,
                  int32_t born) {
    Segment s;
    s.uid = next.next_segment++;
    s.nodes[0] = a;
    s.nodes[1] = b;
    s.radius = radius;
    s.kind = kind;
    s.born = born;
    segments.push_back(s);
    ++degree[node_at.at(a)];
    ++degree[node_at.at(b)];
    pairs.insert(PairKey(a, b));
  }
  Vec End(const Segment& s, int i) const {
    return Pos(nodes[node_at.at(s.nodes[i])]);
  }
  double Length(const Segment& s) const {
    return Norm(Sub(End(s, 1), End(s, 0)));
  }
  void Reindex() {
    node_at.clear();
    node_at.reserve(nodes.size() * 2);
    for (uint32_t i = 0; i < nodes.size(); ++i)
      node_at[nodes[i].uid] = i;
    degree.assign(nodes.size(), 0);
    pairs.clear();
    pairs.reserve(segments.size() * 2);
    for (const Segment& s : segments) {
      ++degree[node_at.at(s.nodes[0])];
      ++degree[node_at.at(s.nodes[1])];
      pairs.insert(PairKey(s.nodes[0], s.nodes[1]));
    }
  }
};

// A periodic lattice: simple cubic struts of length `a`, n nodes per side.
Network Lattice(int n, double a) {
  Network net;
  net.L = (n - 1) * a;
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j)
      for (int k = 0; k < n; ++k)
        net.AddNode({i * a, j * a, k * a});
  auto id = [n](int i, int j, int k) {
    return static_cast<uint64_t>((i * n + j) * n + k) + 1;
  };
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j)
      for (int k = 0; k < n; ++k) {
        if (i + 1 < n)
          net.AddSegment(id(i, j, k), id(i + 1, j, k), 1.0, 0, 0);
        if (j + 1 < n)
          net.AddSegment(id(i, j, k), id(i, j + 1, k), 1.0, 0, 0);
        if (k + 1 < n)
          net.AddSegment(id(i, j, k), id(i, j, k + 1), 1.0, 0, 0);
      }
  return net;
}

// A random fibre network: straight fibres of length `len` with random
// centres and directions tilted towards z by `bias`, clipped to the box; a
// cross-link wherever two fibres pass within `capture`. Each fibre is cut
// into segments at its cross-links.
Network Fibres(int count, double L, double len, double bias, double capture,
               uint64_t seed) {
  Rng rng(seed);
  struct Fibre {
    Vec a, b;
    double radius;
    std::vector<std::pair<double, uint64_t>> stops;  // parameter, node
  };
  std::vector<Fibre> fibres;
  fibres.reserve(count);
  const Vec z = {0, 0, 1};
  while (static_cast<int>(fibres.size()) < count) {
    Vec c = {rng.Uniform(0, L), rng.Uniform(0, L), rng.Uniform(0, L)};
    Vec d = rng.Biased(z, bias);
    double radius = rng.Uniform(0.2, 0.5);
    double u0, u1;
    if (!ClipToBox(c, d, len / 2, L, &u0, &u1))
      continue;
    fibres.push_back({Add(c, Mul(d, u0)), Add(c, Mul(d, u1)), radius, {}});
  }
  Network net;
  net.L = L;
  Grid grid;
  grid.Build(L, len, fibres.size(), [&fibres](size_t i, Vec* lo, Vec* hi) {
    *lo = *hi = Mul(Add(fibres[i].a, fibres[i].b), 0.5);
  });
  std::vector<std::array<uint64_t, 3>> links;  // fibre i, fibre j, unused
  for (size_t i = 0; i < fibres.size(); ++i) {
    Vec m = Mul(Add(fibres[i].a, fibres[i].b), 0.5);
    grid.Around(m, len + capture, [&](uint32_t j) {
      if (j <= i)
        return;
      double s, t;
      double d = SegmentSegment(fibres[i].a, fibres[i].b, fibres[j].a,
                                fibres[j].b, &s, &t);
      if (d >= capture)
        return;
      Vec pi = Add(fibres[i].a, Mul(Sub(fibres[i].b, fibres[i].a), s));
      Vec pj = Add(fibres[j].a, Mul(Sub(fibres[j].b, fibres[j].a), t));
      uint64_t ni = net.AddNode(pi), nj = net.AddNode(pj);
      fibres[i].stops.push_back({s, ni});
      fibres[j].stops.push_back({t, nj});
      links.push_back({ni, nj, 0});
    });
  }
  for (Fibre& f : fibres) {
    f.stops.push_back({0.0, net.AddNode(f.a)});
    f.stops.push_back({1.0, net.AddNode(f.b)});
    std::sort(f.stops.begin(), f.stops.end());
    for (size_t k = 1; k < f.stops.size(); ++k)
      net.AddSegment(f.stops[k - 1].second, f.stops[k].second, f.radius, 0, 0);
  }
  for (const auto& l : links)
    net.AddSegment(l[0], l[1], 0.1, 1, 0);
  return net;
}

// --- remodelling ------------------------------------------------------------

struct RemodelOptions {
  double ops_fraction = 0.02;  // operations per round, of the initial segments
  int cells = 64;              // remodelling sites, moving between rounds
  double reach = 15;           // um around a cell where it remodels
  double search = 5;           // um: nearest segment to cut, node to join
  double deposit_length = 8;   // um
  double capture = 3;  // um: a deposit or cross-link joins nodes this near
};

struct RemodelStats {
  uint64_t cuts = 0, deposits = 0, cross_links = 0, missed = 0,
           nodes_removed = 0;
  uint64_t pair_reused =
      0;  // a new segment joins two nodes a cut segment joined
};

struct Remodeller {
  RemodelOptions o;
  uint64_t seed = 0;
  uint64_t ops = 0;
  std::vector<Vec> cell_positions;
  std::vector<Vec> cell_axes;
  std::unordered_set<uint64_t> cut_pairs;

  void Init(const Network& net, uint64_t ops_per_round, uint64_t s) {
    seed = s;
    ops = ops_per_round;
    Rng rng(seed);
    for (int c = 0; c < o.cells; ++c) {
      cell_positions.push_back({rng.Uniform(0, net.L), rng.Uniform(0, net.L),
                                rng.Uniform(0, net.L)});
      cell_axes.push_back(rng.Direction());
    }
  }

  // Everything a round depends on is the network, the round number and the
  // cells; the cells move by a rule of the round number alone, so a restore
  // replays them from Init.
  void MoveCellsTo(const Network& net, int round) {
    Rng init(seed);
    for (int c = 0; c < o.cells; ++c) {
      cell_positions[c] = {init.Uniform(0, net.L), init.Uniform(0, net.L),
                           init.Uniform(0, net.L)};
      cell_axes[c] = init.Direction();
    }
    for (int r = 1; r <= round; ++r) {
      Rng step(RoundSeed(seed ^ 0x5eedULL, r));
      for (int c = 0; c < o.cells; ++c) {
        Vec p = Add(cell_positions[c], step.InBall(5));
        for (int k = 0; k < 3; ++k)
          p[k] = std::clamp(p[k], 0.0, net.L);
        cell_positions[c] = p;
      }
    }
  }

  RemodelStats Round(Network& net, int round) {
    RemodelStats st;
    MoveCellsTo(net, round);
    Rng rng(RoundSeed(seed, round));
    // Indexes as of the start of the round.
    Grid seg_index, node_index;
    seg_index.Build(net.L, o.search * 2, net.segments.size(),
                    [&](size_t i, Vec* lo, Vec* hi) {
                      Vec a = net.End(net.segments[i], 0),
                          b = net.End(net.segments[i], 1);
                      for (int k = 0; k < 3; ++k) {
                        (*lo)[k] = std::min(a[k], b[k]);
                        (*hi)[k] = std::max(a[k], b[k]);
                      }
                    });
    node_index.Build(
        net.L, o.search * 2, net.nodes.size(),
        [&](size_t i, Vec* lo, Vec* hi) { *lo = *hi = Pos(net.nodes[i]); });
    const size_t old_nodes = net.nodes.size();
    std::vector<char> cut(net.segments.size(), 0);
    auto nearest_node = [&](const Vec& p, double r,
                            uint64_t not_uid) -> uint64_t {
      uint64_t best = 0;
      double bd = r;
      node_index.Around(p, r, [&](uint32_t i) {
        if (i >= old_nodes || net.nodes[i].uid == not_uid || net.degree[i] == 0)
          return;
        double d = Norm(Sub(Pos(net.nodes[i]), p));
        if (d < bd || (d == bd && best != 0 && net.nodes[i].uid < best)) {
          bd = d;
          best = net.nodes[i].uid;
        }
      });
      return best;
    };
    auto join = [&](uint64_t a, uint64_t b, double radius, int32_t kind) {
      uint64_t key = Network::PairKey(a, b);
      if (net.pairs.count(key))
        return false;
      if (cut_pairs.count(key))
        ++st.pair_reused;
      net.AddSegment(a, b, radius, kind, round);
      cut.push_back(0);
      return true;
    };
    for (uint64_t op = 0; op < ops; ++op) {
      int c = static_cast<int>(rng.Below(o.cells));
      Vec p = Add(cell_positions[c], rng.InBall(o.reach));
      for (int k = 0; k < 3; ++k)
        p[k] = std::clamp(p[k], 0.0, net.L);
      double which = rng.Uniform();
      if (which < 0.5) {  // degradation: cut the nearest segment
        int64_t best = -1;
        double bd = o.search;
        seg_index.Around(p, o.search, [&](uint32_t i) {
          if (cut[i])
            return;
          double d = PointSegment(p, net.End(net.segments[i], 0),
                                  net.End(net.segments[i], 1));
          if (d < bd) {
            bd = d;
            best = i;
          }
        });
        if (best < 0) {
          ++st.missed;
          continue;
        }
        Segment& s = net.segments[best];
        cut[best] = 1;
        --net.degree[net.node_at.at(s.nodes[0])];
        --net.degree[net.node_at.at(s.nodes[1])];
        uint64_t key = Network::PairKey(s.nodes[0], s.nodes[1]);
        net.pairs.erase(key);
        cut_pairs.insert(key);
        ++st.cuts;
      } else if (which < 0.8) {  // deposition along the cell's axis
        Vec d = rng.Biased(cell_axes[c], 2.0);
        uint64_t a = net.AddNode(p);
        uint64_t b = net.AddNode(Add(p, Mul(d, o.deposit_length)));
        join(a, b, rng.Uniform(0.2, 0.5), 2);
        for (uint64_t end : {a, b}) {
          uint64_t near =
              nearest_node(Pos(net.nodes[net.node_at.at(end)]), o.capture, 0);
          if (near)
            join(end, near, 0.1, 1);
        }
        ++st.deposits;
      } else {  // cross-link two nearby nodes not yet joined
        uint64_t a = nearest_node(p, o.search, 0);
        uint64_t b =
            a ? nearest_node(Pos(net.nodes[net.node_at.at(a)]), o.capture, a)
              : 0;
        if (!a || !b || !join(a, b, 0.1, 1)) {
          ++st.missed;
          continue;
        }
        ++st.cross_links;
      }
    }
    // Compact: drop cut segments, then nodes left with no segment.
    size_t w = 0;
    for (size_t i = 0; i < net.segments.size(); ++i)
      if (!cut[i])
        net.segments[w++] = net.segments[i];
    net.segments.resize(w);
    net.Reindex();
    w = 0;
    for (size_t i = 0; i < net.nodes.size(); ++i)
      if (net.degree[i] > 0)
        net.nodes[w++] = net.nodes[i];
    st.nodes_removed = net.nodes.size() - w;
    net.nodes.resize(w);
    net.Reindex();
    return st;
  }
};

// --- layouts ----------------------------------------------------------------

struct Timer {
  std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
  double Ms() const {
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now() - t0)
        .count();
  }
};

[[noreturn]] void Fail(const std::string& what, const std::string& why) {
  std::fprintf(stderr, "matrix_mock: %s: %s\n", what.c_str(), why.c_str());
  std::exit(1);
}

void Check(abmio::Status s, const std::string& what, const std::string& why) {
  if (s != abmio::Status::kOk)
    Fail(what, why);
}

template <class T>
void Put(abmio::CheckpointWriter& w, const std::string& path,
         const std::vector<T>& rows) {
  std::string why;
  std::vector<T>& v = const_cast<std::vector<T>&>(rows);
  Check(w.WriteTable<T>(
            path, v.size(), [&v](uint64_t i) -> T& { return v[i]; }, &why),
        path, why);
}

template <class T>
std::vector<T> Get(abmio::CheckpointReader& r, const std::string& path) {
  std::string why;
  uint64_t rows = 0;
  Check(r.Rows<T>(path, &rows, &why), path, why);
  std::vector<T> v(rows);
  Check(r.ReadTable<T>(
            path, rows, [&v](uint64_t i) -> T& { return v[i]; }, &why),
        path, why);
  return v;
}

struct Written {
  uint64_t bytes = 0;
  double write_ms = 0, read_ms = 0;
  bool exact = false;
};

abmio::CheckpointOptions Options(bool lz4, uint64_t chunk) {
  abmio::CheckpointOptions o;
  o.lz4 = lz4;
  o.chunk_rows = chunk;
  return o;
}

const char* kN3 = "matrix";
const char* kN1Nodes = "agents/mock::MatrixNode";
const char* kN1Edges = "relations/fibre";
const char* kF = "environment/matrix";

bool SameBits(const void* a, const void* b, size_t n) {
  return std::memcmp(a, b, n) == 0;
}

bool SameNodes(const std::vector<Node>& a, const std::vector<Node>& b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (a[i].uid != b[i].uid ||
        !SameBits(a[i].position, b[i].position, sizeof a[i].position))
      return false;
  return true;
}

bool SameSegments(const std::vector<Segment>& a,
                  const std::vector<Segment>& b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (a[i].uid != b[i].uid || a[i].nodes[0] != b[i].nodes[0] ||
        a[i].nodes[1] != b[i].nodes[1] ||
        !SameBits(&a[i].radius, &b[i].radius, sizeof(double)) ||
        a[i].kind != b[i].kind || a[i].born != b[i].born)
      return false;
  return true;
}

// The rows of N3 in spatial order: nodes by their Morton key, segments by
// their midpoint's.
void SpatialOrder(const Network& net, std::vector<Node>* nodes,
                  std::vector<Segment>* segs) {
  std::vector<std::pair<uint64_t, uint32_t>> key(net.nodes.size());
  for (uint32_t i = 0; i < net.nodes.size(); ++i)
    key[i] = {Morton(Pos(net.nodes[i]), net.L), i};
  std::sort(key.begin(), key.end());
  nodes->clear();
  for (auto& k : key)
    nodes->push_back(net.nodes[k.second]);
  key.resize(net.segments.size());
  for (uint32_t i = 0; i < net.segments.size(); ++i) {
    const Segment& s = net.segments[i];
    key[i] = {Morton(Mul(Add(net.End(s, 0), net.End(s, 1)), 0.5), net.L), i};
  }
  std::sort(key.begin(), key.end());
  segs->clear();
  for (auto& k : key)
    segs->push_back(net.segments[k.second]);
}

// Reads N3 through abm-io's network reader, which checks it as it was checked
// on writing.
void GetN3(abmio::CheckpointReader& r, std::vector<Node>* nodes,
           std::vector<Segment>* segs) {
  std::string why;
  uint64_t n = 0, g = 0;
  Check(r.NetworkRows<Node, Segment>(kN3, &n, &g, &why), kN3, why);
  nodes->resize(n);
  segs->resize(g);
  Check(r.ReadNetwork<Node, Segment>(
            kN3, n, [&](uint64_t i) -> Node& { return (*nodes)[i]; }, g,
            [&](uint64_t i) -> Segment& { return (*segs)[i]; }, &why),
        kN3, why);
}

Written WriteN3(const Network& net, const std::string& path, bool lz4,
                uint64_t chunk, bool spatial) {
  Written out;
  std::vector<Node> nodes = net.nodes;
  std::vector<Segment> segs = net.segments;
  if (spatial)
    SpatialOrder(net, &nodes, &segs);
  std::string why;
  Timer tw;
  abmio::CheckpointWriter w;
  Check(w.Open(path, Options(lz4, chunk), &why), path, why);
  Check(w.WriteNetwork<Node, Segment>(
            kN3, nodes.size(), [&](uint64_t i) -> Node& { return nodes[i]; },
            segs.size(), [&](uint64_t i) -> Segment& { return segs[i]; },
            net.next.next_node, net.next.next_segment, &why),
        path, why);
  Check(w.Close(&why), path, why);
  out.write_ms = tw.Ms();
  out.bytes = std::filesystem::file_size(path);
  Timer tr;
  abmio::CheckpointReader r;
  Check(r.Open(path, Options(lz4, chunk), &why), path, why);
  std::vector<Node> rn;
  std::vector<Segment> rs;
  GetN3(r, &rn, &rs);
  out.read_ms = tr.Ms();
  out.exact = SameNodes(nodes, rn) && SameSegments(segs, rs);
  return out;
}

std::vector<Edge> EdgesOf(const Network& net) {
  std::vector<Edge> e(net.segments.size());
  for (size_t i = 0; i < e.size(); ++i) {
    const Segment& s = net.segments[i];
    e[i] = {s.nodes[0], s.nodes[1], s.radius, s.kind, s.born};
  }
  return e;
}

Written WriteN1(const Network& net, const std::string& path, bool lz4,
                uint64_t chunk) {
  Written out;
  std::vector<Edge> edges = EdgesOf(net);
  std::string why;
  Timer tw;
  abmio::CheckpointWriter w;
  Check(w.Open(path, Options(lz4, chunk), &why), path, why);
  Put(w, kN1Nodes, net.nodes);
  Put(w, kN1Edges, edges);
  Check(w.Close(&why), path, why);
  out.write_ms = tw.Ms();
  out.bytes = std::filesystem::file_size(path);
  Timer tr;
  abmio::CheckpointReader r;
  Check(r.Open(path, Options(lz4, chunk), &why), path, why);
  std::vector<Node> rn = Get<Node>(r, kN1Nodes);
  std::vector<Edge> re = Get<Edge>(r, kN1Edges);
  out.read_ms = tr.Ms();
  bool same = SameNodes(net.nodes, rn) && re.size() == edges.size();
  for (size_t i = 0; same && i < re.size(); ++i)
    same = re[i].source == edges[i].source && re[i].target == edges[i].target &&
           SameBits(&re[i].radius, &edges[i].radius, sizeof(double)) &&
           re[i].kind == edges[i].kind && re[i].born == edges[i].born;
  out.exact = same;
  return out;
}

// F, derived from the network: each segment's length is shared among the
// voxels along it by sampling it every h/8.
struct FieldGrid {
  double h = 0;
  int n = 0;
  std::vector<Voxel> v;
  size_t Index(int i, int j, int k) const {
    return (static_cast<size_t>(i) * n + j) * n + k;
  }
  int Bin(double x) const {
    return std::clamp(static_cast<int>(x / h), 0, n - 1);
  }
  const Voxel& At(const Vec& p) const {
    return v[Index(Bin(p[0]), Bin(p[1]), Bin(p[2]))];
  }
};

FieldGrid Derive(const Network& net, double h) {
  FieldGrid f;
  f.h = h;
  f.n = std::max(1, static_cast<int>(std::ceil(net.L / h)));
  f.v.assign(static_cast<size_t>(f.n) * f.n * f.n,
             Voxel{0, {0, 0, 0, 0, 0, 0}});
  std::vector<double> length(f.v.size(), 0);
  for (const Segment& s : net.segments) {
    Vec a = net.End(s, 0), b = net.End(s, 1), ab = Sub(b, a);
    double len = Norm(ab);
    if (len <= 0)
      continue;
    Vec d = Mul(ab, 1 / len);
    int pieces = std::max(1, static_cast<int>(std::ceil(len / (h / 8))));
    double dl = len / pieces;
    for (int q = 0; q < pieces; ++q) {
      Vec p = Add(a, Mul(ab, (q + 0.5) / pieces));
      size_t i = f.Index(f.Bin(p[0]), f.Bin(p[1]), f.Bin(p[2]));
      Voxel& x = f.v[i];
      length[i] += dl;
      x.orientation[0] += dl * d[0] * d[0];
      x.orientation[1] += dl * d[1] * d[1];
      x.orientation[2] += dl * d[2] * d[2];
      x.orientation[3] += dl * d[0] * d[1];
      x.orientation[4] += dl * d[0] * d[2];
      x.orientation[5] += dl * d[1] * d[2];
    }
  }
  const double volume = h * h * h;
  for (size_t i = 0; i < f.v.size(); ++i) {
    f.v[i].density = length[i] / volume;
    if (length[i] > 0)
      for (double& o : f.v[i].orientation)
        o /= length[i];
  }
  return f;
}

Written WriteF(const FieldGrid& f, const std::string& path, bool lz4,
               uint64_t chunk) {
  Written out;
  std::string why;
  Timer tw;
  abmio::CheckpointWriter w;
  Check(w.Open(path, Options(lz4, chunk), &why), path, why);
  Put(w, kF, f.v);
  Check(w.Close(&why), path, why);
  out.write_ms = tw.Ms();
  out.bytes = std::filesystem::file_size(path);
  Timer tr;
  abmio::CheckpointReader r;
  Check(r.Open(path, Options(lz4, chunk), &why), path, why);
  std::vector<Voxel> rv = Get<Voxel>(r, kF);
  out.read_ms = tr.Ms();
  out.exact = rv.size() == f.v.size() &&
              SameBits(rv.data(), f.v.data(), rv.size() * sizeof(Voxel));
  return out;
}

// --- measures
// -----------------------------------------------------------------

// Recursive coordinate bisection of the nodes to depth 6: leaf ids 0..63,
// and the part of a node in 2^d parts is its leaf >> (6 - d).
std::vector<uint8_t> Bisect(const std::vector<Vec>& points) {
  std::vector<uint8_t> leaf(points.size(), 0);
  std::vector<uint32_t> idx(points.size());
  for (uint32_t i = 0; i < idx.size(); ++i)
    idx[i] = i;
  std::function<void(size_t, size_t, int, uint8_t)> split =
      [&](size_t lo, size_t hi, int depth, uint8_t id) {
        if (depth == 6 || hi - lo < 2) {
          for (size_t i = lo; i < hi; ++i)
            leaf[idx[i]] = static_cast<uint8_t>(id << (6 - depth));
          return;
        }
        Vec mn = points[idx[lo]], mx = mn;
        for (size_t i = lo; i < hi; ++i)
          for (int k = 0; k < 3; ++k) {
            mn[k] = std::min(mn[k], points[idx[i]][k]);
            mx[k] = std::max(mx[k], points[idx[i]][k]);
          }
        int axis = 0;
        for (int k = 1; k < 3; ++k)
          if (mx[k] - mn[k] > mx[axis] - mn[axis])
            axis = k;
        size_t mid = lo + (hi - lo) / 2;
        std::nth_element(idx.begin() + lo, idx.begin() + mid, idx.begin() + hi,
                         [&](uint32_t a, uint32_t b) {
                           return points[a][axis] != points[b][axis]
                                      ? points[a][axis] < points[b][axis]
                                      : a < b;
                         });
        split(lo, mid, depth + 1, static_cast<uint8_t>(id << 1));
        split(mid, hi, depth + 1, static_cast<uint8_t>(id << 1 | 1));
      };
  split(0, idx.size(), 0, 0);
  return leaf;
}

void Partitions(const Network& net, const std::string& label) {
  std::vector<Vec> pts(net.nodes.size());
  for (size_t i = 0; i < pts.size(); ++i)
    pts[i] = Pos(net.nodes[i]);
  std::vector<uint8_t> leaf = Bisect(pts);
  std::printf("  partitions (%s), segments with ends in two subdomains:",
              label.c_str());
  for (int d = 1; d <= 6; ++d) {
    uint64_t cut = 0;
    for (const Segment& s : net.segments)
      if ((leaf[net.node_at.at(s.nodes[0])] >> (6 - d)) !=
          (leaf[net.node_at.at(s.nodes[1])] >> (6 - d)))
        ++cut;
    std::printf(" %d: %.2f%%", 1 << d, 100.0 * cut / net.segments.size());
  }
  std::printf("\n");
}

// F's equivalent: voxels whose face neighbour is in another subdomain, the
// halo one layer deep an exchange of F would send.
void FieldHalo(int n, const std::string& label) {
  std::vector<Vec> pts;
  pts.reserve(static_cast<size_t>(n) * n * n);
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j)
      for (int k = 0; k < n; ++k)
        pts.push_back({i + 0.5, j + 0.5, k + 0.5});
  std::vector<uint8_t> leaf = Bisect(pts);
  auto at = [n](int i, int j, int k) {
    return (static_cast<size_t>(i) * n + j) * n + k;
  };
  std::printf("  F halo (%s, %d^3 voxels), voxels next to another subdomain:",
              label.c_str(), n);
  for (int d = 1; d <= 6; ++d) {
    uint64_t halo = 0;
    for (int i = 0; i < n; ++i)
      for (int j = 0; j < n; ++j)
        for (int k = 0; k < n; ++k) {
          int me = leaf[at(i, j, k)] >> (6 - d);
          bool edge = false;
          const int di[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
          for (const auto& o : di) {
            int a = i + o[0], b = j + o[1], c = k + o[2];
            if (a < 0 || b < 0 || c < 0 || a >= n || b >= n || c >= n)
              continue;
            if ((leaf[at(a, b, c)] >> (6 - d)) != me)
              edge = true;
          }
          halo += edge;
        }
    std::printf(" %d: %.2f%%", 1 << d, 100.0 * halo / pts.size());
  }
  std::printf("\n");
}

// Rows of a table read by one subdomain of 64: the fraction of chunks it
// touches, for rows in identifier order and in spatial order.
void ChunksPerSubdomain(const Network& net, uint64_t chunk) {
  std::vector<Vec> pts(net.nodes.size());
  for (size_t i = 0; i < pts.size(); ++i)
    pts[i] = Pos(net.nodes[i]);
  std::vector<uint8_t> leaf = Bisect(pts);
  std::vector<Node> sn;
  std::vector<Segment> ss;
  SpatialOrder(net, &sn, &ss);
  auto measure = [&](const std::vector<Segment>& rows) {
    std::vector<std::unordered_set<uint64_t>> touched(64);
    for (size_t r = 0; r < rows.size(); ++r)
      touched[leaf[net.node_at.at(rows[r].nodes[0])]].insert(r / chunk);
    double total = static_cast<double>((rows.size() + chunk - 1) / chunk),
           sum = 0;
    for (auto& t : touched)
      sum += t.size() / total;
    return 100.0 * sum / 64;
  };
  std::printf(
      "  one subdomain of 64 reading its segments (chunks of %llu rows) "
      "touches %.1f%% of chunks in "
      "identifier order, %.1f%% in spatial order\n",
      static_cast<unsigned long long>(chunk), measure(net.segments),
      measure(ss));
}

// Local queries: segments within `r` of a point (plus their radius). N3 has
// an index of its own over segments; N1 reaches segments through an index of
// nodes, which must search r + half the longest segment; F reads one voxel.
void Queries(const Network& net, double r, int count, uint64_t seed) {
  double longest = 0;
  for (const Segment& s : net.segments)
    longest = std::max(longest, net.Length(s));
  Rng rng(seed);
  std::vector<Vec> points(count);
  for (Vec& p : points)
    p = {rng.Uniform(0, net.L), rng.Uniform(0, net.L), rng.Uniform(0, net.L)};
  std::vector<std::vector<uint32_t>> incident(net.nodes.size());
  for (uint32_t i = 0; i < net.segments.size(); ++i)
    for (int e = 0; e < 2; ++e)
      incident[net.node_at.at(net.segments[i].nodes[e])].push_back(i);
  double max_radius = 0;
  for (const Segment& s : net.segments)
    max_radius = std::max(max_radius, s.radius);
  uint64_t hits = 0;
  std::vector<uint32_t> stamp(net.segments.size(), 0);
  uint32_t now = 0;
  auto within = [&](uint32_t i, const Vec& p) {
    const Segment& s = net.segments[i];
    return PointSegment(p, net.End(s, 0), net.End(s, 1)) <= r + s.radius;
  };
  // On small runs, every segment against every point: both indexes must
  // find exactly these.
  const bool brute = count <= 200;
  for (const Vec& p : points) {
    for (uint32_t i = 0; brute && i < net.segments.size(); ++i)
      hits += within(i, p) ? 1 : 0;
  }
  auto check = [&](const char* what, uint64_t found) {
    if (brute && found != hits)
      Fail(what, "the index missed segments a full search finds");
  };
  std::printf(
      "  local query, radius %.0f um, %d queries (longest segment %.1f um):\n",
      r, count, longest);
  for (double bin : {r / 2, r, 2 * r}) {
    Grid g;
    g.Build(net.L, bin, net.segments.size(), [&](size_t i, Vec* lo, Vec* hi) {
      Vec a = net.End(net.segments[i], 0), b = net.End(net.segments[i], 1);
      for (int k = 0; k < 3; ++k) {
        (*lo)[k] = std::min(a[k], b[k]) - net.segments[i].radius;
        (*hi)[k] = std::max(a[k], b[k]) + net.segments[i].radius;
      }
    });
    uint64_t visited = 0, tested = 0, found = 0;
    for (const Vec& p : points) {
      ++now;
      visited += g.Around(p, r + max_radius, [&](uint32_t i) {
        if (stamp[i] == now)
          return;
        stamp[i] = now;
        ++tested;
        found += within(i, p);
      });
    }
    std::printf(
        "    N3, bins of %.1f um: %.1f entries visited, %.1f segments tested, "
        "%.2f found per query\n",
        bin, 1.0 * visited / count, 1.0 * tested / count, 1.0 * found / count);
    check("N3 query", found);
  }
  {
    double reach = r + max_radius + longest / 2;
    Grid g;
    g.Build(net.L, std::max(r, reach / 2), net.nodes.size(),
            [&](size_t i, Vec* lo, Vec* hi) { *lo = *hi = Pos(net.nodes[i]); });
    uint64_t nodes_visited = 0, tested = 0, found = 0;
    for (const Vec& p : points) {
      ++now;
      nodes_visited += g.Around(p, reach, [&](uint32_t n) {
        if (Norm(Sub(Pos(net.nodes[n]), p)) > reach)
          return;
        for (uint32_t i : incident[n]) {
          if (stamp[i] == now)
            continue;
          stamp[i] = now;
          ++tested;
          found += within(i, p);
        }
      });
    }
    std::printf(
        "    N1, through nodes within %.1f um: %.1f nodes visited, %.1f "
        "segments tested, %.2f found per "
        "query\n",
        reach, 1.0 * nodes_visited / count, 1.0 * tested / count,
        1.0 * found / count);
    check("N1 query", found);
  }
  std::printf(
      "    F: one voxel (eight to interpolate) per query, and no segment\n");
}

// Connectivity of the network: components by length, whether the largest
// spans the box on all three axes, and the mean tortuosity of shortest paths.
struct Connectivity {
  double largest = 0;  // fraction of total length in the largest component
  uint64_t components = 0;
  bool spans = false;
  double tortuosity = 0;
};

Connectivity NetworkConnectivity(const Network& net, uint64_t seed,
                                 int sources) {
  const size_t n = net.nodes.size();
  std::vector<uint32_t> parent(n);
  for (uint32_t i = 0; i < n; ++i)
    parent[i] = i;
  std::function<uint32_t(uint32_t)> find = [&](uint32_t x) {
    while (parent[x] != x)
      x = parent[x] = parent[parent[x]];
    return x;
  };
  for (const Segment& s : net.segments) {
    uint32_t a = find(net.node_at.at(s.nodes[0])),
             b = find(net.node_at.at(s.nodes[1]));
    if (a != b)
      parent[std::max(a, b)] = std::min(a, b);
  }
  std::vector<double> length(n, 0);
  double total = 0;
  for (const Segment& s : net.segments) {
    double l = net.Length(s);
    length[find(net.node_at.at(s.nodes[0]))] += l;
    total += l;
  }
  Connectivity c;
  uint32_t best = 0;
  for (uint32_t i = 0; i < n; ++i)
    if (find(i) == i) {
      ++c.components;
      if (length[i] > length[best])
        best = i;
    }
  c.largest = length[best] / total;
  Vec mn = {net.L, net.L, net.L}, mx = {0, 0, 0};
  for (uint32_t i = 0; i < n; ++i)
    if (find(i) == best)
      for (int k = 0; k < 3; ++k) {
        mn[k] = std::min(mn[k], net.nodes[i].position[k]);
        mx[k] = std::max(mx[k], net.nodes[i].position[k]);
      }
  c.spans = true;
  for (int k = 0; k < 3; ++k)
    c.spans = c.spans && mn[k] <= 0.05 * net.L && mx[k] >= 0.95 * net.L;
  // Dijkstra from a few nodes of the largest component.
  std::vector<std::vector<std::pair<uint32_t, double>>> adj(n);
  for (const Segment& s : net.segments) {
    uint32_t a = net.node_at.at(s.nodes[0]), b = net.node_at.at(s.nodes[1]);
    double l = net.Length(s);
    adj[a].push_back({b, l});
    adj[b].push_back({a, l});
  }
  std::vector<uint32_t> members;
  for (uint32_t i = 0; i < n; ++i)
    if (find(i) == best)
      members.push_back(i);
  Rng rng(seed);
  double sum = 0;
  uint64_t pairs = 0;
  std::vector<double> dist(n);
  for (int q = 0; q < sources; ++q) {
    uint32_t src = members[rng.Below(members.size())];
    std::fill(dist.begin(), dist.end(), 1e300);
    using Item = std::pair<double, uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> heap;
    dist[src] = 0;
    heap.push({0, src});
    while (!heap.empty()) {
      auto [d, u] = heap.top();
      heap.pop();
      if (d > dist[u])
        continue;
      for (auto [v, w] : adj[u])
        if (d + w < dist[v]) {
          dist[v] = d + w;
          heap.push({dist[v], v});
        }
    }
    for (uint32_t m : members) {
      double e = Norm(Sub(Pos(net.nodes[m]), Pos(net.nodes[src])));
      if (e > net.L / 4) {
        sum += dist[m] / e;
        ++pairs;
      }
    }
  }
  c.tortuosity = pairs ? sum / pairs : 0;
  return c;
}

// The same, as F can tell it: voxels with matrix, joined across faces.
Connectivity FieldConnectivity(const FieldGrid& f) {
  const int n = f.n;
  std::vector<int32_t> label(f.v.size(), -1);
  std::vector<double> mass;
  std::vector<std::array<int, 6>> extent;
  Connectivity c;
  for (size_t start = 0; start < f.v.size(); ++start) {
    if (f.v[start].density <= 0 || label[start] >= 0)
      continue;
    int32_t id = static_cast<int32_t>(mass.size());
    mass.push_back(0);
    extent.push_back({n, n, n, -1, -1, -1});
    std::vector<size_t> stack = {start};
    label[start] = id;
    while (!stack.empty()) {
      size_t x = stack.back();
      stack.pop_back();
      int i = static_cast<int>(x / (static_cast<size_t>(n) * n)),
          j = static_cast<int>(x / n % n), k = static_cast<int>(x % n);
      mass[id] += f.v[x].density;
      int ijk[3] = {i, j, k};
      for (int a = 0; a < 3; ++a) {
        extent[id][a] = std::min(extent[id][a], ijk[a]);
        extent[id][a + 3] = std::max(extent[id][a + 3], ijk[a]);
      }
      const int di[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                            {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
      for (const auto& o : di) {
        int a = i + o[0], b = j + o[1], cc = k + o[2];
        if (a < 0 || b < 0 || cc < 0 || a >= n || b >= n || cc >= n)
          continue;
        size_t y = f.Index(a, b, cc);
        if (f.v[y].density > 0 && label[y] < 0) {
          label[y] = id;
          stack.push_back(y);
        }
      }
    }
  }
  double total = 0;
  size_t best = 0;
  for (size_t i = 0; i < mass.size(); ++i) {
    total += mass[i];
    if (mass[i] > mass[best])
      best = i;
  }
  c.components = mass.size();
  c.largest = total > 0 ? mass[best] / total : 0;
  c.spans = !mass.empty();
  for (int a = 0; c.spans && a < 3; ++a)
    c.spans = extent[best][a] == 0 && extent[best][a + 3] == n - 1;
  c.tortuosity = 1;  // F has no path to follow: straight lines are all it has
  return c;
}

// What F keeps of the fibres' directions: at points sampled along the
// network (by length), how well the voxel's tensor predicts the local fibre.
void Alignment(const Network& net, const FieldGrid& f, uint64_t seed,
               int samples) {
  std::vector<double> cumulative(net.segments.size());
  double total = 0;
  for (size_t i = 0; i < net.segments.size(); ++i)
    cumulative[i] = total += net.Length(net.segments[i]);
  Rng rng(seed);
  double agreement = 0, angle = 0;
  uint64_t defined = 0;
  double global[6] = {0, 0, 0, 0, 0, 0};
  for (const Segment& s : net.segments) {
    Vec ab = Sub(net.End(s, 1), net.End(s, 0));
    double l = Norm(ab);
    if (l <= 0)
      continue;
    Vec d = Mul(ab, 1 / l);
    double t[6] = {d[0] * d[0], d[1] * d[1], d[2] * d[2],
                   d[0] * d[1], d[0] * d[2], d[1] * d[2]};
    for (int k = 0; k < 6; ++k)
      global[k] += l * t[k] / total;
  }
  double fglobal[6] = {0, 0, 0, 0, 0, 0}, fmass = 0;
  for (const Voxel& v : f.v) {
    for (int k = 0; k < 6; ++k)
      fglobal[k] += v.density * v.orientation[k];
    fmass += v.density;
  }
  for (double& g : fglobal)
    g /= fmass;
  for (int q = 0; q < samples; ++q) {
    double x = rng.Uniform(0, total);
    size_t i = std::lower_bound(cumulative.begin(), cumulative.end(), x) -
               cumulative.begin();
    if (i >= net.segments.size())
      i = net.segments.size() - 1;
    const Segment& s = net.segments[i];
    Vec a = net.End(s, 0), ab = Sub(net.End(s, 1), a);
    double l = Norm(ab);
    if (l <= 0)
      continue;
    Vec d = Mul(ab, 1 / l);
    Vec p = Add(a, Mul(ab, rng.Uniform()));
    const Voxel& v = f.At(p);
    const double* o = v.orientation;
    agreement +=
        d[0] * d[0] * o[0] + d[1] * d[1] * o[1] + d[2] * d[2] * o[2] +
        2 * (d[0] * d[1] * o[3] + d[0] * d[2] * o[4] + d[1] * d[2] * o[5]);
    double lambda[3];
    Vec e;
    Eigen3(o, lambda, &e);
    if (lambda[0] - lambda[1] > 0.1) {
      double c = std::min(1.0, std::fabs(Dot(d, e)));
      angle += std::acos(c) * 180 / 3.141592653589793;
      ++defined;
    }
  }
  double lg[3], lf[3];
  Vec eg, ef;
  Eigen3(global, lg, &eg);
  Eigen3(fglobal, lf, &ef);
  std::printf(
      "    alignment, h=%.0f um: d.T.d %.3f (1 one direction per voxel, 1/3 "
      "isotropic); principal "
      "direction defined at %.1f%% of points, %.1f deg from the fibre there; "
      "global order "
      "parameter %.4f network, %.4f F\n",
      f.h, agreement / samples, 100.0 * defined / samples,
      defined ? angle / defined : 0.0, 1.5 * lg[0] - 0.5, 1.5 * lf[0] - 0.5);
}

// Degradation to the end: segments cut in a random order, 5 % at a time,
// until the network's largest component no longer spans the box; F (h=10)
// derived at each step. Where each stops spanning is what F loses of the
// percolation of stiffness.
void PercolationSweep(const Network& net, uint64_t seed) {
  Rng rng(seed);
  std::vector<std::pair<uint64_t, uint32_t>> order(net.segments.size());
  for (uint32_t i = 0; i < order.size(); ++i)
    order[i] = {rng.Next(), i};
  std::sort(order.begin(), order.end());
  std::printf(
      "  degradation sweep, segments cut at random (network spans / F h=10 "
      "spans / F voxels empty):");
  bool net_lost = false, f_lost = false;
  for (int step = 1; step < 20 && !(net_lost && f_lost); ++step) {
    size_t keep_from = order.size() * step / 20;
    Network left;
    left.L = net.L;
    left.nodes = net.nodes;
    for (size_t k = keep_from; k < order.size(); ++k)
      left.segments.push_back(net.segments[order[k].second]);
    std::sort(left.segments.begin(), left.segments.end(),
              [](const Segment& a, const Segment& b) { return a.uid < b.uid; });
    left.Reindex();
    size_t w = 0;
    for (size_t i = 0; i < left.nodes.size(); ++i)
      if (left.degree[i] > 0)
        left.nodes[w++] = left.nodes[i];
    left.nodes.resize(w);
    left.Reindex();
    Connectivity nc = NetworkConnectivity(left, seed, 0);
    FieldGrid fg = Derive(left, 10);
    Connectivity fc = FieldConnectivity(fg);
    uint64_t empty = 0;
    for (const Voxel& v : fg.v)
      empty += v.density <= 0;
    net_lost = net_lost || !nc.spans;
    f_lost = f_lost || !fc.spans;
    std::printf(" %d%%: %s/%s/%.0f%%", step * 5, nc.spans ? "yes" : "no",
                fc.spans ? "yes" : "no", 100.0 * empty / fg.v.size());
  }
  std::printf("\n");
}

// --- resume: restore the network from an N3 file -----------------------------

Network Restore(const std::string& path, double L, bool counters_from_record) {
  std::string why;
  abmio::CheckpointReader r;
  Check(r.Open(path, abmio::CheckpointOptions(), &why), path, why);
  Network net;
  net.L = L;
  GetN3(r, &net.nodes, &net.segments);
  if (counters_from_record) {
    Check(r.NextIdentifier(abmio::NetworkNodeSpace(kN3), &net.next.next_node,
                           &why),
          kN3, why);
    Check(r.NextIdentifier(abmio::NetworkSegmentSpace(kN3),
                           &net.next.next_segment, &why),
          kN3, why);
  } else {  // INTEGRATION.md's rule as written: one more than the largest
    for (const Node& n : net.nodes)
      net.next.next_node = std::max(net.next.next_node, n.uid + 1);
    for (const Segment& s : net.segments)
      net.next.next_segment = std::max(net.next.next_segment, s.uid + 1);
  }
  net.Reindex();
  return net;
}

// --- the run ---------------------------------------------------------------

// Files go to a fixed directory under the current one; nothing on the command
// line names a path.
const char* const kDir = "matrix_mock_files";

struct RunOptions {
  bool quick = false, large = false;
  int rounds = 8;
  uint64_t chunk = 16384;
  uint64_t seed = 20261213;
};

void Run(const std::string& name, Network net, const RunOptions& opt,
         double query_r, const std::vector<double>& voxel_sizes) {
  std::filesystem::create_directories(kDir);
  std::printf("\n== %s: %zu nodes, %zu segments, box %.0f um\n", name.c_str(),
              net.nodes.size(), net.segments.size(), net.L);
  Network initial = net;
  Remodeller rem;
  rem.Init(net, static_cast<uint64_t>(rem.o.ops_fraction * net.segments.size()),
           opt.seed ^ 0xabcdULL);
  // Identity: every segment's identifier keeps its two nodes for life.
  std::unordered_map<uint64_t, std::pair<uint64_t, uint64_t>> born_with;
  for (const Segment& s : net.segments)
    born_with[s.uid] = {s.nodes[0], s.nodes[1]};
  uint64_t identity_breaks = 0, pair_reused = 0;
  const int resume_at = opt.rounds / 2;
  const std::string base = std::string(kDir) + "/" + name;
  std::vector<std::string> written;
  std::printf("  %-6s %10s %10s %12s %12s %12s %12s %12s %8s %8s %6s\n",
              "round", "nodes", "segments", "N3 B", "N3 B LZ4", "N3s B LZ4",
              "N1 B", "N1 B LZ4", "F10 B", "F10 LZ4", "exact");
  for (int round = 0; round <= opt.rounds; ++round) {
    RemodelStats st;
    if (round > 0) {
      st = rem.Round(net, round);
      pair_reused += st.pair_reused;
    }
    for (const Segment& s : net.segments) {
      auto it = born_with.find(s.uid);
      if (it == born_with.end()) {
        born_with[s.uid] = {s.nodes[0], s.nodes[1]};
      } else if (it->second != std::make_pair(s.nodes[0], s.nodes[1])) {
        ++identity_breaks;
      }
    }
    std::string f = base + "_r" + std::to_string(round);
    for (const char* suffix : {"_n3.h5", "_n3z.h5", "_n3sz.h5", "_n1.h5",
                               "_n1z.h5", "_f.h5", "_fz.h5"})
      written.push_back(f + suffix);
    Written n3 = WriteN3(net, f + "_n3.h5", false, opt.chunk, false);
    Written n3z = WriteN3(net, f + "_n3z.h5", true, opt.chunk, false);
    Written n3s = WriteN3(net, f + "_n3sz.h5", true, opt.chunk, true);
    Written n1 = WriteN1(net, f + "_n1.h5", false, opt.chunk);
    Written n1z = WriteN1(net, f + "_n1z.h5", true, opt.chunk);
    FieldGrid fg = Derive(net, 10);
    Written fw = WriteF(fg, f + "_f.h5", false, opt.chunk);
    Written fz = WriteF(fg, f + "_fz.h5", true, opt.chunk);
    bool exact = n3.exact && n3z.exact && n3s.exact && n1.exact && n1z.exact &&
                 fw.exact && fz.exact;
    std::printf(
        "  %-6d %10zu %10zu %12llu %12llu %12llu %12llu %12llu %8llu %8llu %6s",
        round, net.nodes.size(), net.segments.size(),
        static_cast<unsigned long long>(n3.bytes),
        static_cast<unsigned long long>(n3z.bytes),
        static_cast<unsigned long long>(n3s.bytes),
        static_cast<unsigned long long>(n1.bytes),
        static_cast<unsigned long long>(n1z.bytes),
        static_cast<unsigned long long>(fw.bytes),
        static_cast<unsigned long long>(fz.bytes), exact ? "yes" : "NO");
    if (round > 0)
      std::printf(
          "   cuts %llu, deposits %llu, cross-links %llu, missed %llu, nodes "
          "removed %llu",
          static_cast<unsigned long long>(st.cuts),
          static_cast<unsigned long long>(st.deposits),
          static_cast<unsigned long long>(st.cross_links),
          static_cast<unsigned long long>(st.missed),
          static_cast<unsigned long long>(st.nodes_removed));
    std::printf("\n");
    if (round == 0 || round == opt.rounds)
      std::printf(
          "         times, ms, write/read: N3 %.0f/%.0f, N3 LZ4 %.0f/%.0f, N1 "
          "%.0f/%.0f, N1 LZ4 %.0f/%.0f, "
          "F %.0f/%.0f\n",
          n3.write_ms, n3.read_ms, n3z.write_ms, n3z.read_ms, n1.write_ms,
          n1.read_ms, n1z.write_ms, n1z.read_ms, fw.write_ms, fw.read_ms);
    if (!exact)
      Fail(name, "a layout did not read back bit for bit");
  }
  std::printf(
      "  identity: %llu segments changed their nodes under the same identifier "
      "(N3); %llu new "
      "segments joined two nodes a cut segment had joined, which N1 cannot "
      "tell from the old one\n",
      static_cast<unsigned long long>(identity_breaks),
      static_cast<unsigned long long>(pair_reused));
  // Resume from the middle, both ways of choosing the next identifiers.
  for (bool from_record : {true, false}) {
    std::string path = base + "_r" + std::to_string(resume_at) + "_n3z.h5";
    Network again = Restore(path, net.L, from_record);
    Remodeller rem2;
    rem2.Init(again, rem.ops, rem.seed);
    // The cut pairs are history the file does not hold; replay them to compare
    // counts only, never to steer the run.
    for (int round = resume_at + 1; round <= opt.rounds; ++round)
      rem2.Round(again, round);
    bool same = SameNodes(again.nodes, net.nodes) &&
                SameSegments(again.segments, net.segments);
    uint64_t reissued = 0;
    if (!same) {
      std::unordered_map<uint64_t, std::pair<uint64_t, uint64_t>> mine;
      for (const Segment& s : net.segments)
        mine[s.uid] = {s.nodes[0], s.nodes[1]};
      for (const Segment& s : again.segments) {
        auto it = mine.find(s.uid);
        if (it != mine.end() &&
            it->second != std::make_pair(s.nodes[0], s.nodes[1]))
          ++reissued;
      }
    }
    std::printf("  resume from round %d, next identifiers %s: %s", resume_at,
                from_record ? "from a record in the file"
                            : "one more than the largest in the file",
                same ? "identical to the uninterrupted run\n"
                     : "DIFFERS from the uninterrupted run");
    if (!same)
      std::printf(
          " (%zu/%zu nodes and %zu/%zu segments; %llu identifiers name another "
          "segment)\n",
          again.nodes.size(), net.nodes.size(), again.segments.size(),
          net.segments.size(), static_cast<unsigned long long>(reissued));
    if (from_record && !same)
      Fail(name, "a resume with the counters recorded differs");
  }
  Partitions(initial, "initial");
  Partitions(net, "after remodelling");
  ChunksPerSubdomain(net, opt.chunk);
  FieldHalo(Derive(net, 10).n, "h=10 um");
  Queries(net, query_r, opt.quick ? 200 : 10000, opt.seed ^ 0x9999ULL);
  std::printf("  what F loses (initial network, then after remodelling):\n");
  for (const Network* which : {&initial, &net}) {
    Connectivity nc =
        NetworkConnectivity(*which, opt.seed ^ 0x77ULL, opt.quick ? 2 : 8);
    std::printf(
        "    network: %llu components, largest %.2f%% of length, spans the "
        "box: %s, tortuosity %.3f\n",
        static_cast<unsigned long long>(nc.components), 100 * nc.largest,
        nc.spans ? "yes" : "no", nc.tortuosity);
    for (double h : voxel_sizes) {
      FieldGrid fg = Derive(*which, h);
      Connectivity fc = FieldConnectivity(fg);
      uint64_t empty = 0;
      for (const Voxel& v : fg.v)
        empty += v.density <= 0;
      std::printf(
          "    F h=%.0f um (%d^3, %.1f%% empty): %llu clusters, largest "
          "%.2f%%, spans: %s, no path "
          "lengths\n",
          h, fg.n, 100.0 * empty / fg.v.size(),
          static_cast<unsigned long long>(fc.components), 100 * fc.largest,
          fc.spans ? "yes" : "no");
      Alignment(*which, fg, opt.seed ^ 0x55ULL, opt.quick ? 2000 : 100000);
    }
  }
  PercolationSweep(net, opt.seed ^ 0x33ULL);
  if (!opt.quick)
    return;
  // The quick run removes the files it wrote, and the directory if it is
  // then empty; nothing else.
  std::error_code ec;
  for (const std::string& path : written)
    std::filesystem::remove(path, ec);
  std::filesystem::remove(kDir, ec);
}

}  // namespace
}  // namespace mock

int main(int argc, char** argv) {
  mock::RunOptions opt;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--quick") {
      opt.quick = true;
      opt.rounds = 2;
    } else if (a == "--large") {
      opt.large = true;
    } else if (a == "--rounds" && i + 1 < argc) {
      opt.rounds = std::atoi(argv[++i]);
    } else {
      std::fprintf(stderr, "usage: %s [--quick | --large] [--rounds N]\n",
                   argv[0]);
      return 2;
    }
  }
  // Sizes: --quick for the test suite; default about 3 x 10^5 segments each;
  // --large about 10^6.
  int side = opt.quick ? 12 : opt.large ? 70 : 48;
  int fibres = opt.quick ? 600 : opt.large ? 76000 : 23000;
  double box = opt.quick ? 60 : opt.large ? 283 : 190;
  std::printf("matrix_mock: rounds %d, chunk %llu rows, seed %llu\n",
              opt.rounds, static_cast<unsigned long long>(opt.chunk),
              static_cast<unsigned long long>(opt.seed));
  mock::Run("lattice", mock::Lattice(side, 10.0), opt, 10, {5, 10, 20});
  mock::Run("fibres", mock::Fibres(fibres, box, 40, 1.0, 1.0, opt.seed), opt,
            10, {5, 10, 20});
  return 0;
}
