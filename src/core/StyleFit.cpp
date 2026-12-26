// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61A: check style_fit (StyleFit.h): a style's recognition criteria measured on a shape.
#include "core/StyleFit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <numeric>
#include <set>

#include "core/BoundingBox.h"
#include "core/Document.h"
#include "core/Features.h"
#include "core/FormMovesHard.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/ModelCheck.h"
#include "core/ObjectInfo.h"
#include "core/PointsFromObjects.h"

namespace dn::form {

namespace {

std::string num(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.3g", std::fabs(v) < 1e-12 ? 0.0 : v);
    return buf;
}

struct EdgeRow {
    int index = 0;
    double length = 0;
    bool sharp = false, concave = false, seam = false;
    int v[2] = {-1, -1};
    std::vector<ON_3dPoint> points;
};

}  // namespace

struct FitShape::Data {
    std::vector<EdgeRow> edges;
    double edgeLength = 0, sharpLength = 0;
    FeatureSet features;
    std::vector<double> filletRadii;   // each fillet feature's radius (a variable one: its smallest)
    std::vector<double> tierRadii;     // 61B: the same without the lips of split lines and recesses (fillet_tiers)
    int chamfers = 0, pockets = 0;
    double area = 0, planarArea = 0, filletArea = 0;
    int genus = 0;
    int seamLines = 0;
    double volume = 0;
};

FitShape::FitShape(const ON_Geometry& g, double tol) : m_g(g), m_tol(tol > 0 ? tol : 0.001), m_box(tightBoxIn({&g}, ON_Plane::World_xy)) {}
FitShape::~FitShape() = default;

const ON_Brep* FitShape::brep() const
{
    if (const ON_Brep* b = ON_Brep::Cast(&m_g)) return b;
    if (const ON_Extrusion* x = ON_Extrusion::Cast(&m_g)) {
        if (!m_ownBrep) m_ownBrep.reset(x->BrepForm());
        return m_ownBrep.get();
    }
    return nullptr;
}

double FitShape::side(int i) const
{
    if (!m_box.IsValid()) return 0;
    double s[3] = {m_box.Diagonal().x, m_box.Diagonal().y, m_box.Diagonal().z};
    std::sort(s, s + 3, [](double a, double b) { return a > b; });
    return s[std::clamp(i, 0, 2)];
}

namespace {

ON_3dVector outward(const ON_Brep& b, int fi, double u, double v)
{
    ON_3dVector n = b.m_F[fi].NormalAt(u, v);
    if (b.m_F[fi].m_bRev) n = -n;
    return n;
}

// Sharp and concave: from the two faces at the edge's middle. Concave when the first face's inside (left of its trim in
// the face's parameters) lies on the outer side of the second face.
void classify(const ON_Brep& b, EdgeRow& r)
{
    const ON_BrepEdge& e = b.m_E[r.index];
    if (e.m_ti.Count() != 2) return;
    const ON_BrepTrim& t0 = b.m_T[e.m_ti[0]];
    const ON_BrepTrim& t1 = b.m_T[e.m_ti[1]];
    if (t0.FaceIndexOf() == t1.FaceIndexOf()) {
        r.seam = true;  // a closed face's seam: tangent by itself
        return;
    }
    double worst = 0;
    int concaveVotes = 0, votes = 0;
    for (double s : {0.25, 0.5, 0.75}) {
        const double p0 = t0.Domain().ParameterAt(s), p1 = t1.Domain().ParameterAt(t0.m_bRev3d == t1.m_bRev3d ? s : 1 - s);
        ON_3dPoint uv0, uv1;
        ON_3dVector d0;
        if (!t0.Ev1Der(p0, uv0, d0)) continue;
        uv1 = t1.PointAt(p1);
        const ON_Surface* srf = t0.SurfaceOf();
        if (!srf) continue;
        ON_3dPoint P;
        ON_3dVector Su, Sv;
        if (!srf->Ev1Der(uv0.x, uv0.y, P, Su, Sv)) continue;
        const ON_3dVector t3 = d0.x * Su + d0.y * Sv;
        ON_3dVector nsurf = ON_CrossProduct(Su, Sv);
        ON_3dVector inside = ON_CrossProduct(nsurf, t3);  // left of the trim on the surface: into face 0
        ON_3dVector n0 = outward(b, t0.FaceIndexOf(), uv0.x, uv0.y), n1 = outward(b, t1.FaceIndexOf(), uv1.x, uv1.y);
        if (!n0.Unitize() || !n1.Unitize() || !inside.Unitize()) continue;
        worst = std::max(worst, std::acos(std::clamp(n0 * n1, -1.0, 1.0)) * 180 / ON_PI);
        ++votes;
        if (inside * n1 > 1e-6) ++concaveVotes;
    }
    r.sharp = worst > 8;
    r.concave = r.sharp && votes > 0 && 2 * concaveVotes > votes;
}

int components(const ON_Brep& b)
{
    std::vector<int> parent(size_t(b.m_F.Count()));
    std::iota(parent.begin(), parent.end(), 0);
    std::function<int(int)> root = [&](int x) { return parent[size_t(x)] == x ? x : parent[size_t(x)] = root(parent[size_t(x)]); };
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        for (int k = 1; k < e.m_ti.Count(); ++k) {
            const int a = root(b.m_T[e.m_ti[0]].FaceIndexOf()), c = root(b.m_T[e.m_ti[k]].FaceIndexOf());
            if (a >= 0 && c >= 0) parent[size_t(a)] = c;
        }
    }
    int n = 0;
    for (int f = 0; f < b.m_F.Count(); ++f) n += root(f) == f;
    return n;
}

// Card 61B: the winding number of a closed mesh about p (the sum of its triangles' solid angles over 4 pi): about 1
// inside, 0 outside.
double windingOf(const ON_Mesh& m, const ON_3dPoint& p)
{
    const bool dbl = m.HasDoublePrecisionVertices();
    auto V = [&](int i) { return (dbl ? m.m_dV[i] : ON_3dPoint(m.m_V[i])) - p; };
    double sum = 0;
    auto tri = [&](int ia, int ib, int ic) {
        const ON_3dVector a = V(ia), b = V(ib), c = V(ic);
        const double la = a.Length(), lb = b.Length(), lc = c.Length();
        const double num = a * ON_CrossProduct(b, c);
        const double den = la * lb * lc + (a * b) * lc + (b * c) * la + (c * a) * lb;
        sum += 2 * std::atan2(num, den);
    };
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        tri(F.vi[0], F.vi[1], F.vi[2]);
        if (F.vi[3] != F.vi[2]) tri(F.vi[0], F.vi[2], F.vi[3]);
    }
    return sum / (4 * ON_PI);
}

// Card 61B: a fillet face's radius: a cylinder's, a torus's tube, a sphere's; otherwise from how fast its normal turns
// across its middle (the tighter way).
double faceRadius(const ON_BrepFace& f, double tol)
{
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return 0;
    const double t = std::max(tol, 1e-6);
    ON_Cylinder cyl;
    if (s->IsCylinder(&cyl, t)) return cyl.circle.Radius();
    ON_Torus tor;
    if (s->IsTorus(&tor, t)) return tor.minor_radius;
    ON_Sphere sph;
    if (s->IsSphere(&sph, t)) return sph.radius;
    const ON_Interval du = f.Domain(0), dv = f.Domain(1);
    const double u = du.Mid(), v = dv.Mid(), hu = 1e-3 * du.Length(), hv = 1e-3 * dv.Length();
    double k = 0;
    for (int dir = 0; dir < 2; ++dir) {
        const double u1 = dir == 0 ? u + hu : u, v1 = dir == 1 ? v + hv : v;
        const ON_3dPoint p0 = f.PointAt(u, v), p1 = f.PointAt(u1, v1);
        ON_3dVector n0 = f.NormalAt(u, v), n1 = f.NormalAt(u1, v1);
        const double dp = p0.DistanceTo(p1);
        if (!n0.Unitize() || !n1.Unitize() || !(dp > 1e-12)) continue;
        k = std::max(k, (n1 - n0).Length() / dp);
    }
    return k > 1e-12 ? 1 / k : 0;
}

// A run of inside corners (or an inside fillet's sides) along the surface: its length, points, and the faces it
// touches (for telling a split line's lips from the shape's own fillets).
struct SeamChain {
    double length = 0;
    std::vector<ON_3dPoint> pts;
    std::vector<int> faces;
    bool fillet = false;  // an inside fillet's sides (not a sharp corner)
};

// Split lines: pairs of concave chains running side by side a little apart and evenly so (a groove's two floor
// corners, or the two inside fillets of a groove with a rounded floor), with air between them (the middle between a
// rib's two foot corners is inside the shape: that is a rib, not a split line); and inside fillets that turn a half
// round (a groove's round floor) on their own. `detailFaces` gets the faces of the lines counted.
int seamLinesOf(const ON_Brep& b, const std::vector<EdgeRow>& edges, const FeatureSet& features, double minDim, std::set<int>* detailFaces)
{
    std::vector<const EdgeRow*> cc;
    for (const EdgeRow& e : edges)
        if (e.concave) cc.push_back(&e);
    int lines = 0;
    std::vector<SeamChain> extra;  // inside fillets a quarter round: chains like the sharp ones
    // Inside fillets small against the shape, grouped where they touch (a floor rounded with half the groove's width is
    // two quarter rounds meeting at the bottom: one U).
    std::vector<const Feature*> inside;
    for (const Feature& f : features.features) {
        if (f.type != "fillet") continue;
        const Info* cv = f.info.get("convex");
        if (!cv || cv->flag) continue;
        double r = 0;
        if (const Info* x = f.info.get("radius")) r = x->number;
        else if (const Info* x2 = f.info.get("radius_max")) r = x2->number;
        if (!(r > 0) || r > 0.3 * minDim) continue;
        inside.push_back(&f);
    }
    std::vector<int> group(inside.size());
    std::iota(group.begin(), group.end(), 0);
    std::function<int(int)> top = [&](int x) { return group[size_t(x)] == x ? x : group[size_t(x)] = top(group[size_t(x)]); };
    for (size_t i = 0; i < inside.size(); ++i)
        for (size_t j = i + 1; j < inside.size(); ++j) {
            bool touch = false;
            for (int fi : inside[i]->faces)
                for (int li = 0; li < b.m_F[fi].m_li.Count() && !touch; ++li) {
                    const ON_BrepLoop& loop = b.m_L[b.m_F[fi].m_li[li]];
                    for (int k = 0; k < loop.m_ti.Count() && !touch; ++k) {
                        const ON_BrepEdge* e = b.m_T[loop.m_ti[k]].Edge();
                        for (int t = 0; e && t < e->m_ti.Count() && !touch; ++t)
                            touch = std::find(inside[j]->faces.begin(), inside[j]->faces.end(), b.m_T[e->m_ti[t]].FaceIndexOf()) != inside[j]->faces.end();
                    }
                }
            if (touch) group[size_t(top(int(i)))] = top(int(j));
        }
    std::map<int, std::vector<const Feature*>> groups;
    for (size_t i = 0; i < inside.size(); ++i) groups[top(int(i))].push_back(inside[i]);
    for (const auto& [g, members] : groups) {
        // How far round it turns: the widest angle between its normals at the middles of its faces' sides.
        double turn = 0;
        std::vector<ON_3dVector> normals;
        for (const Feature* f : members)
            for (int fi : f->faces) {
                const ON_BrepFace& face = b.m_F[fi];
                const ON_Interval du = face.Domain(0), dv = face.Domain(1);
                const ON_2dPoint at[4] = {ON_2dPoint(du[0], dv.Mid()), ON_2dPoint(du[1], dv.Mid()), ON_2dPoint(du.Mid(), dv[0]), ON_2dPoint(du.Mid(), dv[1])};
                for (int k = 0; k < 4; ++k) {
                    ON_3dVector n = face.NormalAt(at[k].x, at[k].y);
                    if (n.Unitize()) normals.push_back(n);
                }
            }
        for (size_t x = 0; x < normals.size(); ++x)
            for (size_t y = x + 1; y < normals.size(); ++y) turn = std::max(turn, std::acos(std::clamp(normals[x] * normals[y], -1.0, 1.0)) * 180 / ON_PI);
        SeamChain c;
        std::vector<int> edgesOfGroup, facesOfGroup;
        for (const Feature* f : members) {
            edgesOfGroup.insert(edgesOfGroup.end(), f->edges.begin(), f->edges.end());
            facesOfGroup.insert(facesOfGroup.end(), f->faces.begin(), f->faces.end());
        }
        for (int ei : edgesOfGroup) {
            const ON_BrepEdge& e = b.m_E[ei];
            for (int k = 0; k <= 8; ++k) c.pts.push_back(e.PointAt(e.Domain().ParameterAt(k / 8.0)));
            for (int k = 0; k < 32; ++k) c.length += 0.5 * e.PointAt(e.Domain().ParameterAt(k / 32.0)).DistanceTo(e.PointAt(e.Domain().ParameterAt((k + 1) / 32.0)));
            for (int t = 0; t < e.m_ti.Count(); ++t) c.faces.push_back(b.m_T[e.m_ti[t]].FaceIndexOf());
        }
        c.faces.insert(c.faces.end(), facesOfGroup.begin(), facesOfGroup.end());
        if (c.length < 0.2 * minDim * double(members.size())) continue;
        // A U: inside fillets side by side along a long shared edge (a ring of pieces end to end shares only short cuts),
        // turning a half round between them.
        double sharedLen = 0;
        for (int ei = 0; ei < b.m_E.Count(); ++ei) {
            const ON_BrepEdge& e = b.m_E[ei];
            if (e.m_ti.Count() != 2) continue;
            const int f0 = b.m_T[e.m_ti[0]].FaceIndexOf(), f1 = b.m_T[e.m_ti[1]].FaceIndexOf();
            const bool in0 = std::find(facesOfGroup.begin(), facesOfGroup.end(), f0) != facesOfGroup.end();
            const bool in1 = std::find(facesOfGroup.begin(), facesOfGroup.end(), f1) != facesOfGroup.end();
            if (in0 && in1 && f0 != f1) sharedLen += e.PointAtStart().DistanceTo(e.PointAtEnd());
        }
        if (turn > 150 && sharedLen >= 0.3 * c.length) {
            ++lines;  // a round floor: the groove on its own
            if (detailFaces) detailFaces->insert(c.faces.begin(), c.faces.end());
        } else {
            c.fillet = true;
            extra.push_back(std::move(c));
        }
    }
    if (cc.empty() && extra.empty()) return lines;
    // Chains: concave edges sharing a vertex.
    std::map<int, int> parent;
    std::function<int(int)> root = [&](int x) {
        auto it = parent.find(x);
        if (it == parent.end()) return parent[x] = x;
        return it->second == x ? x : it->second = root(it->second);
    };
    for (const EdgeRow* e : cc)
        if (e->v[0] >= 0 && e->v[1] >= 0) parent[root(e->v[0])] = root(e->v[1]);
    std::map<int, std::vector<const EdgeRow*>> chains;
    for (const EdgeRow* e : cc) chains[e->v[0] >= 0 ? root(e->v[0]) : -1 - e->index].push_back(e);
    using Chain = SeamChain;
    std::vector<Chain> cs;
    for (const auto& [k, list] : chains) {
        Chain c;
        for (const EdgeRow* e : list) {
            c.length += e->length, c.pts.insert(c.pts.end(), e->points.begin(), e->points.end());
            const ON_BrepEdge& be = b.m_E[e->index];
            for (int t = 0; t < be.m_ti.Count(); ++t) c.faces.push_back(b.m_T[be.m_ti[t]].FaceIndexOf());
        }
        if (c.length > 0.2 * minDim) cs.push_back(std::move(c));
    }
    for (Chain& c : extra) cs.push_back(std::move(c));
    // Where two chains run side by side: from each point of the shorter to its nearest in the other, the points within
    // a little of the closest distance (a groove's two sides all along; two raised plates' feet only along the gap
    // between them; two round bosses side by side only a short arc). The share of the shorter chain that runs so, the
    // median distance there, and the middle between the two at that median.
    struct Beside {
        double share = 0, length = 0, dist = 1e300;
        ON_3dPoint middle = ON_3dPoint::UnsetPoint;
    };
    auto beside = [minDim](const Chain& a0, const Chain& b0) {
        const Chain& a = a0.length <= b0.length ? a0 : b0;
        const Chain& b = a0.length <= b0.length ? b0 : a0;
        std::vector<std::pair<double, ON_3dPoint>> d;
        double least = 1e300;
        for (const ON_3dPoint& p : a.pts) {
            double best = 1e300;
            ON_3dPoint at = p;
            for (const ON_3dPoint& q : b.pts)
                if (const double x = p.DistanceTo(q); x < best) best = x, at = q;
            d.push_back({best, 0.5 * (p + at)});
            least = std::min(least, best);
        }
        Beside out;
        if (d.empty()) return out;
        const double within = std::max(1.35 * least, least + 0.02 * minDim);
        std::vector<std::pair<double, ON_3dPoint>> close;
        for (const auto& x : d)
            if (x.first <= within) close.push_back(x);
        std::sort(close.begin(), close.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        out.share = double(close.size()) / double(d.size());
        out.length = out.share * a.length;
        out.dist = close[close.size() / 2].first;
        out.middle = close[close.size() / 2].second;
        return out;
    };
    std::unique_ptr<ON_Mesh> mesh;
    auto strictlyInside = [&](const ON_3dPoint& m, double reach) {
        if (!b.IsSolid() || !m.IsValid()) return false;
        if (!mesh) {
            MeshSettings ms;
            ms.maxAngle = 30;  // coarse: it only tells inside from outside
            ms.maxDeviation = 0.006 * b.BoundingBox().Diagonal().Length();
            mesh = std::make_unique<ON_Mesh>(closedMesh(b, ms));
        }
        for (int k = 0; k < 6; ++k) {
            ON_3dVector d = ON_3dVector::ZeroVector;
            d[k / 2] = k % 2 ? -reach : reach;
            if (std::fabs(windingOf(*mesh, m + d)) < 0.5) return false;
        }
        return true;
    };
    // Each pair of chains running side by side for a good length (a fifth of the shortest side, or most of the shorter
    // chain), closer than a quarter of the shortest side, with air between them: one split line. A chain may pair with
    // two (the middle plate of three has a gap on each side).
    std::set<std::pair<size_t, size_t>> pairs;
    for (size_t i = 0; i < cs.size(); ++i)
        for (size_t j = i + 1; j < cs.size(); ++j) {
            const Beside s = beside(cs[i], cs[j]);
            if (!(s.dist < 0.25 * minDim)) continue;
            if (s.length < 0.2 * minDim && s.share < 0.6) continue;
            // Two inside fillets meeting all along (a floor rounded with half the width: a U): a split line as it is.
            const bool u = cs[i].fillet && cs[j].fillet && s.dist < 1e-3 * minDim && s.share >= 0.4;
            if (!u && !(s.dist > 1e-3 * minDim)) continue;  // touching chains: one corner, not two sides
            if (!u && strictlyInside(s.middle, 0.3 * s.dist)) continue;  // a rib's foot, or the bridge between two panels
            pairs.insert({i, j});
            ++lines;
            if (detailFaces) {
                detailFaces->insert(cs[i].faces.begin(), cs[i].faces.end());
                detailFaces->insert(cs[j].faces.begin(), cs[j].faces.end());
            }
        }
    return lines;
}

// The planes (through `mid`, square to x, y, z) a polysurface is certainly not mirror-symmetric about: some 240 points of
// a coarse mesh of it mirrored, one of them farther from that mesh than `far` (well past the check's tolerance and the
// mesh's own deviation). The symmetry check itself (ModelCheck) measures every mirrored point to a fine mesh through a
// grid, which is quick where the mirror lands on the shape and very slow where it lands far off it: on an S-bent lofted
// body the three planes took 80 s, a blob-like one 5 s, each time style_fit was read. A plane this leaves in doubt is
// still decided by the check.
std::array<bool, 3> certainlyNotMirrored(const ON_Brep& b, const ON_3dPoint& mid, double tol)
{
    std::array<bool, 3> no = {false, false, false};
    MeshSettings ms;
    ms.maxDeviation = std::max(1e-4, 0.002 * b.BoundingBox().Diagonal().Length());
    ms.maxAngle = 20;
    const ON_Mesh m = closedMesh(b, ms);
    struct T {
        ON_3dPoint a, b, c;
        ON_BoundingBox box;
    };
    std::vector<T> tris;
    auto add = [&](int i, int j, int k) {
        T t{ON_3dPoint(m.m_V[i]), ON_3dPoint(m.m_V[j]), ON_3dPoint(m.m_V[k]), ON_BoundingBox()};
        t.box.Set(t.a, false), t.box.Set(t.b, true), t.box.Set(t.c, true);
        tris.push_back(t);
    };
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        add(f.vi[0], f.vi[1], f.vi[2]);
        if (f.vi[2] != f.vi[3]) add(f.vi[0], f.vi[2], f.vi[3]);
    }
    if (tris.empty() || m.m_V.Count() < 3) return no;
    const double far = 2 * tol + 4 * ms.maxDeviation;
    const int stride = std::max(1, m.m_V.Count() / 240);
    for (int axis = 0; axis < 3; ++axis) {
        for (int i = 0; i < m.m_V.Count() && !no[size_t(axis)]; i += stride) {
            ON_3dPoint q(m.m_V[i]);
            q[axis] = 2 * mid[axis] - q[axis];
            bool near = false;
            for (const T& t : tris) {
                if (t.box.MinimumDistanceTo(q) > far) continue;
                if (closestOnTriangle(q, t.a, t.b, t.c).DistanceTo(q) <= far) {
                    near = true;
                    break;
                }
            }
            if (!near) no[size_t(axis)] = true;
        }
    }
    return no;
}

int symmetryPlanes(const ON_Geometry& g, double maxDim)
{
    Document doc;
    const ObjectId id = doc.add(g);
    if (!id) return 0;
    std::array<bool, 3> no = {false, false, false};
    if (const Object* o = doc.find(id))
        if (const ON_Brep* b = ON_Brep::Cast(o->geometry.get())) no = certainlyNotMirrored(*b, objectBox(doc, *o).Center(), 0.005 * maxDim);
    int n = 0, at = 0;
    for (const char* axis : {"x", "y", "z"}) {
        if (no[size_t(at++)]) continue;
        CheckRequest req;
        req.ids = {id};
        req.checks = {"symmetry"};
        req.symmetry = SymmetryPlane{axis, std::nullopt, std::nullopt};
        req.tol = 0.005 * maxDim;
        const Info r = runChecks(doc, req);
        const Info* rows = r.get("results");
        if (!rows) continue;
        for (const Info& row : rows->list)
            if (const Info* p = row.get("pass"); p && p->flag) ++n;
    }
    return n;
}

std::mutex g_measuresMutex;
std::vector<MeasureKind>& measures()
{
    static std::vector<MeasureKind> m = [] {
        std::vector<MeasureKind> v;
        auto add = [&](const char* name, const char* what, const char* unit, MeasureFn fn) { v.push_back({name, what, unit, std::move(fn)}); };
        auto needBrep = [](const FitShape& s, std::string& why) {
            if (s.brep()) return true;
            why = "the shape is not a polysurface";
            return false;
        };
        add("elongation", "the longest side of the box over the shortest", "ratio", [](const FitShape& s, double& v, std::string& why) {
            if (!(s.side(2) > 0)) return why = "the shape is flat or empty", false;
            v = s.side(0) / s.side(2);
            return true;
        });
        add("flatness", "the middle side of the box over the shortest", "ratio", [](const FitShape& s, double& v, std::string& why) {
            if (!(s.side(2) > 0)) return why = "the shape is flat or empty", false;
            v = s.side(1) / s.side(2);
            return true;
        });
        add("fillet_tiers", "how many sizes of fillet (radii more than 20 % apart count as two; the lips of split lines and recesses are not a tier)", "count", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            std::vector<double> r = s.data().tierRadii;
            std::sort(r.begin(), r.end());
            int tiers = 0;
            double last = -1;
            for (double x : r)
                if (last < 0 || x > 1.2 * last) ++tiers, last = x;
            v = tiers;
            return true;
        });
        add("min_radius", "the smallest fillet radius, a share of the shortest side (0: no fillets)", "share", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            const auto& r = s.data().filletRadii;
            v = r.empty() ? 0 : *std::min_element(r.begin(), r.end()) / std::max(s.side(2), 1e-12);
            return true;
        });
        add("max_radius", "the largest fillet radius, a share of the shortest side (0: no fillets)", "share", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            const auto& r = s.data().filletRadii;
            v = r.empty() ? 0 : *std::max_element(r.begin(), r.end()) / std::max(s.side(2), 1e-12);
            return true;
        });
        add("fillet_share", "the share of the surface that is fillets", "share", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            v = s.data().area > 0 ? s.data().filletArea / s.data().area : 0;
            return true;
        });
        add("hard_edge_share", "the share of the edges' length that is sharp (faces meeting at more than 8 degrees), over at least four lengths of the shape; the edges of split lines and recessed panels are their detail and not counted (the rim of a scooped hollow or of an opening is)", "share",
            [needBrep](const FitShape& s, double& v, std::string& why) {
                if (!needBrep(s, why)) return false;
                // Card 61F: over at least four lengths of the shape, so a body with almost no edges (one smooth lofted skin
                // with two small end caps, a pipe) is not read as all hard because its only edges are the caps' rims.
                const double all = std::max(s.data().edgeLength, 4 * s.side(0));
                v = all > 0 ? s.data().sharpLength / all : 0;
                return true;
            });
        add("seam_lines", "split lines: grooves read as pairs of inside corners running side by side", "count", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            v = s.data().seamLines;
            return true;
        });
        add("symmetry_planes", "how many of the three planes through the box's middle (square to x, y, z) the shape is mirror-symmetric about (within 0.5 % of its size)",
            "count", [](const FitShape& s, double& v, std::string&) {
                v = symmetryPlanes(s.geometry(), s.side(0));
                return true;
            });
        add("through_holes", "holes right through (the genus: a ring is 1)", "count", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            v = s.data().genus;
            return true;
        });
        add("planar_share", "the share of the surface that is flat", "share", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            v = s.data().area > 0 ? s.data().planarArea / s.data().area : 0;
            return true;
        });
        add("fill", "the volume over its box's volume (1: a box; a sphere 0.52)", "share", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            const double box = s.side(0) * s.side(1) * s.side(2);
            if (!(box > 0) || !s.brep()->IsSolid()) return why = "the shape is not a closed solid", false;
            v = s.data().volume / box;
            return true;
        });
        add("face_count", "faces of the polysurface", "count", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            v = s.brep()->m_F.Count();
            return true;
        });
        add("chamfers", "chamfers (list_features)", "count", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            v = s.data().chamfers;
            return true;
        });
        add("recesses", "pockets and recessed panels (list_features)", "count", [needBrep](const FitShape& s, double& v, std::string& why) {
            if (!needBrep(s, why)) return false;
            v = s.data().pockets;
            return true;
        });
        addHardMeasures(v);  // card 61B: bosses, bands, dips, end_taper, feature_lines, detail_zone (FormMovesHard.cpp)
        addSculptMeasures(v);  // card 61C
        return v;
    }();
    return m;
}

}  // namespace

const FitShape::Data& FitShape::data() const
{
    if (m_data) return *m_data;
    m_data = std::make_unique<Data>();
    Data& d = *m_data;
    const ON_Brep* b = brep();
    if (!b) return d;
    for (int ei = 0; ei < b->m_E.Count(); ++ei) {
        EdgeRow r;
        r.index = ei;
        const ON_BrepEdge& e = b->m_E[ei];
        for (int k = 0; k < 32; ++k) r.length += e.PointAt(e.Domain().ParameterAt(k / 32.0)).DistanceTo(e.PointAt(e.Domain().ParameterAt((k + 1) / 32.0)));
        r.v[0] = e.m_vi[0], r.v[1] = e.m_vi[1];
        for (int k = 0; k <= 8; ++k) r.points.push_back(e.PointAt(e.Domain().ParameterAt(k / 8.0)));
        classify(*b, r);
        if (!r.seam) {
            d.edgeLength += r.length;
            if (r.sharp) d.sharpLength += r.length;
        }
        d.edges.push_back(std::move(r));
    }
    d.features = recognizeFeatures(*b, m_tol);
    for (const Feature& f : d.features.features) {
        if (f.type == "fillet") {
            if (const Info* r = f.info.get("radius")) d.filletRadii.push_back(r->number);
            else if (const Info* rm = f.info.get("radius_min")) d.filletRadii.push_back(rm->number);
            else if (const Info* rs = f.info.get("radius_start")) d.filletRadii.push_back(rs->number);
        }
        if (f.type == "chamfer") ++d.chamfers;
        if (f.type == "pocket") ++d.pockets;
    }
    for (int fi = 0; fi < b->m_F.Count(); ++fi) {
        std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, false));
        const double a = one ? brepAreaQuick(*one) : 0;
        d.area += a;
        if (b->m_F[fi].IsPlanar(nullptr, std::max(m_tol, 1e-6))) d.planarArea += a;
        if (size_t(fi) < d.features.filletFace.size() && d.features.filletFace[size_t(fi)]) d.filletArea += a;
    }
    if (b->IsSolid()) d.volume = brepVolume(*b).value;
    // Genus from Euler's formula for a polysurface with inner loops: V - E + F - (L - F) = 2 (S - G).
    const int V = b->m_V.Count(), E = b->m_E.Count(), F = b->m_F.Count(), L = b->m_L.Count(), S = components(*b);
    const int chi = V - E + 2 * F - L;
    d.genus = b->IsSolid() ? std::max(0, S - chi / 2) : 0;
    std::set<int> detail;
    d.seamLines = seamLinesOf(*b, d.edges, d.features, side(2), &detail);
    // 61B: a fillet along a split line's or a recess's wall is its lip, not a tier of the shape's rounding.
    for (const Feature& f : d.features.features)
        if (f.type == "pocket" || f.type == "slot" || f.type == "cutout") detail.insert(f.faces.begin(), f.faces.end());
    // Which faces an edge joins.
    auto facesOf = [&](int ei, int& f0, int& f1) {
        const ON_BrepEdge& e = b->m_E[ei];
        f0 = e.m_ti.Count() > 0 ? b->m_T[e.m_ti[0]].FaceIndexOf() : -1;
        f1 = e.m_ti.Count() > 1 ? b->m_T[e.m_ti[1]].FaceIndexOf() : -1;
    };
    // Face by face (the features group a split line's lips with the corner fillets they touch, under the smallest
    // radius): each fillet face's own radius and area. A face of a split line or a recess (a floor piece), or one
    // running along their walls for much of its outline (a lip), is left out; a corner fillet only crossed by a split
    // line shares a short cut with it. Radii more than 20 % apart are tiers; a tier must hold 4 % of the fillets' area
    // (the small blends where fillets of two sizes meet are not one).
    std::vector<std::pair<double, double>> radii;  // radius, area
    double filletArea = 0;
    for (int fi = 0; fi < b->m_F.Count(); ++fi) {
        if (size_t(fi) >= d.features.filletFace.size() || !d.features.filletFace[size_t(fi)] || detail.count(fi)) continue;
        double shared = 0, outline = 0;
        for (int li = 0; li < b->m_F[fi].m_li.Count(); ++li) {
            const ON_BrepLoop& loop = b->m_L[b->m_F[fi].m_li[li]];
            for (int k = 0; k < loop.m_ti.Count(); ++k) {
                const int ei = b->m_T[loop.m_ti[k]].m_ei;
                if (ei < 0 || size_t(ei) >= d.edges.size()) continue;
                int f0 = -1, f1 = -1;
                facesOf(ei, f0, f1);
                const int other = f0 == fi ? f1 : f0;
                outline += d.edges[size_t(ei)].length;
                if (other >= 0 && other != fi && detail.count(other)) shared += d.edges[size_t(ei)].length;
            }
        }
        if (outline > 0 && shared >= 0.35 * outline) continue;
        const double r = faceRadius(b->m_F[fi], m_tol);
        if (!(r > 0)) continue;
        std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, false));
        const double a = one ? brepAreaQuick(*one) : 0;
        radii.push_back({r, a});
        filletArea += a;
    }
    std::sort(radii.begin(), radii.end());
    for (size_t i = 0; i < radii.size();) {
        size_t j = i;
        double area = 0;
        while (j < radii.size() && radii[j].first <= 1.2 * radii[i].first) area += radii[j].second, ++j;
        if (area >= 0.04 * filletArea) d.tierRadii.push_back(radii[i].first);
        i = j;
    }
    // 61B: hard_edge_share reads the shape's own edges: a split line's and a recess's edges are its detail, not its edges.
    // A hollow scooped out of the skin, or an opening run into one (a pocket or cutout with no flat face: a bowl, a round
    // hole a bowl cuts into), is the shape's own form and no panel: its rim is an edge of the shape. Left out, the sharp
    // rims of a bowl and of the hole beside it passed "nearly no hard edges" (0.04) while the step rounding them had failed.
    std::set<int> sculpted;
    for (const Feature& f : d.features.features) {
        if (f.type != "pocket" && f.type != "cutout") continue;
        bool flat = false;
        for (int fi : f.faces) flat = flat || (fi >= 0 && fi < b->m_F.Count() && b->m_F[fi].IsPlanar(nullptr, std::max(m_tol, 1e-6)));
        if (!flat) sculpted.insert(f.faces.begin(), f.faces.end());
    }
    auto isDetail = [&](int fi) { return detail.count(fi) && !sculpted.count(fi); };
    if (!detail.empty()) {
        d.edgeLength = d.sharpLength = 0;
        for (const EdgeRow& er : d.edges) {
            if (er.seam) continue;
            int f0 = -1, f1 = -1;
            facesOf(er.index, f0, f1);
            if (isDetail(f0) || isDetail(f1)) continue;
            d.edgeLength += er.length;
            if (er.sharp) d.sharpLength += er.length;
        }
    }
    return d;
}

void registerMeasure(MeasureKind kind)
{
    std::lock_guard<std::mutex> lk(g_measuresMutex);
    for (MeasureKind& k : measures())
        if (k.name == kind.name) {
            k = std::move(kind);
            return;
        }
    measures().push_back(std::move(kind));
}

const MeasureKind* measureKind(const std::string& name)
{
    std::lock_guard<std::mutex> lk(g_measuresMutex);
    for (const MeasureKind& k : measures())
        if (k.name == name) return &k;
    return nullptr;
}

std::vector<const MeasureKind*> measureKinds()
{
    std::lock_guard<std::mutex> lk(g_measuresMutex);
    std::vector<const MeasureKind*> out;
    for (const MeasureKind& k : measures()) out.push_back(&k);
    return out;
}

std::string criteriaText()
{
    std::string s = "What a recognition criterion may measure ({\"measure\": NAME, \"min\": .., \"max\": .., \"what\": \"the trait in words\"}):\n";
    for (const MeasureKind* k : measureKinds()) s += "- " + k->name + " (" + k->unit + "): " + k->what + "\n";
    return s;
}

std::string FitResult::text() const
{
    if (!error.empty()) return "style_fit " + style + ": " + error + "\n";
    std::string s = "style_fit " + style + ": " + std::to_string(passed) + " of " + std::to_string(total()) + " pass\n";
    for (const CriterionResult& r : rows) {
        s += std::string("  ") + (r.pass ? "pass " : r.measured ? "FAIL " : "n/a  ") + r.measure;
        if (r.measured) s += " " + num(r.value);
        std::string want;
        if (r.hasMin) want = "at least " + num(r.min);
        if (r.hasMax) want += (want.empty() ? "" : ", ") + std::string("at most ") + num(r.max);
        if (!want.empty()) s += " (" + want + ")";
        if (!r.what.empty()) s += " - " + r.what;
        if (!r.pass && !r.miss.empty()) s += "; " + r.miss;
        s += "\n";
    }
    if (!note.empty()) s += "  (" + note + ")\n";
    return s;
}

Json FitResult::json() const
{
    Json j = Json::object();
    j.set("style", Json::string(style));
    j.set("passed", Json::number(passed));
    j.set("of", Json::number(total()));
    if (!error.empty()) j.set("error", Json::string(error));
    if (!note.empty()) j.set("note", Json::string(note));
    Json rowsJ = Json::array();
    for (const CriterionResult& r : rows) {
        Json x = Json::object();
        x.set("measure", Json::string(r.measure));
        x.set("pass", Json::boolean(r.pass));
        if (r.measured) x.set("value", Json::number(r.value));
        if (r.hasMin) x.set("min", Json::number(r.min));
        if (r.hasMax) x.set("max", Json::number(r.max));
        if (!r.what.empty()) x.set("what", Json::string(r.what));
        if (!r.miss.empty()) x.set("miss", Json::string(r.miss));
        rowsJ.push(x);
    }
    j.set("criteria", rowsJ);
    return j;
}

int pieceCount(const ON_Geometry& g)
{
    if (const ON_Brep* b = ON_Brep::Cast(&g); b && b->m_F.Count() > 0) return components(*b);
    return 1;
}

FitResult styleFit(const ON_Geometry& g, const Json& style, double tol) { return styleFit(g, style, tol, {}); }

FitResult styleFit(const ON_Geometry& g, const Json& style, double tol, const std::function<void(const FitShape&)>& prepare)
{
    FitResult out;
    out.style = style.str("id", "own");
    const Json* rec = style.get("recognition");
    const Json* list = rec && rec->isObject() ? rec->get("criteria") : nullptr;
    if (!list || !list->isArray() || list->items.empty()) {
        out.error = "the style lists no recognition criteria (recognition.criteria)";
        return out;
    }
    const FitShape shape(g, tol);
    if (prepare) prepare(shape);
    for (const Json& c : list->items) {
        CriterionResult r;
        r.measure = c.str("measure");
        r.what = c.str("what");
        r.hasMin = c.get("min") && c.get("min")->isNumber();
        r.hasMax = c.get("max") && c.get("max")->isNumber();
        r.min = c.num("min", 0), r.max = c.num("max", 0);
        const MeasureKind* k = measureKind(r.measure);
        std::string why;
        if (!k) {
            r.miss = "no measure \"" + r.measure + "\" (describe_style kind=form name=criteria lists them)";
        } else if (!k->fn(shape, r.value, why)) {
            r.miss = "not measured: " + why;
        } else {
            r.measured = true;
            r.pass = (!r.hasMin || r.value >= r.min - 1e-9) && (!r.hasMax || r.value <= r.max + 1e-9);
            if (!r.pass) {
                if (r.hasMin && r.value < r.min) r.miss = num(r.value) + ", needs at least " + num(r.min) + " (" + num(r.min - r.value) + " short)";
                else r.miss = num(r.value) + ", allows at most " + num(r.max) + " (" + num(r.value - r.max) + " over)";
            }
        }
        out.passed += r.pass;
        out.rows.push_back(std::move(r));
    }
    return out;
}

std::vector<std::pair<std::string, double>> measureAll(const ON_Geometry& g, double tol)
{
    std::vector<std::pair<std::string, double>> out;
    const FitShape shape(g, tol);
    for (const MeasureKind* k : measureKinds()) {
        double v = 0;
        std::string why;
        if (k->fn && k->fn(shape, v, why) && std::isfinite(v)) out.push_back({k->name, v});
    }
    return out;
}

}  // namespace dn::form
