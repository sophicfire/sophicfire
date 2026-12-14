// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card BASE-C (docs/commands/base_surface.md): big-form handles and the whole-cage fit. See BaseForm.h.

#include "core/BaseForm.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <queue>
#include <set>

#include "core/MirrorPlane.h"
#include "core/SubD.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

std::vector<const ON_SubDVertex*> verticesSorted(const ON_SubD& s)
{
    std::vector<const ON_SubDVertex*> out;
    ON_SubDVertexIterator it(s);
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) out.push_back(v);
    std::sort(out.begin(), out.end(), [](const ON_SubDVertex* a, const ON_SubDVertex* b) { return a->m_id < b->m_id; });
    return out;
}

double smoothstep(double x)
{
    x = std::clamp(x, 0.0, 1.0);
    return x * x * (3 - 2 * x);
}

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}

const char* axisName(int a) { return a == 0 ? "x" : a == 1 ? "y" : "z"; }

ON_3dPoint rotated(const ON_3dPoint& p, const ON_3dPoint& centre, const ON_3dVector& axis, double degrees)
{
    if (degrees == 0) return p;
    ON_Xform r;
    r.Rotation(degrees * ON_PI / 180.0, axis, centre);
    return r * p;
}

double percentile(std::vector<double> v, double q)
{
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, size_t(std::floor(q * double(v.size() - 1) + 0.5)))];
}

}  // namespace

FormFrame formFrameOf(const ON_SubD& s, int axis)
{
    FormFrame f;
    const auto vs = verticesSorted(s);
    for (const auto* v : vs) f.box.Set(v->ControlNetPoint(), true);
    const ON_3dVector d = f.box.Diagonal();
    f.axis = axis >= 0 && axis <= 2 ? axis : (d.x >= d.y ? 0 : 1);
    // A half model: all on one side of a plane with open edges on it; else a whole one symmetric about it. Card CAGE2:
    // the plane wherever the cage stands (core/MirrorPlane.h), not only the world's through 0.
    std::vector<ON_3dPoint> pts;
    for (const auto* v : vs) pts.push_back(v->ControlNetPoint());
    MirrorSearch how;
    how.halfTol = 1e-4;
    how.wholeTol = 0.005;
    how.maxPoints = 3000;
    ON_SubDEdgeIterator it(s);
    for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge())
        if (e->FaceCount() == 1 && e->Vertex(0) && e->Vertex(1)) how.openEdges.push_back({e->Vertex(0)->ControlNetPoint(), e->Vertex(1)->ControlNetPoint()});
    f.plane = findMirrorPlane(pts, how);
    if (f.plane.found && f.plane.axis >= 0) f.mirror = f.plane.axis, f.mirrorAt = f.plane.origin[f.plane.axis];
    return f;
}

FormHandleResult formHandle(const ON_SubD& s, const FormHandleOp& op)
{
    FormHandleResult r;
    const FormFrame fr = formFrameOf(s, op.axis);
    const auto vs = verticesSorted(s);
    if (vs.empty()) { r.why = "the SubD has no points"; return r; }
    std::vector<ON_3dPoint> P;
    for (const auto* v : vs) P.push_back(v->ControlNetPoint());
    const std::vector<ON_3dPoint> P0 = P;
    const int a = fr.axis;
    const double at0 = fr.mirrorAt;
    const bool half = fr.mirror >= 0 && (fr.box.m_min[fr.mirror] - at0 >= -1e-6 * fr.box.Diagonal().Length() || fr.box.m_max[fr.mirror] - at0 <= 1e-6 * fr.box.Diagonal().Length());
    std::vector<std::string> did;
    auto boxNow = [&]() {
        ON_BoundingBox b;
        for (const auto& p : P) b.Set(p, true);
        return b;
    };
    // Where each cross axis is held: the mirror plane (0), the ground (z), else the middle.
    auto anchorOf = [&](int k, const ON_BoundingBox& b) { return k == fr.mirror ? at0 : k == 2 ? b.m_min.z : 0.5 * (b.m_min[k] + b.m_max[k]); };
    auto extent = [&](int k, const ON_BoundingBox& b) {
        if (k == fr.mirror && half) return 2 * std::max(std::abs(b.m_min[k] - at0), std::abs(b.m_max[k] - at0));
        return b.m_max[k] - b.m_min[k];
    };

    // 1. Overall sizes: the longest horizontal side is the length, the other the width, z the height.
    if (op.length || op.width || op.height) {
        const ON_BoundingBox b = boxNow();
        const int h1 = (b.m_max.x - b.m_min.x) >= extent(1, b) ? 0 : 1, h2 = 1 - h1;
        const std::pair<int, std::optional<double>> sizes[3] = {{h1, op.length}, {h2, op.width}, {2, op.height}};
        for (const auto& [k, want] : sizes) {
            if (!want) continue;
            const double now = extent(k, b);
            if (!(now > 0) || !(*want > 0)) { r.why = "a size must be above zero"; return r; }
            const double f = *want / now, at = anchorOf(k, b);
            for (auto& p : P) p[k] = at + (p[k] - at) * f;
            did.push_back(std::string(k == h1 ? "length" : k == h2 ? "width" : "height") + " " + num(now) + " -> " + num(*want));
        }
    }
    const ON_BoundingBox b = boxNow();
    const double len = std::max(b.m_max[a] - b.m_min[a], 1e-12);
    auto u = [&](const ON_3dPoint& p) { return std::clamp((p[a] - b.m_min[a]) / len, 0.0, 1.0); };
    ON_3dVector axisDir(0, 0, 0);
    axisDir[a] = 1;
    ON_3dPoint anchor;
    for (int k = 0; k < 3; ++k) anchor[k] = k == a ? 0 : anchorOf(k, b);

    // 2. One section.
    if (op.at) {
        const double fall = op.falloff > 0 ? op.falloff : 0.25 * len;
        // the axis it tilts about: across the main axis and level (for an upright main axis: x)
        ON_3dVector tiltAxis = a == 2 ? ON_3dVector::XAxis : ON_CrossProduct(ON_3dVector::ZAxis, axisDir);
        tiltAxis.Unitize();
        int n = 0;
        for (auto& p : P) {
            const double w = 1 - smoothstep(std::abs(p[a] - *op.at) / fall);
            if (w <= 0) continue;
            ++n;
            for (int k = 0; k < 3; ++k)
                if (k != a) p[k] = anchor[k] + (p[k] - anchor[k]) * (1 + w * (op.scale[k] - 1));
            p = p + w * op.move;
            if (op.tilt != 0) {
                ON_3dPoint c = anchor;
                c[a] = *op.at;
                p = rotated(p, c, tiltAxis, w * op.tilt);
            }
        }
        did.push_back("section at " + std::string(axisName(a)) + " = " + num(*op.at) + " (" + std::to_string(n) + " points within " + num(fall) + ")");
    }
    // 3. Over the whole length.
    if (op.taper != 1 || op.twist != 0 || op.lean.Length() > 0 || op.bow.Length() > 0) {
        ON_3dPoint twistCentre = anchor;
        if (a != 2) twistCentre.z = 0.5 * (b.m_min.z + b.m_max.z);
        for (auto& p : P) {
            const double t = u(p);
            if (op.taper != 1) {
                const double f = 1 + (op.taper - 1) * t;
                for (int k = 0; k < 3; ++k)
                    if (k != a) p[k] = anchor[k] + (p[k] - anchor[k]) * f;
            }
            if (op.twist != 0) p = rotated(p, twistCentre, axisDir, op.twist * t);
            p = p + t * op.lean + 4 * t * (1 - t) * op.bow;
        }
        if (op.taper != 1) did.push_back("taper to " + num(op.taper));
        if (op.twist != 0) did.push_back("twist " + num(op.twist) + " degrees");
        if (op.lean.Length() > 0) did.push_back("lean");
        if (op.bow.Length() > 0) did.push_back("bow");
    }
    // 4. A named set and its rings.
    if (!op.vertices.empty()) {
        std::map<unsigned, int> ix;
        for (size_t i = 0; i < vs.size(); ++i) ix[vs[i]->m_id] = int(i);
        std::vector<int> dist(vs.size(), -1);
        std::queue<int> q;
        for (unsigned id : op.vertices)
            if (auto it = ix.find(id); it != ix.end() && dist[size_t(it->second)] < 0) dist[size_t(it->second)] = 0, q.push(it->second);
        if (q.empty()) { r.why = "none of the named points is on this SubD"; return r; }
        while (!q.empty()) {
            const int i = q.front();
            q.pop();
            if (dist[size_t(i)] >= op.rings) continue;
            const ON_SubDVertex* v = vs[size_t(i)];
            for (unsigned e = 0; e < v->EdgeCount(); ++e) {
                const ON_SubDEdge* E = v->Edge(e);
                if (!E) continue;
                const ON_SubDVertex* w = E->Vertex(0) == v ? E->Vertex(1) : E->Vertex(0);
                const int j = ix[w->m_id];
                if (dist[size_t(j)] < 0) dist[size_t(j)] = dist[size_t(i)] + 1, q.push(j);
            }
        }
        ON_3dPoint c(0, 0, 0);
        int nc = 0;
        for (size_t i = 0; i < P.size(); ++i)
            if (dist[i] == 0) c += P[i], ++nc;
        c = c / double(nc);
        if (fr.mirror >= 0 && half) c[fr.mirror] = at0;
        for (size_t i = 0; i < P.size(); ++i) {
            if (dist[i] < 0) continue;
            const double w = dist[i] == 0 ? 1.0 : smoothstep(1.0 - double(dist[i]) / double(op.rings + 1));
            ON_3dPoint p = P[i];
            p = c + (p - c) * (1 + w * (op.setScale - 1));
            p = rotated(p, c, axisDir, w * op.setTurn);
            p = p + w * op.setMove;
            P[i] = p;
        }
        did.push_back(std::to_string(nc) + " named point(s) and " + std::to_string(op.rings) + " ring(s) round them");
    }
    // The mirror plane's points stay on it.
    if (fr.mirror >= 0 && half)
        for (size_t i = 0; i < P.size(); ++i)
            if (std::abs(P0[i][fr.mirror] - at0) <= 1e-6 * std::max(1.0, b.Diagonal().Length())) P[i][fr.mirror] = P0[i][fr.mirror];
    for (size_t i = 0; i < P.size(); ++i) {
        const double m = P[i].DistanceTo(P0[i]);
        if (m > 0) ++r.moved, r.maxMove = std::max(r.maxMove, m);
    }
    if (did.empty()) { r.why = "nothing to do: give Length=, Width=, Height=, At= (with Scale=, Move=, Tilt=), Taper=, Twist=, Lean=, Bow=, or Name= / Vertices= with Move=, Scale=, Turn="; return r; }
    r.subd = subdWithControlPoints(s, P);
    if (!r.subd) { r.why = "the SubD could not be changed"; return r; }
    for (size_t i = 0; i < did.size(); ++i) r.what += (i ? "; " : "") + did[i];
    r.what += std::string("; main axis ") + axisName(a) +
              (fr.mirror >= 0 ? std::string(", mirror plane ") + fr.plane.words() + (half ? " (half model)" : "")
               : fr.plane.found ? ", mirror plane " + fr.plane.words() + " (turned: the handles work along the world axes, the plane not kept)"
                                : "");
    return r;
}

FitBaseResult fitBase(const ON_SubD& s0, const TriangleTree& target, const FitBaseSettings& p)
{
    FitBaseResult r;
    if (target.empty()) { r.why = "no reference to fit to"; return r; }
    const FormFrame fr = formFrameOf(s0);
    const auto vs0 = verticesSorted(s0);
    const size_t n = vs0.size();
    if (!n) { r.why = "the SubD has no points"; return r; }
    std::map<const ON_SubDVertex*, int> ix;
    std::map<unsigned, int> byId;
    for (size_t i = 0; i < n; ++i) ix[vs0[i]] = int(i), byId[vs0[i]->m_id] = int(i);
    std::vector<std::vector<int>> nbr(n);
    std::vector<char> held(n, 0), onPlane(n, 0);
    for (size_t i = 0; i < n; ++i) {
        const ON_SubDVertex* v = vs0[i];
        for (unsigned e = 0; e < v->EdgeCount(); ++e) {
            const ON_SubDEdge* E = v->Edge(e);
            if (!E) continue;
            nbr[i].push_back(ix[E->Vertex(0) == v ? E->Vertex(1) : E->Vertex(0)]);
            if (p.keepCreases && E->FaceCount() == 2 && E->IsCrease()) held[i] = 1;
            // an open edge is a crease too (a sill, an opening's rim), held the same; not the mirror plane's, which
            // KeepMirror keeps on the plane and lets slide along it
            if (p.keepCreases && E->FaceCount() == 1 && E->Vertex(0) && E->Vertex(1)) {
                const double tolM = 1e-4 * std::max(fr.box.Diagonal().Length(), 1e-9);
                const bool onMirror = fr.plane.found && std::abs(fr.plane.dist(E->Vertex(0)->ControlNetPoint())) <= tolM &&
                                      std::abs(fr.plane.dist(E->Vertex(1)->ControlNetPoint())) <= tolM;
                if (!onMirror) held[i] = 1;
            }
        }
    }
    for (unsigned id : p.locked)
        if (auto it = byId.find(id); it != byId.end()) held[size_t(it->second)] = 1;
    const double diag = std::max(fr.box.Diagonal().Length(), 1e-9);
    // Card CAGE2: the mirror plane wherever it is (fr.plane); `k0` its world axis when it runs along one (-1 turned).
    const MirrorPlane& pl = fr.plane;
    const int k0 = pl.found ? pl.axis : -1;
    const double at0 = k0 >= 0 ? pl.origin[k0] : 0.0;
    const bool half = pl.found && pl.half;
    if (p.keepMirror && half)
        for (size_t i = 0; i < n; ++i) onPlane[i] = std::abs(pl.dist(vs0[i]->ControlNetPoint())) <= 1e-4 * diag;
    for (char h : held) r.held += h ? 1 : 0;
    double side = 0;
    if (half) {
        double far = 0;
        for (const auto* v : vs0)
            if (std::abs(pl.dist(v->ControlNetPoint())) > std::abs(far)) far = pl.dist(v->ControlNetPoint());
        side = far >= 0 ? 1.0 : -1.0;
    }

    std::vector<ON_3dPoint> cp;
    for (const auto* v : vs0) cp.push_back(v->ControlNetPoint());
    // A whole cage symmetric about its mirror plane stays symmetric: each point's partner (its mirror image's nearest
    // point), and after each step the pair made mirror images again.
    std::vector<int> partner;
    if (p.keepMirror && pl.found && !half) {
        partner.assign(n, -1);
        for (size_t i = 0; i < n; ++i) {
            const ON_3dPoint m = pl.reflect(cp[i]);
            double best = 1e300;
            for (size_t j = 0; j < n; ++j)
                if (const double d = m.DistanceTo(cp[j]); d < best) best = d, partner[i] = int(j);
            if (best > 0.01 * diag) partner[i] = -1;
        }
    }
    auto symmetrize = [&]() {
        if (partner.empty()) return;
        std::vector<ON_3dPoint> q = cp;
        for (size_t i = 0; i < n; ++i) {
            if (partner[i] < 0) continue;
            const ON_3dPoint m = pl.reflect(cp[size_t(partner[i])]);
            q[i] = 0.5 * (cp[i] + m);
        }
        cp = q;
    };

    // The limit surface's samples: each point's limit point, and the middle of each edge's limit curve (its two points).
    struct Sample {
        ON_3dPoint at;
        int a = -1, b = -1;
        ON_3dVector normal = ON_3dVector::ZeroVector;  // the limit surface's, outward
    };
    auto samplesOf = [&](const ON_SubD& sd) {
        std::vector<Sample> out;
        const auto vs = verticesSorted(sd);
        std::vector<ON_3dVector> vn(vs.size(), ON_3dVector::ZeroVector);
        for (size_t i = 0; i < vs.size(); ++i) {
            const ON_3dVector nv = vs[i]->FaceCount() ? vs[i]->SurfaceNormal(vs[i]->Face(0), true) : ON_3dVector::ZeroVector;
            if (nv.IsValid()) vn[i] = nv;
        }
        for (size_t i = 0; i < vs.size() && i < n; ++i) out.push_back({vs[i]->SurfacePoint(), int(i), -1, vn[i]});
        const SubDShown sh = subdSmoothShown(sd, 1);
        std::map<unsigned, std::pair<int, int>> ends;
        ON_SubDEdgeIterator it(sd);
        for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge()) {
            auto ia = std::find_if(vs.begin(), vs.end(), [&](const ON_SubDVertex* v) { return v == e->Vertex(0); });
            auto ib = std::find_if(vs.begin(), vs.end(), [&](const ON_SubDVertex* v) { return v == e->Vertex(1); });
            if (ia != vs.end() && ib != vs.end()) ends[e->m_id] = {int(ia - vs.begin()), int(ib - vs.begin())};
        }
        for (size_t w = 0; w < sh.wire.size(); ++w) {
            if (sh.wire[w].size() < 3) continue;
            auto it2 = ends.find(sh.wireOwner[w]);
            if (it2 == ends.end()) continue;
            ON_3dVector en = vn[size_t(it2->second.first)] + vn[size_t(it2->second.second)];
            en.Unitize();
            out.push_back({sh.wire[w][sh.wire[w].size() / 2], it2->second.first, it2->second.second, en});
        }
        return out;
    };
    auto distances = [&](const std::vector<Sample>& ss, double& mean, double& p95) {
        std::vector<double> d;
        for (const auto& x : ss) d.push_back(target.nearest(x.at).distance);
        mean = 0;
        for (double x : d) mean += x;
        mean /= std::max<size_t>(1, d.size());
        p95 = percentile(d, 0.95);
    };

    std::unique_ptr<ON_SubD> cur = std::make_unique<ON_SubD>(s0);
    {
        const auto ss = samplesOf(*cur);
        r.samples = int(ss.size());
        distances(ss, r.meanBefore, r.p95Before);
    }
    // The box matched first (an affine map keeps the limit surface the same map of the cage).
    if (p.affine) {
        ON_BoundingBox ob;
        for (const auto& x : samplesOf(*cur)) ob.Set(x.at, true);
        ON_BoundingBox tb = target.box();
        if (half && k0 >= 0) {
            if (side > 0) tb.m_min[k0] = std::max(at0, tb.m_min[k0]);
            else tb.m_max[k0] = std::min(at0, tb.m_max[k0]);
        }
        for (int k = 0; k < 3; ++k) {
            if (half && k == k0) {
                const double o = side > 0 ? ob.m_max[k] - at0 : at0 - ob.m_min[k], t = side > 0 ? tb.m_max[k] - at0 : at0 - tb.m_min[k];
                if (o > 1e-12 && t > 1e-12)
                    for (auto& q : cp) q[k] = at0 + (q[k] - at0) * t / o;
                continue;
            }
            const double ol = ob.m_max[k] - ob.m_min[k], tl = tb.m_max[k] - tb.m_min[k];
            if (ol < 1e-12 || tl < 1e-12) continue;
            if (!partner.empty() && k == k0) {  // symmetric: scaled about the plane, not moved off it
                const double o = std::max(std::abs(ob.m_min[k] - at0), std::abs(ob.m_max[k] - at0)), t = 0.5 * tl;
                for (size_t i = 0; i < n; ++i)
                    if (!held[i]) cp[i][k] = at0 + (cp[i][k] - at0) * t / std::max(o, 1e-12);
                continue;
            }
            for (size_t i = 0; i < n; ++i)
                if (!held[i]) cp[i][k] = tb.m_min[k] + (cp[i][k] - ob.m_min[k]) * tl / ol;
        }
        // A turned plane: its points put back on it, a whole cage made symmetric again.
        if (pl.found && k0 < 0) {
            for (size_t i = 0; i < n; ++i)
                if (onPlane[i]) cp[i] = cp[i] - pl.dist(cp[i]) * pl.normal;
            symmetrize();
        }
        cur = subdWithControlPoints(s0, cp);
        if (!cur) { r.why = "the SubD could not be changed"; return r; }
    }
    const int passes = int(std::lround(std::clamp(p.stiffness, 0.0, 1.0) * 20));
    // The reference's own points (its triangles' middles, area-weighted, at most ~6000), for the pull the other way: each
    // pulls the nearest of our samples to it, so the base covers the whole reference (a one-way fit to a thin open shell
    // shrinks into it).
    std::vector<ON_3dPoint> refPts;
    std::vector<double> refW;
    std::vector<ON_3dVector> refN;
    bool facing = true;
    {
        const auto& tris = target.triangles();
        const size_t stride = std::max<size_t>(1, tris.size() / 6000);
        for (size_t t = 0; t < tris.size(); t += stride) {
            const auto& T = tris[t];
            const double a = 0.5 * ON_CrossProduct(T[1] - T[0], T[2] - T[0]).Length();
            if (!(a > 0)) continue;
            refPts.push_back((T[0] + T[1] + T[2]) / 3.0);
            refW.push_back(a);
            refN.push_back(target.normal(int(t)));
        }
        double tw = 0;
        for (double w : refW) tw += w;
        for (double& w : refW) w = w * double(refW.size()) / std::max(tw, 1e-300);
    }
    // Laplacian of the control net (its neighbours' middle minus itself).
    auto laplace = [&](const std::vector<ON_3dPoint>& q) {
        std::vector<ON_3dVector> L(n, ON_3dVector::ZeroVector);
        for (size_t i = 0; i < n; ++i) {
            if (nbr[i].empty()) continue;
            ON_3dPoint m(0, 0, 0);
            for (int j : nbr[i]) m += q[size_t(j)];
            L[i] = m / double(nbr[i].size()) - q[i];
        }
        return L;
    };
    double last = 1e300;
    int stall = 0;
    for (int round = 0; round < p.iterations; ++round) {
        const auto ss = samplesOf(*cur);
        std::vector<ON_3dVector> R(n, ON_3dVector::ZeroVector);
        std::vector<double> W(n, 0);
        double mean = 0;
        auto add = [&](const Sample& x, const ON_3dVector& d, double w) {
            if (x.b < 0) R[size_t(x.a)] += w * d, W[size_t(x.a)] += w;
            else R[size_t(x.a)] += 0.5 * w * d, R[size_t(x.b)] += 0.5 * w * d, W[size_t(x.a)] += 0.5 * w, W[size_t(x.b)] += 0.5 * w;
        };
        // The reference's faces turned the same way as ours pull fully, the others a quarter (an inner panel, a wheel
        // well's inside or the far side of a thin shell would pull the base in), unless the reference's faces are not consistently turned
        // (then fewer than a third would agree in the first round, and every face counts).
        int agree = 0, tried = 0;
        auto faces = [&](const Sample& x, int tri) {
            if (!facing || x.normal.IsZero() || tri < 0) return true;
            return x.normal * target.normal(tri) > 0.0;
        };
        for (const auto& x : ss) {
            const auto nn = target.nearest(x.at);
            if (nn.triangle < 0) continue;
            const ON_3dVector d = nn.point - x.at;
            mean += d.Length();
            ++tried;
            if (!x.normal.IsZero() && x.normal * target.normal(nn.triangle) > 0.0) ++agree;
            add(x, d, faces(x, nn.triangle) ? 1.0 : 0.25);  // turned away: a weak pull (an open bottom still closes up)
        }
        if (round == 0 && tried > 0 && agree * 3 < tried) facing = false;
        mean /= std::max<size_t>(1, ss.size());
        // the other way: each reference point pulls the nearest sample (a half model: only its side's points)
        if (!ss.empty()) {
            std::vector<ON_3dVector> pull(ss.size(), ON_3dVector::ZeroVector);
            std::vector<double> pw(ss.size(), 0);
            for (size_t k = 0; k < refPts.size(); ++k) {
                const ON_3dPoint& q = refPts[k];
                if (half && pl.dist(q) * side < -1e-6 * diag) continue;
                size_t best = 0;
                double bd = 1e300;
                for (size_t j = 0; j < ss.size(); ++j) {
                    const double d2 = ss[j].at.DistanceToSquared(q);
                    if (d2 < bd) bd = d2, best = j;
                }
                if (facing && !ss[best].normal.IsZero() && ss[best].normal * refN[k] <= 0.0) continue;
                pull[best] += refW[k] * (q - ss[best].at);
                pw[best] += refW[k];
            }
            for (size_t j = 0; j < ss.size(); ++j)
                if (pw[j] > 0) add(ss[j], pull[j] / pw[j], 1.0);
        }
        for (size_t i = 0; i < n; ++i)
            if (W[i] > 0) R[i] = R[i] / W[i];
        // smoothed over the cage: the points move together
        for (int k = 0; k < passes; ++k) {
            std::vector<ON_3dVector> S(n);
            for (size_t i = 0; i < n; ++i) {
                ON_3dVector m(0, 0, 0);
                for (int j : nbr[i]) m += R[size_t(j)];
                S[i] = nbr[i].empty() ? R[i] : 0.5 * R[i] + 0.5 * m / double(nbr[i].size());
            }
            R = S;
        }
        // fairness: the net's Laplacian evened out (a bi-Laplacian step), so panels do not pillow between their neighbours
        // and the cage does not shrink as a plain Laplacian pull would (an even bend keeps its shape)
        std::vector<ON_3dVector> F(n, ON_3dVector::ZeroVector);
        if (p.fair > 0) {
            const std::vector<ON_3dVector> L = laplace(cp);
            for (size_t i = 0; i < n; ++i) {
                if (nbr[i].empty()) continue;
                ON_3dVector m(0, 0, 0);
                for (int j : nbr[i]) m += L[size_t(j)];
                F[i] = -(m / double(nbr[i].size()) - L[i]);
            }
        }
        for (size_t i = 0; i < n; ++i) {
            if (held[i]) continue;
            ON_3dVector step = 0.8 * R[i] + std::clamp(p.fair, 0.0, 1.0) * 0.5 * F[i];
            if (onPlane[i]) step = step - (step * pl.normal) * pl.normal;
            cp[i] = cp[i] + step;
        }
        symmetrize();
        auto next = subdWithControlPoints(s0, cp);
        if (!next) break;
        cur = std::move(next);
        r.rounds = round + 1;
        if (mean > last * 0.999) {
            if (++stall >= 3) break;
        } else {
            stall = 0;
        }
        last = std::min(last, mean);
    }
    distances(samplesOf(*cur), r.meanAfter, r.p95After);
    r.subd = std::move(cur);
    return r;
}

}  // namespace dn
