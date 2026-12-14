// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52B (docs/commands/structure.md section 4): the form against a compression-only (or, for a saddle, a tension)
// form on the same supports. See StructureFunicular.h. Our own code after the public force-density idea (a net whose
// edges each carry a force proportional to their length is in balance by a linear system); concept only.
#include "core/StructureFunicular.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <numeric>
#include <unordered_map>

#include "core/IsoRemesh.h"
#include "core/Meshing.h"
#include "core/SubD.h"
#include "core/VoxelField.h"

namespace dn::structure {

const double kDeviationBandTop[kDeviationBands - 1] = {0.02, 0.05, 0.10, 0.15, 0.25};

namespace {

const double kNaN = std::numeric_limits<double>::quiet_NaN();
// Heights scaled by this when the edges' force densities are worked out: the net is seen almost in plan (the
// compression-only form's balance in plan), but a wall's triangles keep a size.
constexpr double kLift = 0.05;

std::string fmt(const char* f, double v)
{
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}
std::string pct(double share) { return fmt(share < 0.095 ? "%.1f%%" : "%.0f%%", share * 100); }
std::string metres(double m) { return fmt(std::fabs(m) < 10 ? "%.1f m" : "%.0f m", m); }
std::string pointText(const ON_3dPoint& p)
{
    char b[96];
    std::snprintf(b, sizeof b, "%.6g,%.6g,%.6g", p.x, p.y, p.z);
    return b;
}

inline long long edgeKey(int a, int b) { return (static_cast<long long>(std::min(a, b)) << 32) | static_cast<unsigned>(std::max(a, b)); }

struct Net {
    std::vector<ON_3dPoint> p;
    std::vector<std::array<int, 3>> t;
};

void addMesh(Net& n, const ON_Mesh& m)
{
    const int base = int(n.p.size());
    for (int i = 0; i < m.m_V.Count(); ++i) n.p.push_back(m.Vertex(i));
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        n.t.push_back({base + f.vi[0], base + f.vi[1], base + f.vi[2]});
        if (f.IsQuad()) n.t.push_back({base + f.vi[0], base + f.vi[2], base + f.vi[3]});
    }
}

void weld(Net& n, double q)
{
    std::map<std::array<long long, 3>, int> at;
    std::vector<int> map(n.p.size());
    std::vector<ON_3dPoint> out;
    for (size_t i = 0; i < n.p.size(); ++i) {
        const std::array<long long, 3> key = {std::llround(n.p[i].x / q), std::llround(n.p[i].y / q), std::llround(n.p[i].z / q)};
        auto [it, fresh] = at.emplace(key, int(out.size()));
        if (fresh) out.push_back(n.p[i]);
        map[i] = it->second;
    }
    n.p = std::move(out);
    std::vector<std::array<int, 3>> kept;
    for (auto t : n.t) {
        for (int& i : t) i = map[size_t(i)];
        if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
        const ON_3dVector c = ON_CrossProduct(n.p[size_t(t[1])] - n.p[size_t(t[0])], n.p[size_t(t[2])] - n.p[size_t(t[0])]);
        if (!(c.Length() > 0)) continue;
        kept.push_back(t);
    }
    n.t = std::move(kept);
}

ON_Mesh meshOf(const std::vector<ON_3dPoint>& p, const std::vector<std::array<int, 3>>& t)
{
    ON_Mesh m(int(t.size()), int(p.size()), false, false);
    for (const ON_3dPoint& q : p) m.SetVertex(m.m_V.Count(), q);
    for (const auto& f : t) m.SetTriangle(m.m_F.Count(), f[0], f[1], f[2]);
    m.ComputeVertexNormals();
    return m;
}

double triArea(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) { return ON_CrossProduct(b - a, c - a).Length() / 2; }

// A sparse symmetric system over the free points: diag u_i - sum w_ij u_j = rhs_i, solved by conjugate gradients with
// the diagonal as preconditioner (warm started from u).
struct Laplace {
    std::vector<int> start, col;   // CSR of free-free neighbours
    std::vector<double> w, diag;
    int solve(const std::vector<double>& rhs, std::vector<double>& u, double relTol = 1e-9, int most = 4000) const
    {
        const size_t n = diag.size();
        if (n == 0) return 0;
        auto mul = [&](const std::vector<double>& x, std::vector<double>& y) {
            for (size_t i = 0; i < n; ++i) {
                double s = diag[i] * x[i];
                for (int k = start[i]; k < start[i + 1]; ++k) s -= w[size_t(k)] * x[size_t(col[size_t(k)])];
                y[i] = s;
            }
        };
        std::vector<double> r(n), z(n), d(n), q(n);
        mul(u, q);
        double bnorm = 0;
        for (size_t i = 0; i < n; ++i) r[i] = rhs[i] - q[i], bnorm += rhs[i] * rhs[i];
        bnorm = std::sqrt(bnorm);
        if (bnorm == 0) bnorm = 1;
        for (size_t i = 0; i < n; ++i) z[i] = r[i] / diag[i];
        d = z;
        double rz = 0;
        for (size_t i = 0; i < n; ++i) rz += r[i] * z[i];
        int it = 0;
        for (; it < most; ++it) {
            double rn = 0;
            for (size_t i = 0; i < n; ++i) rn += r[i] * r[i];
            if (std::sqrt(rn) <= relTol * bnorm) break;
            mul(d, q);
            double dq = 0;
            for (size_t i = 0; i < n; ++i) dq += d[i] * q[i];
            if (!(dq > 0)) break;
            const double a = rz / dq;
            for (size_t i = 0; i < n; ++i) u[i] += a * d[i], r[i] -= a * q[i];
            for (size_t i = 0; i < n; ++i) z[i] = r[i] / diag[i];
            double rz2 = 0;
            for (size_t i = 0; i < n; ++i) rz2 += r[i] * z[i];
            const double b = rz2 / rz;
            rz = rz2;
            for (size_t i = 0; i < n; ++i) d[i] = z[i] + b * d[i];
        }
        return it;
    }
};

// Clips a polygon (points, values) to value >= c (above) or value <= c (!above).
void clipPoly(const std::vector<ON_3dPoint>& p, const std::vector<double>& v, const std::vector<long long>& key, double c, bool above, long long level,
              std::vector<ON_3dPoint>& op, std::vector<double>& ov, std::vector<long long>& okey,
              const std::vector<std::array<int, 2>>& edgeOf, std::vector<std::array<int, 2>>& oedge)
{
    op.clear(), ov.clear(), okey.clear(), oedge.clear();
    const size_t n = p.size();
    auto in = [&](double x) { return above ? x >= c : x <= c; };
    for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        const bool a = in(v[i]), b = in(v[j]);
        if (a) op.push_back(p[i]), ov.push_back(v[i]), okey.push_back(key[i]), oedge.push_back(edgeOf[i]);
        if (a != b) {
            const double s = (c - v[i]) / (v[j] - v[i]);
            op.push_back(p[i] + s * (p[j] - p[i]));
            ov.push_back(c);
            // edgeOf[i]: the original triangle's edge the side from point i lies on ({-1,-1}: a cut across it). An iso
            // point on an original edge is keyed by that edge and the level, so the triangles on both sides share it.
            const std::array<int, 2>& e = edgeOf[i];
            okey.push_back(e[0] >= 0 ? (edgeKey(e[0], e[1]) * 16 + level) * 2 + 1 : -1);
            // The side leaving the new point: along the same edge when the polygon goes on inside, else the cut.
            oedge.push_back(b ? e : std::array<int, 2>{-1, -1});
        }
    }
}

}  // namespace

const char* deviationLevelKey(DeviationLevel l)
{
    switch (l) {
    case DeviationLevel::Small: return "small";
    case DeviationLevel::Medium: return "medium";
    case DeviationLevel::Large: return "large";
    }
    return "small";
}

ON_Color deviationBandColor(int band)
{
    // White to the diagram grammar's red (#E8472B) and a little deeper: one hue, light where the form follows.
    static const ON_Color c[kDeviationBands] = {ON_Color(246, 244, 241), ON_Color(248, 221, 213), ON_Color(244, 184, 168),
                                                ON_Color(238, 138, 113), ON_Color(232, 71, 43),   ON_Color(168, 48, 28)};
    return c[std::clamp(band, 0, kDeviationBands - 1)];
}

double deviationIndex(double p90Share) { return std::clamp(p90Share / 0.30, 0.0, 1.0); }
DeviationLevel deviationLevel(double p90Share)
{
    return p90Share < kDeviationSmall ? DeviationLevel::Small : p90Share < kDeviationLarge ? DeviationLevel::Medium : DeviationLevel::Large;
}

ON_Mesh blendToward(const ON_Mesh& design, const ON_Mesh& found, double t)
{
    ON_Mesh m(design);
    if (found.m_V.Count() != design.m_V.Count()) return m;
    t = std::clamp(t, 0.0, 1.0);
    for (int i = 0; i < m.m_V.Count(); ++i) {
        const ON_3dPoint a = design.Vertex(i), b = found.Vertex(i);
        m.SetVertex(i, a + t * (b - a));
    }
    m.m_N.SetCount(0);
    m.ComputeVertexNormals();
    return m;
}

FunicularResult funicular(const FunicularRequest& rq, const Library& lib)
{
    const auto t0 = std::chrono::steady_clock::now();
    FunicularResult R;
    R.metersPerUnit = rq.metersPerUnit > 0 ? rq.metersPerUnit : 0.001;
    R.blend = std::clamp(rq.blend, 0.0, 1.0);
    // ---- 52A's reading: the supports, the ground, the curvature shares
    Request sr;
    sr.forms = rq.forms;
    sr.groundZ = rq.groundZ;
    sr.terrain = rq.terrain;
    sr.supports = rq.supports;
    sr.metersPerUnit = R.metersPerUnit;
    sr.use = rq.use;
    sr.material = rq.material;
    sr.add = rq.add;
    sr.count = rq.count;
    R.read = suggest(sr, lib);
    if (!R.read.ok) {
        R.error = R.read.error;
        return R;
    }
    if (R.read.needSupports) {
        R.needSupports = true;
        R.error = "StructureFunicular: nothing touches the ground; pick the support points (Supports=Pick).";
        return R;
    }
    const Features& f = R.read.f;
    const double size = std::max(f.size, 1e-9);
    const double tol = std::max(size * 0.002, 1e-9);
    // ---- the form in even triangles
    const int wanted = std::clamp(rq.nodes, kFunicularNodesMin, kFunicularNodesMax);
    const double L = std::sqrt(2 * std::max(f.area, 1e-12) / (std::sqrt(3.0) * wanted));
    Net base;
    for (const auto& g : rq.forms) {
        if (!g) continue;
        ON_Mesh m;
        auto brepMesh = [&](const ON_Brep& b) {
            MeshSettings set = meshQuality(b, 1);
            set.maxAngle = 15;
            set.maxEdge = L;
            return closedMesh(b, set);
        };
        if (const auto* b = ON_Brep::Cast(g.get())) m = brepMesh(*b);
        else if (const auto* e = ON_Extrusion::Cast(g.get())) {
            if (ON_Brep* b = e->BrepForm()) {
                m = brepMesh(*b);
                delete b;
            }
        } else if (const auto* mm = ON_Mesh::Cast(g.get())) m = *mm;
        else if (const auto* sd = ON_SubD::Cast(g.get())) m = subdSurfaceMesh(*sd);
        if (m.m_F.Count()) addMesh(base, m);
    }
    weld(base, size * 1e-6);
    // Faces lying on the ground are not part of the net (a box's floor).
    if (!f.onTerrain) {
        std::vector<std::array<int, 3>> kept;
        for (const auto& t : base.t) {
            const ON_3dPoint &a = base.p[size_t(t[0])], &b = base.p[size_t(t[1])], &c = base.p[size_t(t[2])];
            ON_3dVector n = ON_CrossProduct(b - a, c - a);
            n.Unitize();
            const bool ground = a.z - f.groundZ < tol && b.z - f.groundZ < tol && c.z - f.groundZ < tol && std::fabs(n.z) > 0.9;
            if (!ground) kept.push_back(t);
        }
        base.t = std::move(kept);
    }
    if (base.t.empty()) {
        R.error = "StructureFunicular: the form has no faces off the ground to read.";
        return R;
    }
    ON_Mesh even;
    const ON_Mesh baseMesh = meshOf(base.p, base.t);
    const TriangleTree ref(trianglesOfMeshes({&baseMesh}));  // the form, finer than the net (for the map's lift too)
    {
        IsoRemeshSettings is;
        is.length = L;
        is.rounds = 4;
        is.featureAngle = 35;
        is.project = [&ref, L](const ON_3dPoint& p) {
            const auto n = ref.nearest(p, 4 * L);
            return n.triangle >= 0 ? n.point : p;
        };
        even = isotropicRemesh(baseMesh, is);
        if (even.m_F.Count() == 0) even = baseMesh;
    }
    Net net;
    addMesh(net, even);
    weld(net, size * 1e-7);
    const size_t n = net.p.size();
    R.nodes = int(n);
    R.triangles = int(net.t.size());
    const std::vector<ON_3dPoint>& P = net.p;
    // ---- the edges and their force densities (cotangent weights, seen almost in plan)
    std::unordered_map<long long, double> wEdge;
    std::unordered_map<long long, int> faceCount;
    wEdge.reserve(net.t.size() * 3);
    std::vector<double> nodeArea0(n, 0);
    for (const auto& t : net.t) {
        ON_3dPoint q[3];
        for (int k = 0; k < 3; ++k) {
            const ON_3dPoint& s = P[size_t(t[size_t(k)])];
            q[k] = ON_3dPoint(s.x, s.y, kLift * s.z);
        }
        for (int k = 0; k < 3; ++k) {
            const int i = t[size_t((k + 1) % 3)], j = t[size_t((k + 2) % 3)];
            const ON_3dVector e1 = q[(k + 1) % 3] - q[k], e2 = q[(k + 2) % 3] - q[k];
            const double cr = ON_CrossProduct(e1, e2).Length();
            const double cot = cr > 1e-300 ? (e1 * e2) / cr : 0;
            wEdge[edgeKey(i, j)] += 0.5 * cot;
            ++faceCount[edgeKey(i, j)];
        }
        const double a = triArea(P[size_t(t[0])], P[size_t(t[1])], P[size_t(t[2])]);
        for (int k = 0; k < 3; ++k) nodeArea0[size_t(t[size_t(k)])] += a / 3;
    }
    std::vector<std::vector<std::pair<int, double>>> nb(n);
    double wSum = 0;
    for (const auto& [k, w] : wEdge) wSum += std::fabs(w);
    const double wMin = 1e-3 * (wEdge.empty() ? 1 : wSum / double(wEdge.size()));
    for (const auto& [k, w] : wEdge) {
        const int a = int(k >> 32), b = int(k & 0xffffffff);
        const double ww = std::max(w, wMin);  // a negative weight (an obtuse pair) would let the net fold
        nb[size_t(a)].push_back({b, ww});
        nb[size_t(b)].push_back({a, ww});
    }
    std::vector<char> boundary(n, 0);
    for (const auto& [k, c] : faceCount)
        if (c == 1) boundary[size_t(k >> 32)] = boundary[size_t(k & 0xffffffff)] = 1;
    // ---- the supports: points of the net near 52A's support lines and points
    std::vector<char> held(n, 0);
    const double near = std::max(0.35 * L, tol);
    auto segDist = [](const ON_3dPoint& p, const ON_Line& l) {
        double t = 0;
        l.ClosestPointTo(p, &t);
        t = std::clamp(t, 0.0, 1.0);
        return p.DistanceTo(l.PointAt(t));
    };
    for (const SupportGroup& g : R.read.supports) {
        bool any = false;
        for (size_t i = 0; i < n; ++i) {
            bool on = false;
            for (const ON_Line& l : g.lines)
                if (segDist(P[i], l) < near) {
                    on = true;
                    break;
                }
            if (!on && g.lines.empty())
                for (const ON_3dPoint& q : g.points)
                    if (P[i].DistanceTo(q) < near) {
                        on = true;
                        break;
                    }
            if (on) held[i] = 1, any = true;
        }
        if (!any) {  // a point support between the net's points: its nearest point
            const ON_3dPoint c = g.lines.empty() ? g.centre : g.lines.front().PointAt(0.5);
            size_t best = 0;
            for (size_t i = 1; i < n; ++i)
                if (P[i].DistanceTo(c) < P[best].DistanceTo(c)) best = i;
            if (n) held[best] = 1;
        }
    }
    // ---- which path: compression (hanging net upside down) or tension (a saddle)
    bool anyFreeEdge = false;
    for (size_t i = 0; i < n; ++i) anyFreeEdge = anyFreeEdge || (boundary[i] && !held[i]);
    if (rq.mode == FunicularMode::Tension) R.tension = true;
    else if (rq.mode == FunicularMode::Auto) {
        const double neg = f.share[int(Curv::Negative)], posv = f.share[int(Curv::Positive)];
        // A saddle: negative Gaussian curvature clearly over positive (a shallow hypar reads partly as single curvature).
        R.tension = neg >= 0.2 && neg >= 3 * posv;
        if (R.tension) {
            R.modeNote = "A saddle (negative Gaussian curvature " + pct(neg) + ", positive " + pct(posv) + "): compared with a tension net (prestress, edges held).";
            R.modeNoteZh = "马鞍形（负高斯曲率 " + pct(neg) + "，正高斯曲率 " + pct(posv) + "）：和受拉的找形（预张力，边缘固定）比。";
        } else {
            R.modeNote = "Compared with the hanging net turned upside down (compression only).";
            R.modeNoteZh = "和翻过来的悬挂网（只受压）比。";
        }
    }
    if (R.tension && !anyFreeEdge) {
        R.tension = false;
        R.notes.push_back("A tension net needs free edges to hold: the form has none besides its supports, so it is compared in compression.");
        R.notesZh.push_back("受拉找形要有可以固定的边，这个形体除了支座没有边，所以按受压比。");
    }
    if (R.tension) {
        R.modeNote = rq.mode == FunicularMode::Tension ? "Compared with a tension net (prestress, edges held), as asked." : R.modeNote;
        R.modeNoteZh = rq.mode == FunicularMode::Tension ? "按要求和受拉的找形（预张力，边缘固定）比。" : R.modeNoteZh;
        for (size_t i = 0; i < n; ++i)
            if (boundary[i]) held[i] = 1;
    } else if (rq.mode == FunicularMode::Compression) {
        R.modeNote = "Compared with the hanging net turned upside down (compression only), as asked.";
        R.modeNoteZh = "按要求和翻过来的悬挂网（只受压）比。";
    }
    // Pieces no support reaches are left out (held where they are, no deviation).
    std::vector<char> reached(n, 0);
    {
        std::vector<int> stack;
        for (size_t i = 0; i < n; ++i)
            if (held[i] && !reached[i]) reached[i] = 1, stack.push_back(int(i));
        while (!stack.empty()) {
            const int i = stack.back();
            stack.pop_back();
            for (const auto& [j, w] : nb[size_t(i)])
                if (!reached[size_t(j)]) reached[size_t(j)] = 1, stack.push_back(j);
        }
    }
    bool anyHeld = false;
    for (size_t i = 0; i < n; ++i) {
        anyHeld = anyHeld || held[i];
        if (!reached[i]) ++R.unsupportedNodes;
    }
    if (!anyHeld) {
        R.error = "StructureFunicular: no point of the net lies on a support.";
        return R;
    }
    if (R.unsupportedNodes) {
        R.notes.push_back(std::to_string(R.unsupportedNodes) + " points on pieces no support reaches are left out.");
        R.notesZh.push_back(std::to_string(R.unsupportedNodes) + " 个点在没有支座的块上，没算。");
    }
    // ---- the system over the free points
    std::vector<int> freeIdx(n, -1);
    std::vector<int> freeNodes;
    for (size_t i = 0; i < n; ++i)
        if (!held[i] && reached[i]) freeIdx[i] = int(freeNodes.size()), freeNodes.push_back(int(i));
    const size_t nf = freeNodes.size();
    Laplace sys;
    sys.start.assign(nf + 1, 0);
    sys.diag.assign(nf, 0);
    for (size_t a = 0; a < nf; ++a) {
        const int i = freeNodes[a];
        for (const auto& [j, w] : nb[size_t(i)]) {
            sys.diag[a] += w;
            if (freeIdx[size_t(j)] >= 0) sys.col.push_back(freeIdx[size_t(j)]), sys.w.push_back(w);
        }
        sys.start[a + 1] = int(sys.col.size());
    }
    // The held points' pull on the free ones (heights z of the held points).
    auto heldPull = [&](const std::vector<double>& z) {
        std::vector<double> b(nf, 0);
        for (size_t a = 0; a < nf; ++a)
            for (const auto& [j, w] : nb[size_t(freeNodes[a])])
                if (freeIdx[size_t(j)] < 0) b[a] += w * z[size_t(j)];
        return b;
    };
    std::vector<double> zD(n), zF(n);
    for (size_t i = 0; i < n; ++i) zD[i] = zF[i] = P[i].z;
    double topZ = -1e300, heldLo = 1e300, heldSum = 0, formLo = 1e300;
    int heldCount = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!reached[i]) continue;
        topZ = std::max(topZ, zD[i]);
        formLo = std::min(formLo, zD[i]);
        if (held[i]) heldLo = std::min(heldLo, zD[i]), heldSum += zD[i], ++heldCount;
    }
    R.heldNodes = heldCount;
    // The harmonic part: the held heights spread over the net (no load).
    std::vector<double> h(nf, 0);
    {
        std::vector<double> b = heldPull(zD);
        for (size_t a = 0; a < nf; ++a) h[a] = zD[size_t(freeNodes[a])];
        R.solverSteps += sys.solve(b, h);
    }
    if (R.tension) {
        for (size_t a = 0; a < nf; ++a) zF[size_t(freeNodes[a])] = h[a];
        R.rise = std::max(topZ - formLo, 1e-12);
        R.rounds = 1;
    } else {
        R.rise = std::max(topZ - heldSum / std::max(heldCount, 1), 1e-12);
        // The load part, made again from the found net's own areas until it settles.
        std::vector<double> u(nf, 0), area = nodeArea0;
        double lastChange = 1e300;
        for (int round = 0; round < 40; ++round) {
            std::vector<double> b(nf);
            for (size_t a = 0; a < nf; ++a) b[a] = area[size_t(freeNodes[a])];
            R.solverSteps += sys.solve(b, u);
            // Scaled so the top of the found form is the form's top.
            double umax = 0;
            for (double x : u) umax = std::max(umax, x);
            auto top = [&](double s) {
                double m = -1e300;
                for (size_t i = 0; i < n; ++i)
                    if (held[i] && reached[i]) m = std::max(m, zD[i]);
                for (size_t a = 0; a < nf; ++a) m = std::max(m, h[a] + s * u[a]);
                return m;
            };
            double s = 0;
            if (umax > 0 && top(0) < topZ) {
                double hi = (topZ - heldLo) / umax;
                for (int k = 0; k < 60 && top(hi) < topZ; ++k) hi *= 2;
                double lo = 0;
                for (int k = 0; k < 80; ++k) {
                    const double mid = (lo + hi) / 2;
                    (top(mid) < topZ ? lo : hi) = mid;
                }
                s = (lo + hi) / 2;
            }
            double change = 0;
            for (size_t a = 0; a < nf; ++a) {
                const double z = h[a] + s * u[a];
                change = std::max(change, std::fabs(z - zF[size_t(freeNodes[a])]));
                zF[size_t(freeNodes[a])] = z;
            }
            R.rounds = round + 1;
            // The net's own weight from its found shape.
            std::fill(area.begin(), area.end(), 0.0);
            for (const auto& t : net.t) {
                const ON_3dPoint a(P[size_t(t[0])].x, P[size_t(t[0])].y, zF[size_t(t[0])]);
                const ON_3dPoint b(P[size_t(t[1])].x, P[size_t(t[1])].y, zF[size_t(t[1])]);
                const ON_3dPoint c(P[size_t(t[2])].x, P[size_t(t[2])].y, zF[size_t(t[2])]);
                const double ar = triArea(a, b, c);
                for (int k = 0; k < 3; ++k) area[size_t(t[size_t(k)])] += ar / 3;
            }
            if (round > 0 && (change < 1e-5 * R.rise || (change >= lastChange && change < 1e-3 * R.rise))) break;
            lastChange = change;
        }
    }
    // ---- the meshes
    std::vector<ON_3dPoint> PF(P);
    for (size_t i = 0; i < n; ++i) PF[i].z = zF[i];
    R.design = meshOf(P, net.t);
    R.found = meshOf(PF, net.t);
    R.fixed = held;
    if (R.blend > 0) R.blended = blendToward(R.design, R.found, R.blend);
    // ---- the deviation: each point's distance to the found surface, + where the form is above it
    R.deviation.assign(n, kNaN);
    {
        const TriangleTree tree(trianglesOfMeshes({&R.found}));
        for (size_t i = 0; i < n; ++i) {
            if (!reached[i]) continue;
            const double dz = zD[i] - zF[i];
            if (held[i] && std::fabs(dz) < 1e-12) {
                R.deviation[i] = 0;
                continue;
            }
            const auto q = tree.nearest(P[i]);
            const double d = q.triangle >= 0 ? std::min(q.distance, std::fabs(dz)) : std::fabs(dz);
            R.deviation[i] = dz >= 0 ? d : -d;
        }
    }
    std::vector<double> share(n, 0);
    for (size_t i = 0; i < n; ++i) share[i] = std::isnan(R.deviation[i]) ? 0 : std::fabs(R.deviation[i]) / R.rise;
    {
        std::vector<std::pair<double, double>> sa;  // share, area
        double total = 0, mean = 0;
        for (size_t i = 0; i < n; ++i) {
            if (!reached[i]) continue;
            sa.push_back({share[i], nodeArea0[i]});
            total += nodeArea0[i];
            mean += share[i] * nodeArea0[i];
            if (share[i] > R.maxShare) R.maxShare = share[i], R.maxAt = P[i], R.maxSign = R.deviation[i] >= 0 ? 1 : -1;
        }
        std::sort(sa.begin(), sa.end());
        double acc = 0;
        for (const auto& [s, a] : sa) {
            acc += a;
            R.p90Share = s;
            if (acc >= 0.9 * total) break;
        }
        R.meanShare = total > 0 ? mean / total : 0;
    }
    R.level = deviationLevel(R.p90Share);
    R.index = deviationIndex(R.p90Share);
    // ---- the bands (the form's triangles cut along the band limits), a hair off the form
    {
        // A hair off the form, and above where the form bulges out of the net's flat triangles (their middles' distance
        // to the finer mesh of the form, its 95th percentile), so the form never shows through the map.
        double lift = size * 0.003;
        {
            std::vector<double> sag;
            for (const auto& t : net.t) {
                const ON_3dPoint c = (P[size_t(t[0])] + P[size_t(t[1])] + P[size_t(t[2])]) / 3;
                const auto q = ref.nearest(c, 2 * L);
                if (q.triangle >= 0) sag.push_back(q.distance);
            }
            if (!sag.empty()) {
                const size_t k = std::min(sag.size() - 1, size_t(0.95 * double(sag.size())));
                std::nth_element(sag.begin(), sag.begin() + long(k), sag.end());
                lift = std::max(lift, std::min(1.5 * sag[k], 0.02 * size));
            }
        }
        std::vector<ON_3dVector> nrm(n, ON_3dVector(0, 0, 0));
        for (const auto& t : net.t) {
            const ON_3dVector c = ON_CrossProduct(P[size_t(t[1])] - P[size_t(t[0])], P[size_t(t[2])] - P[size_t(t[0])]);
            for (int k = 0; k < 3; ++k) nrm[size_t(t[size_t(k)])] += c;
        }
        // Lifted toward the outside, or for an open form whose triangles mostly face down, toward the sky (a roof is
        // looked at from above).
        double up = 0;
        for (const auto& v : nrm) up += v.z;
        for (auto& v : nrm) {
            v.Unitize();
            if (up < 0) v = -v;
        }
        // And above the form as the view draws it: its display mesh's flat cells stand off the true surface (a hypar's
        // few cells by a good part of a metre); the 95th percentile of how far they stand out on the map's side.
        {
            std::vector<Triangle3> shown;
            for (const auto& g : rq.forms) {
                const auto dm = g ? cachedMesh(g) : nullptr;
                if (!dm) continue;
                for (const auto& f : dm->faces) {
                    shown.push_back({dm->vertices[size_t(f[0])], dm->vertices[size_t(f[1])], dm->vertices[size_t(f[2])]});
                    if (f[2] != f[3]) shown.push_back({dm->vertices[size_t(f[0])], dm->vertices[size_t(f[2])], dm->vertices[size_t(f[3])]});
                }
            }
            if (!shown.empty()) {
                const TriangleTree drawn(std::move(shown));
                std::vector<double> out;
                for (size_t i = 0; i < n; ++i) {
                    const auto q = drawn.nearest(P[i], 0.05 * size);
                    if (q.triangle >= 0) out.push_back(std::max(0.0, (q.point - P[i]) * nrm[i]));
                }
                if (!out.empty()) {
                    const size_t k = std::min(out.size() - 1, size_t(0.95 * double(out.size())));
                    std::nth_element(out.begin(), out.begin() + long(k), out.end());
                    lift = std::max(lift, std::min(1.5 * out[k] + size * 0.002, 0.03 * size));
                }
            }
        }
        std::vector<double> cuts = {0};
        for (double c : kDeviationBandTop) cuts.push_back(c);
        cuts.push_back(1e9);
        R.bands.resize(kDeviationBands);
        std::vector<std::unordered_map<long long, int>> index(kDeviationBands);
        for (int b = 0; b < kDeviationBands; ++b) {
            R.bands[size_t(b)].lo = cuts[size_t(b)];
            R.bands[size_t(b)].hi = cuts[size_t(b) + 1];
            R.bands[size_t(b)].color = deviationBandColor(b);
        }
        std::vector<ON_3dPoint> p1, p2;
        std::vector<double> v1, v2;
        std::vector<long long> k1, k2;
        std::vector<std::array<int, 2>> e1, e2;
        for (const auto& t : net.t) {
            if (!reached[size_t(t[0])] || !reached[size_t(t[1])] || !reached[size_t(t[2])]) continue;
            std::vector<ON_3dPoint> tp;
            std::vector<double> tv;
            std::vector<long long> tk;
            std::vector<std::array<int, 2>> te;
            for (int k = 0; k < 3; ++k) {
                const int i = t[size_t(k)];
                tp.push_back(P[size_t(i)] + lift * nrm[size_t(i)]);
                tv.push_back(share[size_t(i)]);
                tk.push_back(static_cast<long long>(i) * 2);
                te.push_back({std::min(t[size_t(k)], t[size_t((k + 1) % 3)]), std::max(t[size_t(k)], t[size_t((k + 1) % 3)])});
            }
            // te[k] is the edge from corner k to k+1; clipPoly reads edgeOf[i] as the edge leaving point i.
            const double vmin = std::min({tv[0], tv[1], tv[2]}), vmax = std::max({tv[0], tv[1], tv[2]});
            for (int b = 0; b < kDeviationBands; ++b) {
                const double lo = cuts[size_t(b)], hi = cuts[size_t(b) + 1];
                if (vmax < lo || (vmin >= hi && b < kDeviationBands - 1)) continue;
                clipPoly(tp, tv, tk, lo, true, b, p1, v1, k1, te, e1);
                if (p1.size() < 3) continue;
                if (b < kDeviationBands - 1) clipPoly(p1, v1, k1, hi, false, b + 1, p2, v2, k2, e1, e2);
                else p2 = p1, v2 = v1, k2 = k1, e2 = e1;
                if (p2.size() < 3) continue;
                DeviationBand& band = R.bands[size_t(b)];
                std::vector<int> ids;
                for (size_t q = 0; q < p2.size(); ++q) {
                    int id = -1;
                    if (k2[q] >= 0) {
                        auto [it, fresh] = index[size_t(b)].emplace(k2[q], band.mesh.m_V.Count());
                        if (fresh) band.mesh.SetVertex(band.mesh.m_V.Count(), p2[q]);
                        id = it->second;
                    } else {
                        id = band.mesh.m_V.Count();
                        band.mesh.SetVertex(id, p2[q]);
                    }
                    ids.push_back(id);
                }
                for (size_t q = 1; q + 1 < ids.size(); ++q) {
                    if (ids[0] == ids[q] || ids[q] == ids[q + 1] || ids[0] == ids[q + 1]) continue;
                    band.mesh.SetTriangle(band.mesh.m_F.Count(), ids[0], ids[q], ids[q + 1]);
                    band.area += triArea(p2[0], p2[q], p2[q + 1]);
                }
            }
        }
        for (DeviationBand& b : R.bands) b.mesh.ComputeVertexNormals();
    }
    // ---- the zones above 5 %: connected points, outlined by the 5 % line (and the form's edge where they reach it)
    {
        std::vector<int> comp(n, -1);
        std::vector<DeviationZone> zones;
        std::vector<double> weight;
        for (size_t s0 = 0; s0 < n; ++s0) {
            if (comp[s0] >= 0 || !reached[s0] || share[s0] < kDeviationZone) continue;
            const int id = int(zones.size());
            zones.emplace_back();
            DeviationZone& z = zones.back();
            ON_3dPoint c(0, 0, 0);
            double aSum = 0, sSum = 0;
            std::vector<int> stack = {int(s0)};
            comp[s0] = id;
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                const double a = nodeArea0[size_t(i)];
                c += a * P[size_t(i)];
                aSum += a;
                sSum += a * (R.deviation[size_t(i)] >= 0 ? 1 : -1);
                if (share[size_t(i)] > z.peak) z.peak = share[size_t(i)], z.at = P[size_t(i)];
                for (const auto& [j, w] : nb[size_t(i)])
                    if (comp[size_t(j)] < 0 && reached[size_t(j)] && share[size_t(j)] >= kDeviationZone) comp[size_t(j)] = id, stack.push_back(j);
            }
            z.area = aSum;
            z.centre = aSum > 0 ? c / aSum : P[s0];
            z.sign = sSum >= 0 ? 1 : -1;
        }
        // Outline segments: the 5 % line through each triangle, and the form's edges inside a zone.
        std::vector<std::vector<ON_Line>> segs(zones.size());
        for (const auto& t : net.t) {
            int owner = -1;
            for (int k = 0; k < 3; ++k)
                if (comp[size_t(t[size_t(k)])] >= 0) owner = comp[size_t(t[size_t(k)])];
            if (owner < 0) continue;
            std::vector<ON_3dPoint> cross;
            for (int k = 0; k < 3; ++k) {
                // The lower index first, so both triangles of an edge put its crossing at the very same place.
                const int i = std::min(t[size_t(k)], t[size_t((k + 1) % 3)]), j = std::max(t[size_t(k)], t[size_t((k + 1) % 3)]);
                const double a = share[size_t(i)] - kDeviationZone, b = share[size_t(j)] - kDeviationZone;
                if ((a >= 0) != (b >= 0)) cross.push_back(P[size_t(i)] + (a / (a - b)) * (P[size_t(j)] - P[size_t(i)]));
                if (faceCount[edgeKey(i, j)] == 1 && (a >= 0 || b >= 0)) {
                    // Along the form's edge: the part inside the zone.
                    const ON_3dPoint from = a >= 0 ? P[size_t(i)] : P[size_t(i)] + (a / (a - b)) * (P[size_t(j)] - P[size_t(i)]);
                    const ON_3dPoint to = b >= 0 ? P[size_t(j)] : P[size_t(i)] + (a / (a - b)) * (P[size_t(j)] - P[size_t(i)]);
                    if (from.DistanceTo(to) > 0) segs[size_t(owner)].push_back(ON_Line(from, to));
                }
            }
            if (cross.size() == 2 && cross[0].DistanceTo(cross[1]) > 0) segs[size_t(owner)].push_back(ON_Line(cross[0], cross[1]));
        }
        double totalArea = 0;
        for (size_t i = 0; i < n; ++i)
            if (reached[i]) totalArea += nodeArea0[i];
        const double chainTol = L * 1e-6;
        for (size_t zi = 0; zi < zones.size(); ++zi) {
            DeviationZone& z = zones[zi];
            if (z.area < 0.005 * totalArea && z.peak < kDeviationLarge) continue;
            std::vector<ON_Line>& ls = segs[zi];
            std::vector<char> used(ls.size(), 0);
            // Chained by end points (hashed on a grid of chainTol).
            auto keyOf = [&](const ON_3dPoint& p) {
                return std::array<long long, 3>{std::llround(p.x / (chainTol * 100)), std::llround(p.y / (chainTol * 100)), std::llround(p.z / (chainTol * 100))};
            };
            std::map<std::array<long long, 3>, std::vector<size_t>> ends;
            for (size_t i = 0; i < ls.size(); ++i) ends[keyOf(ls[i].from)].push_back(i), ends[keyOf(ls[i].to)].push_back(i);
            for (size_t s = 0; s < ls.size(); ++s) {
                if (used[s]) continue;
                used[s] = 1;
                ON_Polyline pl;
                pl.Append(ls[s].from);
                pl.Append(ls[s].to);
                for (int dir = 0; dir < 2; ++dir) {
                    for (bool grew = true; grew;) {
                        grew = false;
                        const ON_3dPoint end = dir == 0 ? *pl.Last() : pl[0];
                        for (size_t i : ends[keyOf(end)]) {
                            if (used[i]) continue;
                            const ON_Line& l = ls[i];
                            ON_3dPoint next;
                            if (keyOf(l.from) == keyOf(end)) next = l.to;
                            else if (keyOf(l.to) == keyOf(end)) next = l.from;
                            else continue;
                            used[i] = 1;
                            if (dir == 0) pl.Append(next);
                            else pl.Insert(0, next);
                            grew = true;
                            break;
                        }
                    }
                }
                if (pl.Count() >= 3 || pl.Length() > 2 * L) z.outline.push_back(pl);
            }
            R.zones.push_back(std::move(z));
        }
        std::sort(R.zones.begin(), R.zones.end(), [](const DeviationZone& a, const DeviationZone& b) { return a.peak > b.peak; });
        if (R.zones.size() > 6) R.zones.resize(6);
    }
    // ---- the largest deviations, apart from one another
    {
        std::vector<size_t> order;
        for (size_t i = 0; i < n; ++i)
            if (reached[i] && share[i] >= 0.01) order.push_back(i);
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return share[a] > share[b]; });
        // Each zone's peak first (the zones are sorted by it), then the next largest apart from those.
        std::vector<size_t> first;
        for (const DeviationZone& z : R.zones)
            for (size_t i : order)
                if (P[i].DistanceTo(z.at) < 1e-9 * size + 1e-12) {
                    first.push_back(i);
                    break;
                }
        order.insert(order.begin(), first.begin(), first.end());
        for (size_t i : order) {
            if (int(R.marks.size()) >= std::max(0, rq.marks)) break;
            bool apart = true;
            for (const DeviationMark& m : R.marks) apart = apart && std::hypot(m.at.x - P[i].x, m.at.y - P[i].y) + std::fabs(m.at.z - P[i].z) > 0.25 * size;
            // Card 52E (52B's leftover): each value marked once. A symmetric form has the same deviation in two or four
            // places, which in a side view stood on one another ("10% 10%"); the next value apart is marked instead.
            for (const DeviationMark& m : R.marks) apart = apart && pct(m.share) != pct(share[i]);
            if (!apart) continue;
            R.marks.push_back({P[i], share[i], R.deviation[i] >= 0 ? 1 : -1});
        }
    }
    // ---- 52A ranked again with the deviation known
    sr.deviation = R.index;
    Result again = suggest(sr, lib);
    if (again.ok) R.read = std::move(again);
    R.ok = true;
    R.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return R;
}

// ------------------------------------------------------------------ the report

std::string funicularReport(const FunicularResult& r, bool zh)
{
    if (!r.ok) return r.error + "\n" + conceptNote();
    const double mpu = r.metersPerUnit;
    std::string s;
    auto line = [&](const std::string& t) { s += t + "\n"; };
    const std::string timing = std::to_string(r.nodes) + (zh ? " 个节点，" : " nodes, ") + std::to_string(r.rounds) +
                               (zh ? " 轮载荷（" : (r.rounds == 1 ? " load round (" : " load rounds (")) + std::to_string(r.solverSteps) +
                               (zh ? " 步求解），" : " solver steps), ") + fmt("%.0f ms", r.ms);
    auto signText = [&](int sign) {
        if (r.tension) return std::string(zh ? (sign > 0 ? "形态高出受拉平衡面" : "形态低于受拉平衡面") : (sign > 0 ? "the form above the tension surface" : "the form below the tension surface"));
        return std::string(zh ? (sign > 0 ? "形态高出受压形状" : "形态低于受压形状") : (sign > 0 ? "the form above the compression form" : "the form below the compression form"));
    };
    if (zh) {
        line("找形偏差（StructureFunicular）：" + std::string(r.tension ? "受拉找形（力密度、预张力，边缘固定）" : "悬挂网翻过来（只受压，自重按面积）") + "，" + timing + "。");
        if (!r.modeNoteZh.empty()) line(r.modeNoteZh);
        line(std::string(r.tension ? "形体高度 " : "矢高 ") + metres(r.rise * mpu) + "，" + std::to_string(r.heldNodes) + " 个节点固定在支座" + (r.tension ? "和边缘" : "") + "上。");
        line("偏差（沿法向，占" + std::string(r.tension ? "高度" : "矢高") + "）：最大 " + pct(r.maxShare) + "，在 " + pointText(r.maxAt) + "（" + signText(r.maxSign) +
             "）；九成面积在 " + pct(r.p90Share) + " 以内，平均 " + pct(r.meanShare) + "。");
        int k = 0;
        for (const DeviationZone& z : r.zones)
            line("  区域 " + std::to_string(++k) + "：最大 " + pct(z.peak) + "，在 " + pointText(z.at) + "，面积约 " + fmt("%.0f", z.area * mpu * mpu) + " 平方米，" + signText(z.sign) + "。");
    } else {
        line("StructureFunicular: " + std::string(r.tension ? "tension net (force densities, prestress, edges held)" : "hanging net turned upside down (compression only, own weight by area)") +
             ", " + timing + ".");
        if (!r.modeNote.empty()) line(r.modeNote);
        line(std::string(r.tension ? "Height " : "Rise ") + metres(r.rise * mpu) + ", " + std::to_string(r.heldNodes) + " nodes held on the supports" + (r.tension ? " and edges." : "."));
        line("Deviation (along the normal, of the " + std::string(r.tension ? "height" : "rise") + "): largest " + pct(r.maxShare) + " at " + pointText(r.maxAt) + " (" +
             signText(r.maxSign) + "); 90% of the area within " + pct(r.p90Share) + ", mean " + pct(r.meanShare) + ".");
        int k = 0;
        for (const DeviationZone& z : r.zones)
            line("  Zone " + std::to_string(++k) + ": up to " + pct(z.peak) + " at " + pointText(z.at) + ", about " + fmt("%.0f", z.area * mpu * mpu) + " m², " + signText(z.sign) + ".");
    }
    // The reading.
    if (r.tension) {
        if (zh)
            line(r.level == DeviationLevel::Small    ? "读法：偏差小——这个马鞍形就是受拉的平衡面，索网、张拉膜顺着它走；双曲抛物面壳也合适。"
                 : r.level == DeviationLevel::Medium ? "读法：偏差中等——圈出的区域不在受拉平衡面上：膜在那里会起皱或要更大的预张力，可以调边缘或加索。"
                                                     : "读法：偏差大——这个形态不是受拉的平衡面，索网、膜做不出来；要么改形态（让边缘决定曲面），要么换成靠弯的结构（规则主结构 + 表皮、桁架）。");
        else
            line(r.level == DeviationLevel::Small    ? "Reading: small - the saddle is a surface in balance in tension; a cable net or membrane follows it, and a hypar shell suits it."
                 : r.level == DeviationLevel::Medium ? "Reading: medium - the circled zones are off the tension surface: a membrane would wrinkle or need more prestress there; adjust the edges or add cables."
                                                     : "Reading: large - the form is not in balance in tension; a cable net or membrane cannot take it. Reshape it (let the edges set the surface) or use a structure that bends (regular structure + skin, trusses).");
    } else {
        if (zh)
            line(r.level == DeviationLevel::Small    ? "读法：偏差小——形态顺着只受压的形状走：壳、网壳主要受压，可以做得很薄。"
                 : r.level == DeviationLevel::Medium ? "读法：偏差中等——大部分受压，但圈出的区域会受弯：那里要加厚或加肋。"
                                                     : "读法：偏差大——这个形态主要靠弯，壳不合适；“规则主结构 + 表皮”、桁架的排序提前了。");
        else
            line(r.level == DeviationLevel::Small    ? "Reading: small - the form follows the compression-only form: a shell or gridshell works mostly in compression and can be thin."
                 : r.level == DeviationLevel::Medium ? "Reading: medium - mostly in compression, but the circled zones bend: thicken them or add ribs there."
                                                     : "Reading: large - the form works mostly in bending; a shell does not suit it. Regular structure + skin and trusses move up the ranking.");
    }
    // The ranking with the deviation.
    if (!r.read.shown.empty()) {
        std::string list;
        int k = 0;
        for (size_t i : r.read.shown) {
            const Candidate& c = r.read.ranked[i];
            list += (k ? (zh ? "，" : ", ") : "") + std::to_string(k + 1) + ". " + (zh ? c.system->nameZh : c.system->name) + " " + fmt("%.0f", c.score);
            ++k;
        }
        line((zh ? "按这个偏差重排的候选（StructureSuggest Deviation=Yes）：" : "Candidates ranked with this deviation (StructureSuggest Deviation=Yes): ") + list +
             (zh ? "。" : "."));
    }
    for (size_t i = 0; i < r.notes.size(); ++i) line((zh ? "注意：" : "Note: ") + (zh ? r.notesZh[i] : r.notes[i]));
    if (r.blend > 0)
        line(zh ? "往找形形状靠 " + fmt("%.0f%%", r.blend * 100) + "：结果是新的网格，原形没动。"
                : "Blended " + fmt("%.0f%%", r.blend * 100) + " toward the found form: a new mesh; the form itself is unchanged.");
    line(conceptNote());
    return s;
}

json::Value funicularJson(const FunicularResult& r)
{
    using json::Value;
    Value o = Value::object();
    o.set("concept_only", Value::string(conceptNote()));
    if (!r.ok) {
        o.set("error", Value::string(r.error));
        o.set("need_supports", Value::boolean(r.needSupports));
        return o;
    }
    const double mpu = r.metersPerUnit;
    auto pt = [](const ON_3dPoint& p) {
        Value a = Value::array();
        a.push(Value::number(p.x)), a.push(Value::number(p.y)), a.push(Value::number(p.z));
        return a;
    };
    auto p1 = [](double share) { return Value::number(std::round(share * 1000) / 10); };
    o.set("mode", Value::string(r.tension ? "tension" : "compression"));
    o.set("nodes", Value::number(r.nodes));
    o.set("rounds", Value::number(r.rounds));
    o.set("solver_steps", Value::number(r.solverSteps));
    o.set("ms", Value::number(std::round(r.ms)));
    o.set("rise", Value::number(r.rise));
    o.set("rise_m", Value::number(r.rise * mpu));
    o.set("max_pct", p1(r.maxShare));
    o.set("max_at", pt(r.maxAt));
    o.set("max_sign", Value::number(r.maxSign));
    o.set("p90_pct", p1(r.p90Share));
    o.set("mean_pct", p1(r.meanShare));
    o.set("reading", Value::string(deviationLevelKey(r.level)));
    o.set("index", Value::number(std::round(r.index * 1000) / 1000));
    Value zs = Value::array();
    for (const DeviationZone& z : r.zones) {
        Value x = Value::object();
        x.set("peak_pct", p1(z.peak));
        x.set("at", pt(z.at));
        x.set("centre", pt(z.centre));
        x.set("area_m2", Value::number(std::round(z.area * mpu * mpu * 10) / 10));
        x.set("sign", Value::number(z.sign));
        zs.push(x);
    }
    o.set("zones", zs);
    Value ms = Value::array();
    for (const DeviationMark& m : r.marks) {
        Value x = Value::object();
        x.set("pct", p1(m.share));
        x.set("at", pt(m.at));
        x.set("sign", Value::number(m.sign));
        ms.push(x);
    }
    o.set("marks", ms);
    Value cs = Value::array();
    for (size_t i : r.read.shown) {
        Value x = Value::object();
        x.set("id", Value::string(r.read.ranked[i].system->id));
        x.set("score", Value::number(std::round(r.read.ranked[i].score)));
        cs.push(x);
    }
    o.set("candidates", cs);
    Value ns = Value::array();
    for (const auto& s : r.notes) ns.push(Value::string(s));
    o.set("notes", ns);
    if (r.blend > 0) o.set("blend_pct", Value::number(std::round(r.blend * 100)));
    return o;
}

}  // namespace dn::structure
