// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Inflate.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "core/Balloon.h"
#include "core/Meshing.h"
#include "core/SubD.h"
#include "core/SubDNet.h"

namespace dn {

InflateOptions& rememberedInflateOptions()
{
    static InflateOptions o;
    return o;
}

namespace {

constexpr double kPi = 3.14159265358979323846;

double cross2(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

double loopArea(const std::vector<ON_2dPoint>& l)
{
    double a = 0;
    for (size_t i = 0; i < l.size(); ++i) {
        const ON_2dPoint &p = l[i], &q = l[(i + 1) % l.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return 0.5 * a;
}

double loopLength(const std::vector<ON_2dPoint>& l)
{
    double s = 0;
    for (size_t i = 0; i < l.size(); ++i) s += l[i].DistanceTo(l[(i + 1) % l.size()]);
    return s;
}

// Even-odd over all loops.
bool inside(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& p)
{
    bool in = false;
    for (const auto& l : loops)
        for (size_t i = 0, j = l.size() - 1; i < l.size(); j = i++) {
            const ON_2dPoint &a = l[i], &b = l[j];
            if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
        }
    return in;
}

double distanceToLoops(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& p)
{
    double best = 1e300;
    for (const auto& l : loops)
        for (size_t i = 0; i < l.size(); ++i) {
            const ON_2dPoint &a = l[i], &b = l[(i + 1) % l.size()];
            const ON_2dVector ab = b - a;
            const double ll = ab * ab;
            const double t = ll > 0 ? std::clamp((p - a) * ab / ll, 0.0, 1.0) : 0.0;
            best = std::min(best, p.DistanceTo(a + t * ab));
        }
    return best;
}

// A loop resampled evenly: about `h` apart, at least `minCount` points.
std::vector<ON_2dPoint> resampled(const std::vector<ON_2dPoint>& l, double h, int minCount)
{
    const double L = loopLength(l);
    const int n = std::max(minCount, int(std::lround(L / h)));
    std::vector<double> at(l.size() + 1, 0.0);
    for (size_t i = 0; i < l.size(); ++i) at[i + 1] = at[i] + l[i].DistanceTo(l[(i + 1) % l.size()]);
    std::vector<ON_2dPoint> out;
    size_t seg = 0;
    for (int k = 0; k < n; ++k) {
        const double s = L * k / n;
        while (seg + 1 < l.size() && at[seg + 1] < s) ++seg;
        const double a = at[seg], b = at[seg + 1];
        const double t = b > a ? (s - a) / (b - a) : 0;
        const ON_2dPoint &p = l[seg], &q = l[(seg + 1) % l.size()];
        out.push_back(p + t * (q - p));
    }
    return out;
}

}  // namespace

bool InflateSim::setup(const std::vector<std::vector<ON_3dPoint>>& loops3, const ON_Plane& plane, const InflateOptions& o,
                       std::string* why)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    m_plane = plane;
    m_o = o;
    if (!(o.stretch > 0)) return fail("Stretch must be more than 0.");
    std::vector<std::vector<ON_2dPoint>> loops;
    for (const auto& l3 : loops3) {
        std::vector<ON_2dPoint> l;
        for (const ON_3dPoint& p : l3) {
            double u = 0, v = 0;
            plane.ClosestPointTo(p, &u, &v);
            if (l.empty() || l.back().DistanceTo(ON_2dPoint(u, v)) > 1e-12) l.emplace_back(u, v);
        }
        if (l.size() > 2 && l.front().DistanceTo(l.back()) < 1e-12) l.pop_back();
        if (l.size() >= 3) loops.push_back(std::move(l));
    }
    if (loops.empty()) return fail("The outline has no area.");
    double area = std::abs(loopArea(loops[0]));
    for (size_t k = 1; k < loops.size(); ++k) area -= std::abs(loopArea(loops[k]));
    if (!(area > 1e-12)) return fail("The outline has no area.");
    // About 300 points inside (a triangular lattice), and the outline at least 24 points round.
    double h = o.spacing > 0 ? o.spacing : std::sqrt(area / (0.866 * 300));
    h = std::min(h, loopLength(loops[0]) / 24);
    // A thin shape (a letter's stroke) at least five points across: 2 area / perimeter is about its width.
    double perimeter = 0;
    for (const auto& l : loops) perimeter += loopLength(l);
    if (o.spacing <= 0) h = std::min(h, 2 * area / perimeter / 5);
    m_scale = std::sqrt(area / kPi);
    std::vector<std::vector<ON_2dPoint>> samples;
    for (const auto& l : loops) samples.push_back(resampled(l, h, 8));
    // Lattice points inside, kept a little away from the outline.
    std::vector<ON_2dPoint> inner;
    ON_BoundingBox box;
    for (const ON_2dPoint& p : loops[0]) box.Set(ON_3dPoint(p.x, p.y, 0), box.IsValid());
    const double dy = h * 0.8660254;
    int row = 0;
    for (double y = box.m_min.y + 0.5 * dy; y < box.m_max.y; y += dy, ++row)
        for (double x = box.m_min.x + (row % 2 ? 0.5 * h : 0.0); x < box.m_max.x; x += h) {
            const ON_2dPoint p(x, y);
            if (inside(samples, p) && distanceToLoops(samples, p) > 0.55 * h) inner.push_back(p);
        }
    // Delaunay; where an outline edge did not come out as a triangle edge, that edge is cut in two and it is done again.
    std::vector<ON_2dPoint> pts;
    std::vector<std::array<int, 3>> tris;
    int boundaryCount = 0;
    for (int attempt = 0;; ++attempt) {
        pts.clear();
        for (const auto& l : samples) pts.insert(pts.end(), l.begin(), l.end());
        boundaryCount = int(pts.size());
        pts.insert(pts.end(), inner.begin(), inner.end());
        std::vector<int> used;
        const auto all = delaunayTriangles(pts, &used);
        tris.clear();
        std::set<std::pair<int, int>> edges;
        for (auto t : all) {
            for (int& v : t) v = used[size_t(v)];
            if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
            const ON_2dPoint &a = pts[size_t(t[0])], &b = pts[size_t(t[1])], &c = pts[size_t(t[2])];
            const double ar = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
            if (std::abs(ar) < 1e-12 * h * h) continue;
            if (ar < 0) std::swap(t[1], t[2]);
            if (!inside(samples, ON_2dPoint((a.x + b.x + c.x) / 3, (a.y + b.y + c.y) / 3))) continue;
            tris.push_back(t);
            for (int k = 0; k < 3; ++k) edges.insert(SubDNet::key(t[size_t(k)], t[size_t((k + 1) % 3)]));
        }
        bool missing = false;
        int base = 0;
        for (auto& l : samples) {
            std::vector<ON_2dPoint> next;
            const int n = int(l.size());
            for (int i = 0; i < n; ++i) {
                next.push_back(l[size_t(i)]);
                if (!edges.count(SubDNet::key(base + i, base + (i + 1) % n))) {
                    missing = true;
                    next.push_back(0.5 * (l[size_t(i)] + l[size_t((i + 1) % n)]));
                }
            }
            base += n;
            l = std::move(next);
        }
        if (!missing) break;
        if (attempt >= 6) return fail("The outline could not be meshed (it may cross itself).");
        // Lattice points now too near the finer outline dropped.
        std::erase_if(inner, [&](const ON_2dPoint& p) { return distanceToLoops(samples, p) <= 0.3 * h; });
    }
    if (tris.empty()) return fail("The outline could not be meshed.");
    // Points no triangle uses dropped.
    std::vector<int> remap(pts.size(), -1);
    m_x.clear();
    m_fixed.clear();
    for (auto& t : tris)
        for (int& v : t) {
            if (remap[size_t(v)] < 0) {
                remap[size_t(v)] = int(m_x.size());
                m_x.emplace_back(pts[size_t(v)].x, pts[size_t(v)].y, 0.0);
                m_fixed.push_back(v < boundaryCount ? 1 : 0);
            }
            v = remap[size_t(v)];
        }
    m_tri = std::move(tris);
    m_rest = m_x;
    m_v.assign(m_x.size(), ON_3dVector::ZeroVector);
    std::set<std::pair<int, int>> edgeSet;
    for (const auto& t : m_tri)
        for (int k = 0; k < 3; ++k) edgeSet.insert(SubDNet::key(t[size_t(k)], t[size_t((k + 1) % 3)]));
    m_edges.assign(edgeSet.begin(), edgeSet.end());
    m_len0.clear();
    for (const auto& [a, b] : m_edges) m_len0.push_back(m_x[size_t(a)].DistanceTo(m_x[size_t(b)]));
    m_vertTris.assign(m_x.size(), {});
    for (size_t t = 0; t < m_tri.size(); ++t)
        for (int v : m_tri[t]) m_vertTris[size_t(v)].push_back(int(t));
    // At Pressure 1 a sheet the size of the outline is held at about Stretch: the membrane's tension T balances
    // pressure p on a sphere of radius R when p R / 2 = T, and T = strain / Stretch.
    m_pressure = o.pressure * 2.0 / m_scale;
    m_dt = 0.4 * o.stretch;
    m_steps = 0;
    m_settled = false;
    return true;
}

void InflateSim::forces(std::vector<ON_3dVector>& f) const
{
    f.assign(m_x.size(), ON_3dVector::ZeroVector);
    // Pressure: each triangle pushes its corners out by the pressure times a third of its (area x normal).
    for (const auto& t : m_tri) {
        const ON_3dVector an = 0.5 * ON_CrossProduct(m_x[size_t(t[1])] - m_x[size_t(t[0])], m_x[size_t(t[2])] - m_x[size_t(t[0])]);
        for (int v : t) f[size_t(v)] += (m_pressure / 3.0) * an;
    }
    // Springs: tension (strain / Stretch per unit width, each edge a strip about 0.58 of its length wide); squashing
    // resisted at a twentieth of that.
    for (size_t e = 0; e < m_edges.size(); ++e) {
        const auto [a, b] = m_edges[e];
        ON_3dVector d = m_x[size_t(b)] - m_x[size_t(a)];
        const double L = d.Length();
        if (L < 1e-15) continue;
        d /= L;
        double strain = L / m_len0[e] - 1;
        if (strain < 0) strain *= 0.05;
        const double force = strain / m_o.stretch * 0.57735 * m_len0[e];
        f[size_t(a)] += force * d;
        f[size_t(b)] -= force * d;
    }
}

bool InflateSim::flips(int v, const ON_3dPoint& to) const
{
    if (to.z < 0) return true;
    for (int t : m_vertTris[size_t(v)]) {
        ON_3dPoint p[3];
        for (int k = 0; k < 3; ++k) p[k] = m_tri[size_t(t)][size_t(k)] == v ? to : m_x[size_t(m_tri[size_t(t)][size_t(k)])];
        const double a0 = cross2(m_rest[size_t(m_tri[size_t(t)][0])], m_rest[size_t(m_tri[size_t(t)][1])], m_rest[size_t(m_tri[size_t(t)][2])]);
        if (cross2(p[0], p[1], p[2]) < 0.02 * a0) return true;  // turned over (or nearly) seen from above
    }
    return false;
}

int InflateSim::step(int n)
{
    std::vector<ON_3dVector> f;
    const double mu = 0.93;
    int done = 0;
    for (; done < n && !m_settled; ++done) {
        forces(f);
        double fastest = 0;
        for (size_t i = 0; i < m_x.size(); ++i) {
            if (m_fixed[i]) continue;
            m_v[i] = mu * m_v[i] + m_dt * f[i];
            ON_3dPoint to = m_x[i] + m_v[i];
            if (flips(int(i), to)) {
                // Held back: only the height changes, or nothing.
                to = ON_3dPoint(m_x[i].x, m_x[i].y, std::max(0.0, to.z));
                if (flips(int(i), to)) to = m_x[i];
                m_v[i] = to - m_x[i];
            }
            fastest = std::max(fastest, m_v[i].Length());
            m_x[i] = to;
        }
        ++m_steps;
        if (m_steps > 50 && fastest < 1e-6 * m_scale) m_settled = true;
    }
    return done;
}

void InflateSim::run()
{
    if (m_o.iterations > 0) step(std::max(0, m_o.iterations - m_steps));
    else
        while (!m_settled && m_steps < 30000) step(500);
}

double InflateSim::height() const
{
    double h = 0;
    for (const ON_3dPoint& p : m_x) h = std::max(h, p.z);
    return h;
}

bool InflateSim::folded() const
{
    for (const ON_3dPoint& p : m_x)
        if (p.z < 0) return true;
    for (const auto& t : m_tri)
        if (cross2(m_x[size_t(t[0])], m_x[size_t(t[1])], m_x[size_t(t[2])]) <= 0) return true;
    return false;
}

ON_Mesh InflateSim::mesh() const
{
    // Top sheet's points, then the bottom's (the seam's shared).
    std::vector<int> bottom(m_x.size());
    ON_Mesh m;
    for (const ON_3dPoint& p : m_x) m.m_V.Append(ON_3fPoint(m_plane.PointAt(p.x, p.y, p.z)));
    for (size_t i = 0; i < m_x.size(); ++i) {
        if (m_fixed[i]) {
            bottom[i] = int(i);
            continue;
        }
        bottom[i] = m.m_V.Count();
        m.m_V.Append(ON_3fPoint(m_plane.PointAt(m_x[i].x, m_x[i].y, -m_x[i].z)));
    }
    for (const auto& t : m_tri) {
        m.SetTriangle(m.m_F.Count(), t[0], t[1], t[2]);
        m.SetTriangle(m.m_F.Count(), bottom[size_t(t[0])], bottom[size_t(t[2])], bottom[size_t(t[1])]);
    }
    m.ComputeVertexNormals();
    return m;
}

std::unique_ptr<ON_SubD> InflateSim::subd(std::string* why) const
{
    // Triangles paired into four-sided faces where the four corners are near right angles (best first).
    std::map<std::pair<int, int>, std::vector<int>> byEdge;
    for (size_t t = 0; t < m_tri.size(); ++t)
        for (int k = 0; k < 3; ++k) byEdge[SubDNet::key(m_tri[t][size_t(k)], m_tri[t][size_t((k + 1) % 3)])].push_back(int(t));
    struct Pair {
        double score;
        int t1, t2;
        std::array<int, 4> quad;
    };
    std::vector<Pair> pairs;
    for (const auto& [e, ts] : byEdge) {
        if (ts.size() != 2) continue;
        const auto &A = m_tri[size_t(ts[0])], &B = m_tri[size_t(ts[1])];
        // A runs a -> b; its third point c; B's third point d. The quad a, d, b, c (counterclockwise).
        int a = -1, b = -1, c = -1, d = -1;
        for (int k = 0; k < 3; ++k) {
            const int p = A[size_t(k)], q = A[size_t((k + 1) % 3)];
            if (SubDNet::key(p, q) == e) a = p, b = q, c = A[size_t((k + 2) % 3)];
        }
        for (int v : B)
            if (v != a && v != b) d = v;
        const std::array<int, 4> quad{a, d, b, c};
        double worst = 0;
        bool convex = true;
        for (int k = 0; k < 4; ++k) {
            const ON_3dPoint &p = m_rest[size_t(quad[size_t((k + 3) % 4)])], &q = m_rest[size_t(quad[size_t(k)])],
                             &r = m_rest[size_t(quad[size_t((k + 1) % 4)])];
            if (cross2(p, q, r) <= 0) convex = false;
            ON_3dVector u = p - q, w = r - q;
            u.Unitize(), w.Unitize();
            worst = std::max(worst, std::abs(std::acos(std::clamp(u * w, -1.0, 1.0)) - kPi / 2));
        }
        if (convex && worst < 50 * kPi / 180) pairs.push_back({worst, ts[0], ts[1], quad});
    }
    std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) { return x.score < y.score; });
    std::vector<char> paired(m_tri.size(), 0);
    std::vector<std::vector<int>> top;
    for (const Pair& p : pairs) {
        if (paired[size_t(p.t1)] || paired[size_t(p.t2)]) continue;
        paired[size_t(p.t1)] = paired[size_t(p.t2)] = 1;
        top.push_back({p.quad[0], p.quad[1], p.quad[2], p.quad[3]});
    }
    for (size_t t = 0; t < m_tri.size(); ++t)
        if (!paired[t]) top.push_back({m_tri[t][0], m_tri[t][1], m_tri[t][2]});
    SubDNet net;
    std::vector<int> bottom(m_x.size());
    for (const ON_3dPoint& p : m_x) net.pts.push_back(m_plane.PointAt(p.x, p.y, p.z));
    for (size_t i = 0; i < m_x.size(); ++i) {
        if (m_fixed[i]) {
            bottom[i] = int(i);
            continue;
        }
        bottom[i] = int(net.pts.size());
        net.pts.push_back(m_plane.PointAt(m_x[i].x, m_x[i].y, -m_x[i].z));
    }
    for (const auto& f : top) {
        net.faces.push_back(f);
        std::vector<int> g;
        for (auto it = f.rbegin(); it != f.rend(); ++it) g.push_back(bottom[size_t(*it)]);
        net.faces.push_back(g);
    }
    // The seam: the top sheet's open edges.
    for (const auto& [e, ts] : byEdge)
        if (ts.size() == 1) net.creases.insert(e);
    return subdOfNet(net, nullptr, why);
}

bool inflateOutline(const ON_Geometry& g, int face, std::vector<std::vector<ON_3dPoint>>& loops, ON_Plane& plane, double tol,
                    std::string* why)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    loops.clear();
    if (const auto* c = ON_Curve::Cast(&g)) {
        if (!c->IsClosed()) return fail("The curve is not closed.");
        if (!c->IsPlanar(&plane, std::max(tol, 1e-9))) return fail("The curve is not planar.");
        BalloonPath p = balloonPath(*c);
        std::vector<ON_3dPoint> l = p.pts;
        if (l.size() > 1) l.pop_back();
        loops.push_back(std::move(l));
        return true;
    }
    const auto* b = ON_Brep::Cast(&g);
    if (!b || b->m_F.Count() == 0) return fail("Choose a closed planar curve or a planar face.");
    if (face < 0) {
        if (b->m_F.Count() != 1) return fail("Pick one face of the polysurface.");
        face = 0;
    }
    if (face >= b->m_F.Count()) return fail("There is no such face.");
    const ON_BrepFace& f = b->m_F[face];
    const ON_Surface* srf = f.SurfaceOf();
    if (!srf || !srf->IsPlanar(&plane, std::max(tol, 1e-9))) return fail("The face is not planar.");
    std::vector<std::vector<ON_3dPoint>> outer, holes;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* loop = f.Loop(li);
        if (!loop) continue;
        std::vector<ON_3dPoint> pts;
        for (int ti = 0; ti < loop->TrimCount(); ++ti) {
            const ON_BrepTrim* t = loop->Trim(ti);
            if (!t) continue;
            const ON_Interval d = t->Domain();
            const int n = 48;
            for (int k = 0; k < n; ++k) {
                const ON_3dPoint uv = t->PointAt(d.ParameterAt(double(k) / n));
                pts.push_back(srf->PointAt(uv.x, uv.y));
            }
        }
        if (pts.size() < 3) continue;
        (loop->m_type == ON_BrepLoop::outer ? outer : holes).push_back(std::move(pts));
    }
    if (outer.empty()) return fail("The face has no outer edge.");
    loops.push_back(std::move(outer[0]));
    for (auto& h : holes) loops.push_back(std::move(h));
    return true;
}

std::unique_ptr<ON_SubD> inflateSkin(const ON_SubD& s, double thickness, std::string* why)
{
    SubDNet net = subdNet(s);
    // Each point's normal: the mean of its faces' (the net faces outwards).
    std::vector<ON_3dVector> normals(net.pts.size(), ON_3dVector::ZeroVector);
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const ON_3dVector n = net.normal(int(f));
        for (int v : net.faces[f]) normals[size_t(v)] += n;
    }
    SubDNet inner = net;
    for (size_t i = 0; i < inner.pts.size(); ++i) {
        ON_3dVector n = normals[i];
        if (n.Unitize()) inner.pts[i] -= thickness * n;
    }
    for (auto& f : inner.faces) std::reverse(f.begin(), f.end());
    net.append(inner);
    return subdOfNet(net, &s, why);
}

InflateMade inflate(const std::vector<std::vector<ON_3dPoint>>& loops, const ON_Plane& plane, const InflateOptions& o)
{
    InflateMade m;
    InflateSim sim;
    if (!sim.setup(loops, plane, o, &m.error)) return m;
    sim.run();
    m.steps = sim.steps();
    m.settled = sim.settled();
    m.height = sim.height();
    m.subd = sim.subd(&m.error);
    if (m.subd && o.thickness > 0) m.subd = inflateSkin(*m.subd, o.thickness, &m.error);
    if (m.subd) {
        const SubDNet net = subdNet(*m.subd);
        m.controlPoints = int(net.pts.size());
        m.creases = int(net.creases.size());
    }
    return m;
}

}  // namespace dn
