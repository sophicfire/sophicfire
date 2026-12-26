// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65A: the architecture's style_fit measures (ArchFit.h). A building is read once into faces (planar ones by their
// loops, curved ones by a coarse mesh) and shells (the faces of one piece joined through their edges: a wall panel, a
// pane, a column); each measure is a few lines over those. Lengths are reported in metres.
#include "core/arch/ArchFit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <numeric>
#include <regex>
#include <set>

#include "core/arch/BelowGrade.h"  // card 74C8
#include "core/Document.h"
#include "core/Meshing.h"
#include "core/UrbanPlan.h"
#include "opennurbs.h"

namespace dn::arch::fit {

namespace {

using dn::form::FitShape;
using dn::form::MeasureKind;
using Tri = std::array<ON_3dPoint, 3>;

struct Seg {
    ON_2dPoint a, b;
};

double segDistance(const ON_2dPoint& p, const Seg& s)
{
    const ON_2dVector ab = s.b - s.a;
    const double l2 = ab * ab;
    const double t = l2 > 0 ? std::clamp(((p - s.a) * ab) / l2, 0.0, 1.0) : 0.0;
    return (s.a + t * ab).DistanceTo(p);
}

struct Face {
    int part = 0;   // index into Building::parts
    int shell = -1;
    bool planar = true;
    ON_3dVector n = ON_3dVector::ZeroVector;  // unit, to its front (outward on a closed piece)
    double area = 0;
    double d = 0;        // planar: n . p of a point on it
    double volume = 0;   // its share of its shell's volume (the divergence theorem)
    ON_BoundingBox box;
    std::vector<std::vector<ON_3dPoint>> loops;  // planar: the outer loop, then the holes
    std::vector<Tri> tris;                       // curved: its mesh
};

struct Shell {
    int part = 0;
    std::string name;  // the part's name
    std::vector<int> faces;
    ON_BoundingBox box;
    double area = 0, volume = 0, vertArea = 0;
    double length = 0, thick = 0, height = 0;  // in plan along its longest level direction, across it; up
    ON_2dVector dir = ON_2dVector(1, 0);
    bool closed = true;
    bool column = false, stick = false, band = false;
    std::vector<ON_3dPoint> points;
};

struct Arc {
    ON_3dPoint centre;
    double radius = 0;
};

// Card 74G: a window or door hole in a wall (a face's inner loop), its head square, arched or pointed.
struct Hole {
    ON_3dPoint centre;
    double width = 0;
    bool arched = false, pointed = false;
};

struct Analysis {
    const Building* b = nullptr;
    std::vector<Hole> holes;  // card 74G: the walls' holes, each once
    double m = 1;
    std::vector<std::unique_ptr<ON_Brep>> owned;
    std::vector<Face> faces;
    std::vector<Shell> shells;
    std::vector<Arc> arcs;  // circles and arcs on the walls' edges
    ON_BoundingBox massBox;
    double z0 = 0, z1 = 0;
    std::vector<Tri> massTris;
    double facadeArea = 0;
    std::map<long long, std::vector<Seg>> outlines;
    std::unique_ptr<PlanView> view;  // card 65C: made when a plan-view measure first asks

    bool is(const Shell& s, const char* part) const { return s.name == part; }
    // The mass's outline at height z, as plan segments (its box when there is no mass).
    const std::vector<Seg>& outline(double z)
    {
        const long long key = std::llround(z / (0.01 * m));
        auto it = outlines.find(key);
        if (it != outlines.end()) return it->second;
        std::vector<Seg> out;
        for (const Tri& t : massTris) {
            ON_3dPoint hit[3];
            int n = 0;
            for (int k = 0; k < 3 && n < 2; ++k) {
                const ON_3dPoint &p = t[size_t(k)], &q = t[size_t((k + 1) % 3)];
                if ((p.z - z) * (q.z - z) < 0 || (p.z == z && q.z != z)) {
                    const double s = (z - p.z) / (q.z - p.z);
                    hit[n++] = p + s * (q - p);
                }
            }
            if (n == 2 && hit[0].DistanceTo(hit[1]) > 1e-9) out.push_back({ON_2dPoint(hit[0].x, hit[0].y), ON_2dPoint(hit[1].x, hit[1].y)});
        }
        if (out.empty() && massBox.IsValid()) {
            const ON_3dPoint &lo = massBox.m_min, &hi = massBox.m_max;
            const ON_2dPoint c[4] = {ON_2dPoint(lo.x, lo.y), ON_2dPoint(hi.x, lo.y), ON_2dPoint(hi.x, hi.y), ON_2dPoint(lo.x, hi.y)};
            for (int k = 0; k < 4; ++k) out.push_back({c[k], c[(k + 1) % 4]});
        }
        return outlines[key] = std::move(out);
    }
};

const ON_Brep* brepOf(const ON_Geometry* g, std::vector<std::unique_ptr<ON_Brep>>& owned)
{
    if (!g) return nullptr;
    if (const ON_Brep* b = ON_Brep::Cast(g)) return b;
    if (const ON_Extrusion* x = ON_Extrusion::Cast(g)) {
        owned.emplace_back(x->BrepForm());
        return owned.back().get();
    }
    return nullptr;
}

MeshSettings coarse(double m)
{
    MeshSettings s;
    s.maxDeviation = 0.05 * m;
    s.maxAngle = 15;
    s.maxPerSpan = 64;
    return s;
}

std::vector<Tri> trianglesOf(const DisplayMesh& dm)
{
    std::vector<Tri> out;
    for (const auto& f : dm.faces) {
        const ON_3dVector nv = dm.normals.empty() ? ON_3dVector::ZeroVector : dm.normals[size_t(f[0])];
        auto add = [&](int a, int b, int c) {
            Tri t{dm.vertices[size_t(a)], dm.vertices[size_t(b)], dm.vertices[size_t(c)]};
            const ON_3dVector cr = ON_CrossProduct(t[1] - t[0], t[2] - t[0]);
            if (!nv.IsZero() && cr * nv < 0) std::swap(t[1], t[2]);
            out.push_back(t);
        };
        add(f[0], f[1], f[2]);
        if (f[3] != f[2]) add(f[0], f[2], f[3]);
    }
    return out;
}

std::vector<ON_3dPoint> loopPoints(const ON_BrepLoop& L, const ON_Surface& srf)
{
    std::vector<ON_3dPoint> pts;
    for (int ti = 0; ti < L.TrimCount(); ++ti) {
        const ON_BrepTrim* t = L.Trim(ti);
        if (!t || t->m_type == ON_BrepTrim::singular) continue;
        const ON_Interval dom = t->Domain();
        const int n = t->IsLinear() ? 1 : 12;
        for (int k = 0; k < n; ++k) {
            const ON_3dPoint uv = t->PointAt(dom.ParameterAt(double(k) / n));
            pts.push_back(srf.PointAt(uv.x, uv.y));
        }
    }
    return pts;
}

double polygonArea(const std::vector<ON_3dPoint>& p, const ON_3dVector& n)
{
    ON_3dVector s = ON_3dVector::ZeroVector;
    for (size_t i = 0; i < p.size(); ++i) s += ON_CrossProduct(ON_3dVector(p[i]), ON_3dVector(p[(i + 1) % p.size()]));
    return 0.5 * std::fabs(s * n);
}

bool insidePlan(const std::vector<ON_3dPoint>& poly, double x, double y)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const ON_3dPoint &a = poly[i], &b = poly[j];
        if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

// A face's loops or mesh, its area, normal and box.
void readFace(const ON_Brep& b, int fi, double tol, double m, Face& f)
{
    const ON_BrepFace& face = b.m_F[fi];
    const ON_Surface* srf = face.SurfaceOf();
    if (!srf) return;
    f.planar = face.IsPlanar(nullptr, std::max(tol, 0.002 * m));
    if (f.planar) {
        const ON_Interval du = face.Domain(0), dv = face.Domain(1);
        ON_3dVector n = face.NormalAt(du.Mid(), dv.Mid());
        if (face.m_bRev) n = -n;
        n.Unitize();
        f.n = n;
        const ON_BrepLoop* outer = face.OuterLoop();
        for (int li = 0; li < face.LoopCount(); ++li) {
            const ON_BrepLoop* L = face.Loop(li);
            if (!L) continue;
            std::vector<ON_3dPoint> pts = loopPoints(*L, *srf);
            if (pts.size() < 3) continue;
            const double a = polygonArea(pts, n);
            if (L == outer) {
                f.area += a;
                f.loops.insert(f.loops.begin(), std::move(pts));
            } else {
                f.area -= a;
                f.loops.push_back(std::move(pts));
            }
        }
        f.area = std::max(0.0, f.area);
        if (!f.loops.empty()) {
            f.d = n * ON_3dVector(f.loops.front().front());
            for (const auto& l : f.loops)
                for (const auto& p : l) f.box.Set(p, f.box.IsValid());
        }
        f.volume = f.d * f.area / 3;
        return;
    }
    std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
    if (!one) return;
    const DisplayMesh dm = meshBrep(*one, coarse(m));
    f.tris = trianglesOf(dm);
    ON_3dVector sum = ON_3dVector::ZeroVector;
    for (const Tri& t : f.tris) {
        const ON_3dVector cr = ON_CrossProduct(t[1] - t[0], t[2] - t[0]);
        sum += 0.5 * cr;
        f.area += 0.5 * cr.Length();
        const ON_3dVector c = (ON_3dVector(t[0]) + ON_3dVector(t[1]) + ON_3dVector(t[2])) / 3;
        f.volume += c * (0.5 * cr) / 3;
        for (const auto& p : t) f.box.Set(p, f.box.IsValid());
    }
    f.n = sum;
    f.n.Unitize();
}

void readBuilding(const Building& bld, Analysis& A)
{
    A.b = &bld;
    A.m = bld.metre > 0 ? bld.metre : 1;
    const double m = A.m, tol = bld.tol > 0 ? bld.tol : 0.001 * m;
    for (size_t pi = 0; pi < bld.parts.size(); ++pi) {
        // card 74C8: the ground plane and what is under it are read by their own measures (BelowGrade.h), not as floors and walls
        if (dn::arch::belowgrade::underground(bld.parts[pi].kind)) continue;
        const ON_Brep* b = brepOf(bld.parts[pi].geometry.get(), A.owned);
        if (!b || b->m_F.Count() == 0) continue;
        const int first = int(A.faces.size());
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            Face f;
            f.part = int(pi);
            readFace(*b, fi, tol, m, f);
            A.faces.push_back(std::move(f));
        }
        // Shells: faces joined through shared edges.
        std::vector<int> parent(size_t(b->m_F.Count()));
        std::iota(parent.begin(), parent.end(), 0);
        std::function<int(int)> root = [&](int x) { return parent[size_t(x)] == x ? x : parent[size_t(x)] = root(parent[size_t(x)]); };
        std::vector<bool> open(size_t(b->m_F.Count()), false);
        for (int ei = 0; ei < b->m_E.Count(); ++ei) {
            const ON_BrepEdge& e = b->m_E[ei];
            if (e.m_ti.Count() < 2) {
                for (int k = 0; k < e.m_ti.Count(); ++k) open[size_t(b->m_T[e.m_ti[k]].FaceIndexOf())] = true;
                continue;
            }
            const int f0 = b->m_T[e.m_ti[0]].FaceIndexOf();
            for (int k = 1; k < e.m_ti.Count(); ++k) parent[size_t(root(b->m_T[e.m_ti[k]].FaceIndexOf()))] = root(f0);
        }
        std::map<int, int> shellOf;
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            const int r = root(fi);
            auto it = shellOf.find(r);
            if (it == shellOf.end()) {
                it = shellOf.emplace(r, int(A.shells.size())).first;
                Shell s;
                s.part = int(pi);
                s.name = bld.parts[pi].part;
                A.shells.push_back(std::move(s));
            }
            Shell& s = A.shells[size_t(it->second)];
            Face& f = A.faces[size_t(first + fi)];
            f.shell = it->second;
            s.faces.push_back(first + fi);
            s.area += f.area;
            s.volume += f.volume;
            if (std::fabs(f.n.z) < 0.7) s.vertArea += f.area;
            if (open[size_t(fi)]) s.closed = false;
            if (f.box.IsValid()) s.box.Union(f.box);
        }
        // Circles and arcs on the walls' edges (round openings).
        if (bld.parts[pi].part == "wall")
            for (int ei = 0; ei < b->m_E.Count(); ++ei) {
                const ON_Curve* c = b->m_E[ei].EdgeCurveOf();
                ON_Arc arc;
                if (c && c->IsArc(nullptr, &arc, std::max(tol, 0.005 * m)) && arc.Radius() >= 0.4 * m) A.arcs.push_back({arc.Center(), arc.Radius()});
            }
        // Card 65B: a hole drawn as a polygon of 12 or more straight edges round one centre (the style moves' round holes)
        // counts as round too.
        if (bld.parts[pi].part == "wall")
            for (int fi = 0; fi < b->m_F.Count(); ++fi)
                for (int li = 0; li < b->m_F[fi].LoopCount(); ++li) {
                    const ON_BrepLoop* lp = b->m_F[fi].Loop(li);
                    if (!lp || lp->m_type != ON_BrepLoop::inner || lp->TrimCount() < 12) continue;
                    std::vector<ON_3dPoint> pts;
                    for (int ti = 0; ti < lp->TrimCount(); ++ti)
                        if (const ON_BrepTrim* t = lp->Trim(ti); t && t->m_vi[0] >= 0) pts.push_back(b->m_V[t->m_vi[0]].point);
                    if (pts.size() < 12) continue;
                    ON_3dPoint c(0, 0, 0);
                    for (const auto& p : pts) c += p;
                    c = c / double(pts.size());
                    double r0 = 1e300, r1 = 0;
                    for (const auto& p : pts) r0 = std::min(r0, p.DistanceTo(c)), r1 = std::max(r1, p.DistanceTo(c));
                    if (r0 >= 0.4 * m && r1 - r0 <= 0.04 * r1) A.arcs.push_back({c, 0.5 * (r0 + r1)});
                }
        // Card 74G: the walls' holes and their heads: arched when the top of the hole is no flat lintel (what lies within
        // a two-hundredth of its height of the top spans under 0.3 of its width), pointed when the two edges meeting at
        // the top rise more than 15 degrees (a round arch's top edges rise about 7, an equilateral pointed one's 25 or more).
        if (bld.parts[pi].part == "wall")
            for (int fi = 0; fi < b->m_F.Count(); ++fi)
                for (int li = 0; li < b->m_F[fi].LoopCount(); ++li) {
                    const ON_BrepLoop* lp = b->m_F[fi].Loop(li);
                    if (!lp || lp->m_type != ON_BrepLoop::inner || lp->TrimCount() < 4) continue;
                    std::vector<ON_3dPoint> pts;
                    for (int ti = 0; ti < lp->TrimCount(); ++ti)
                        if (const ON_BrepTrim* t = lp->Trim(ti); t && t->m_vi[0] >= 0) pts.push_back(b->m_V[t->m_vi[0]].point);
                    if (pts.size() < 4) continue;
                    ON_BoundingBox bb;
                    for (const auto& p : pts) bb.Set(p, true);
                    const double hh = bb.m_max.z - bb.m_min.z, ww = std::hypot(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y);
                    if (!(hh >= 0.5 * m) || !(ww >= 0.3 * m) || ww > 8 * m) continue;
                    Hole h;
                    h.centre = bb.Center(), h.width = ww;
                    bool same = false;
                    for (const Hole& o : A.holes)
                        if (o.centre.DistanceTo(h.centre) <= 0.6 * m) same = true;  // the same hole on the wall's other face
                    if (same) continue;
                    size_t top = 0;
                    for (size_t i = 0; i < pts.size(); ++i)
                        if (pts[i].z > pts[top].z) top = i;
                    double span = 0;
                    for (const auto& p : pts)
                        if (p.z >= bb.m_max.z - 0.005 * hh) span = std::max(span, std::hypot(p.x - pts[top].x, p.y - pts[top].y));
                    h.arched = pts.size() >= 6 && span < 0.3 * ww;
                    if (h.arched) {
                        auto rise = [&](const ON_3dPoint& q) {
                            const double d = std::hypot(q.x - pts[top].x, q.y - pts[top].y);
                            return std::atan2(pts[top].z - q.z, std::max(d, 1e-12)) * 180 / ON_PI;
                        };
                        const ON_3dPoint& a = pts[(top + pts.size() - 1) % pts.size()];
                        const ON_3dPoint& c = pts[(top + 1) % pts.size()];
                        h.pointed = rise(a) > 15 && rise(c) > 15;
                    }
                    A.holes.push_back(h);
                }
    }
    // Each shell's plan extent along its longest level direction, its height; what kind of member it is.
    for (Shell& s : A.shells) {
        s.volume = std::fabs(s.volume);
        double best = 0;
        for (int fi : s.faces) {
            const Face& f = A.faces[size_t(fi)];
            auto take = [&](const ON_3dPoint& p, const ON_3dPoint& q) {
                const ON_2dVector d(q.x - p.x, q.y - p.y);
                const double l = d.Length();
                if (l > best && std::fabs(q.z - p.z) < 0.1 * l) best = l, s.dir = d / l;
            };
            for (const auto& l : f.loops) {
                for (size_t i = 0; i < l.size(); ++i) take(l[i], l[(i + 1) % l.size()]);
                s.points.insert(s.points.end(), l.begin(), l.end());
            }
            for (const Tri& t : f.tris) {
                for (int k = 0; k < 3; ++k) take(t[size_t(k)], t[size_t((k + 1) % 3)]);
                s.points.insert(s.points.end(), t.begin(), t.end());
            }
        }
        double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
        const ON_2dVector across(-s.dir.y, s.dir.x);
        for (const ON_3dPoint& p : s.points) {
            const double u = p.x * s.dir.x + p.y * s.dir.y, v = p.x * across.x + p.y * across.y;
            u0 = std::min(u0, u), u1 = std::max(u1, u), v0 = std::min(v0, v), v1 = std::max(v1, v);
        }
        if (s.points.empty()) continue;
        s.length = std::max(u1 - u0, v1 - v0) / m;
        s.thick = std::min(u1 - u0, v1 - v0) / m;
        s.height = (s.box.m_max.z - s.box.m_min.z) / m;
        const bool structure = s.name == "wall" || s.name == "frame";
        s.column = structure && s.length <= 1.2 && s.thick >= 0.15 && s.height >= 2.4 && s.height >= 3 * s.length;
        s.stick = s.thick <= 0.3 && ((s.length <= 0.3 && s.height >= 1.0) || (s.height <= 0.3 && s.length >= 1.0));
        s.band = s.name == "wall" && s.height < 1.0 && !s.stick;
    }
    // The masses: their box and a coarse mesh (outlines at a height, the facade's area).
    for (const auto& g : bld.masses) {
        if (!g) continue;
        ON_BoundingBox bb;
        if (g->GetBoundingBox(bb, false) && bb.IsValid()) A.massBox.Union(bb);
        if (const ON_Mesh* mesh = ON_Mesh::Cast(g.get())) {
            for (int fi = 0; fi < mesh->m_F.Count(); ++fi) {
                const ON_MeshFace& mf = mesh->m_F[fi];
                const ON_3dPoint p[4] = {ON_3dPoint(mesh->m_V[mf.vi[0]]), ON_3dPoint(mesh->m_V[mf.vi[1]]), ON_3dPoint(mesh->m_V[mf.vi[2]]), ON_3dPoint(mesh->m_V[mf.vi[3]])};
                A.massTris.push_back({p[0], p[1], p[2]});
                if (mf.IsQuad()) A.massTris.push_back({p[0], p[2], p[3]});
            }
        } else if (const ON_Brep* b = brepOf(g.get(), A.owned)) {
            const auto tris = trianglesOf(meshBrep(*b, coarse(A.m)));
            A.massTris.insert(A.massTris.end(), tris.begin(), tris.end());
        }
    }
    if (!A.massBox.IsValid())
        for (const Shell& s : A.shells)
            if ((s.name == "wall" || s.name == "glass" || s.name == "slab" || s.name == "roof") && s.box.IsValid()) A.massBox.Union(s.box);
    if (A.massBox.IsValid()) A.z0 = A.massBox.m_min.z, A.z1 = A.massBox.m_max.z;
    for (const Tri& t : A.massTris) {
        const ON_3dVector cr = ON_CrossProduct(t[1] - t[0], t[2] - t[0]);
        const double a = 0.5 * cr.Length();
        if (a > 0 && std::fabs(cr.z) / (2 * a) < 0.7) A.facadeArea += a;
    }
    if (A.massTris.empty() && A.massBox.IsValid()) {
        const ON_3dVector d = A.massBox.Diagonal();
        A.facadeArea = 2 * (d.x + d.y) * d.z;
    }
}

// The analysis kept in a shape's slot.
constexpr const char* kSlot = "arch.building";

Analysis* analysisOf(const FitShape& s, std::string& why)
{
    std::shared_ptr<void>& p = s.slot(kSlot);
    if (!p) {
        why = "measured on a building (check style_fit kind=arch, on the building's parts)";
        return nullptr;
    }
    return static_cast<Analysis*>(p.get());
}

double weightedMedian(std::vector<std::pair<double, double>> v)
{
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    double total = 0;
    for (const auto& x : v) total += x.second;
    double acc = 0;
    for (const auto& x : v) {
        acc += x.second;
        if (acc >= total / 2) return x.first;
    }
    return v.back().first;
}

// The facade's panes: glass shells standing up (not skylights).
std::vector<const Shell*> panes(const Analysis& A)
{
    std::vector<const Shell*> out;
    for (const Shell& s : A.shells)
        if (s.name == "glass" && s.area > 0 && s.vertArea >= 0.5 * s.area && s.height > 0.05) out.push_back(&s);
    return out;
}

double paneArea(const Shell& s) { return s.closed ? s.vertArea / 2 : s.vertArea; }

// The building drawn in elevation from its four sides (level views along the two plan directions most of its walls and
// glass run in): on a grid of 0.2 m cells each cell takes what stands nearest the viewer there, window (glass) or solid
// (walls, the edges of floor slabs). This is the window share an elevation drawing shows. A fin or a mullion is seen
// edge-on and counts by its edge, an opening's reveal not at all, a wall behind another once; other parts (roofs,
// frames and screens, columns) are left out, as if not there. A court's faces, hidden behind the outer walls, are not
// in it.
struct Elevations {
    double window = 0, solid = 0;  // cells
};
Elevations elevations(const Analysis& A)
{
    Elevations out;
    struct Piece {
        const Face* f;
        char kind;  // 1 window, 2 solid
    };
    std::vector<Piece> pieces;
    for (const Face& f : A.faces) {
        const std::string& part = A.b->parts[size_t(f.part)].part;
        const char kind = part == "glass" ? 1 : part == "wall" || part == "slab" || part == "floor" ? 2 : 0;
        if (kind && f.box.IsValid() && std::fabs(f.n.z) < 0.999) pieces.push_back({&f, kind});
    }
    if (pieces.empty()) return out;
    // The plan direction of the walls and glass, by area, the same for a direction and the one square to it.
    double c4 = 0, s4 = 0;
    for (const Shell& s : A.shells)
        if ((s.name == "wall" || s.name == "glass") && !s.stick && s.length > 0) {
            const double a = 4 * std::atan2(s.dir.y, s.dir.x);
            c4 += s.vertArea * std::cos(a), s4 += s.vertArea * std::sin(a);
        }
    const double turn = (c4 != 0 || s4 != 0) ? std::atan2(s4, c4) / 4 : 0;
    const ON_3dVector U(std::cos(turn), std::sin(turn), 0), V(-U.y, U.x, 0);
    struct Ring {
        std::vector<ON_2dPoint> p;
        double s0 = 1e300, s1 = -1e300, z0 = 1e300, z1 = -1e300;
        bool has(double x, double y) const
        {
            if (x < s0 || x > s1 || y < z0 || y > z1) return false;
            bool in = false;
            for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
                if ((p[i].y > y) != (p[j].y > y) && x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
            return in;
        }
    };
    for (int view = 0; view < 4; ++view) {
        const ON_3dVector H = view < 2 ? U : V;                               // across the picture
        const ON_3dVector W = (view % 2 ? -1.0 : 1.0) * (view < 2 ? V : U);  // away from the viewer
        double s0 = 1e300, s1 = -1e300, z0 = 1e300, z1 = -1e300;
        for (const Piece& pc : pieces)
            for (int c = 0; c < 8; ++c) {
                const ON_3dPoint q = pc.f->box.Corner(c & 1, (c >> 1) & 1, (c >> 2) & 1);
                const double x = ON_3dVector(q) * H;
                s0 = std::min(s0, x), s1 = std::max(s1, x), z0 = std::min(z0, q.z), z1 = std::max(z1, q.z);
            }
        const double cell = std::max(0.2 * A.m, std::max(s1 - s0, z1 - z0) / 500);
        const int nx = std::clamp(int(std::ceil((s1 - s0) / cell)), 1, 500), nz = std::clamp(int(std::ceil((z1 - z0) / cell)), 1, 500);
        std::vector<double> depth(size_t(nx) * size_t(nz), 1e300);
        std::vector<char> kind(size_t(nx) * size_t(nz), 0);
        auto range = [&](double lo, double hi, double o, int n, int& a, int& b) {
            a = std::clamp(int(std::floor((lo - o) / cell)), 0, n - 1), b = std::clamp(int(std::floor((hi - o) / cell)), 0, n - 1);
        };
        auto put = [&](int i, int j, double d, char k) {
            const size_t c = size_t(j) * size_t(nx) + size_t(i);
            if (d < depth[c] - 1e-6 * A.m) depth[c] = d, kind[c] = k;
        };
        for (const Piece& pc : pieces) {
            const Face& f = *pc.f;
            const double nW = f.n * W;
            if (f.planar && !f.loops.empty() && f.loops[0].size() >= 3) {
                if (std::fabs(nW) < 0.02) continue;  // edge-on
                std::vector<Ring> rings(f.loops.size());
                for (size_t r = 0; r < f.loops.size(); ++r)
                    for (const ON_3dPoint& q : f.loops[r]) {
                        const double x = ON_3dVector(q) * H;
                        Ring& g = rings[r];
                        g.p.emplace_back(x, q.z);
                        g.s0 = std::min(g.s0, x), g.s1 = std::max(g.s1, x), g.z0 = std::min(g.z0, q.z), g.z1 = std::max(g.z1, q.z);
                    }
                int i0, i1, j0, j1;
                range(rings[0].s0, rings[0].s1, s0, nx, i0, i1), range(rings[0].z0, rings[0].z1, z0, nz, j0, j1);
                const double nH = f.n * H;
                for (int j = j0; j <= j1; ++j)
                    for (int i = i0; i <= i1; ++i) {
                        const double x = s0 + (i + 0.5) * cell, z = z0 + (j + 0.5) * cell;
                        if (!rings[0].has(x, z)) continue;
                        bool hole = false;
                        for (size_t r = 1; r < rings.size() && !hole; ++r) hole = rings[r].p.size() >= 3 && rings[r].has(x, z);
                        if (!hole) put(i, j, (f.d - x * nH - z * f.n.z) / nW, pc.kind);
                    }
                continue;
            }
            for (const Tri& t : f.tris) {
                double x[3], d[3];
                for (int k = 0; k < 3; ++k) x[k] = ON_3dVector(t[size_t(k)]) * H, d[k] = ON_3dVector(t[size_t(k)]) * W;
                const double den = (t[1].z - t[2].z) * (x[0] - x[2]) + (x[2] - x[1]) * (t[0].z - t[2].z);
                if (std::fabs(den) < 1e-12) continue;
                int i0, i1, j0, j1;
                range(std::min({x[0], x[1], x[2]}), std::max({x[0], x[1], x[2]}), s0, nx, i0, i1);
                range(std::min({t[0].z, t[1].z, t[2].z}), std::max({t[0].z, t[1].z, t[2].z}), z0, nz, j0, j1);
                for (int j = j0; j <= j1; ++j)
                    for (int i = i0; i <= i1; ++i) {
                        const double px = s0 + (i + 0.5) * cell, pz = z0 + (j + 0.5) * cell;
                        const double a = ((t[1].z - t[2].z) * (px - x[2]) + (x[2] - x[1]) * (pz - t[2].z)) / den;
                        const double b = ((t[2].z - t[0].z) * (px - x[2]) + (x[0] - x[2]) * (pz - t[2].z)) / den;
                        if (a < 0 || b < 0 || a + b > 1) continue;
                        put(i, j, a * d[0] + b * d[1] + (1 - a - b) * d[2], pc.kind);
                    }
            }
        }
        for (char k : kind) (k == 1 ? out.window : out.solid) += k ? 1 : 0;
    }
    return out;
}

// Panes side by side in one wall, at the same height, with only a mullion or a slender post between them (up to 0.35
// m): one band of window. A long horizontal window is built as a row of panes between mullions, each near square, so
// the panes one by one never read as long. Each band: its length and height (metres) and its glass area.
struct WindowBand {
    double length = 0, height = 0, area = 0;
};
std::vector<WindowBand> windowBands(const Analysis& A)
{
    struct Pane {
        double angle, across, z0, z1, u0, u1, area;
    };
    std::vector<Pane> all;
    for (const Shell* s : panes(A)) {
        if (s->points.empty()) continue;
        ON_2dVector dir = s->dir;
        if (!dir.Unitize()) continue;
        if (dir.x < -1e-9 || (std::fabs(dir.x) <= 1e-9 && dir.y < 0)) dir = -dir;
        const ON_2dVector across(-dir.y, dir.x);
        Pane p{std::atan2(dir.y, dir.x), 0, s->box.m_min.z, s->box.m_max.z, 1e300, -1e300, paneArea(*s)};
        double sum = 0;
        for (const ON_3dPoint& q : s->points) {
            const double u = q.x * dir.x + q.y * dir.y;
            p.u0 = std::min(p.u0, u), p.u1 = std::max(p.u1, u);
            sum += q.x * across.x + q.y * across.y;
        }
        p.across = sum / double(s->points.size());
        all.push_back(p);
    }
    std::sort(all.begin(), all.end(), [](const Pane& a, const Pane& b) { return a.u0 < b.u0; });
    const double m = A.m, near = 0.15 * m, level = 0.1 * m, gap = 0.35 * m;
    std::vector<bool> used(all.size(), false);
    std::vector<WindowBand> out;
    for (size_t i = 0; i < all.size(); ++i) {
        if (used[i]) continue;
        used[i] = true;
        double u0 = all[i].u0, u1 = all[i].u1, area = all[i].area;
        for (size_t j = i + 1; j < all.size(); ++j) {
            if (used[j]) continue;
            const Pane &a = all[i], &b = all[j];
            if (std::fabs(a.angle - b.angle) > 0.02 || std::fabs(a.across - b.across) > near || std::fabs(a.z0 - b.z0) > level || std::fabs(a.z1 - b.z1) > level) continue;
            if (b.u0 - u1 > gap) continue;  // sorted by u0: a later one may still join after others have
            used[j] = true;
            u1 = std::max(u1, b.u1), area += b.area;
        }
        WindowBand band;
        band.length = (u1 - u0) / m, band.height = (all[i].z1 - all[i].z0) / m, band.area = area;
        if (band.length > 0 && band.height > 0) out.push_back(band);
    }
    return out;
}

// Walls that enclose: wall and glass pieces that are no column, stick or low band.
bool enclosing(const Shell& s) { return (s.name == "wall" || s.name == "glass") && !s.column && !s.stick && !s.band; }

ON_BoundingBox planBoxOf(const Analysis& A, const std::function<bool(const Shell&)>& take)
{
    ON_BoundingBox b;
    for (const Shell& s : A.shells)
        if (take(s) && s.box.IsValid()) b.Union(s.box);
    return b;
}

double beyondBox(const ON_BoundingBox& box, double x, double y)
{
    const double dx = std::max({0.0, box.m_min.x - x, x - box.m_max.x});
    const double dy = std::max({0.0, box.m_min.y - y, y - box.m_max.y});
    return std::hypot(dx, dy);
}

// Slab levels: the slabs' tops grouped (within 1.5 m), each with its plan area (upward faces), lowest first. Slabs much
// smaller than the largest (terrace floors) are left out.
std::vector<std::pair<double, double>> slabLevels(const Analysis& A)
{
    std::vector<std::pair<double, double>> tops;  // top z, upward area
    double largest = 0;
    for (const Shell& s : A.shells) {
        if (s.name != "slab" || !s.box.IsValid()) continue;
        double up = 0;
        for (int fi : s.faces)
            if (A.faces[size_t(fi)].n.z > 0.7) up += A.faces[size_t(fi)].area;
        largest = std::max(largest, up);
        tops.push_back({s.box.m_max.z, up});
    }
    std::sort(tops.begin(), tops.end());
    std::vector<std::pair<double, double>> levels;
    for (const auto& [z, a] : tops) {
        if (a < 0.3 * largest) continue;
        if (!levels.empty() && z - levels.back().first < 1.5 * A.m) levels.back().second = std::max(levels.back().second, a);
        else levels.push_back({z, a});
    }
    return levels;
}

// A plan grid over the mass's box (a 2-cell margin), cells about half a metre.
struct Grid {
    double x0 = 0, y0 = 0, cell = 1;
    int nx = 0, ny = 0;
    int at(int i, int j) const { return j * nx + i; }
    double cx(int i) const { return x0 + (i + 0.5) * cell; }
    double cy(int j) const { return y0 + (j + 0.5) * cell; }
};

Grid gridOf(const Analysis& A)
{
    Grid g;
    const ON_BoundingBox& b = A.massBox;
    const double w = b.m_max.x - b.m_min.x, d = b.m_max.y - b.m_min.y;
    g.cell = std::max(0.5 * A.m, std::max(w, d) / 300);
    g.x0 = b.m_min.x - 2 * g.cell, g.y0 = b.m_min.y - 2 * g.cell;
    g.nx = int(std::ceil(w / g.cell)) + 4, g.ny = int(std::ceil(d / g.cell)) + 4;
    return g;
}

// Calls fn(cell, z) for every cell whose centre the face covers in plan (z: the face's height there).
void rasterFace(const Grid& g, const Face& f, const std::function<void(int, double)>& fn)
{
    if (!f.box.IsValid()) return;
    const int i0 = std::max(0, int((f.box.m_min.x - g.x0) / g.cell) - 1), i1 = std::min(g.nx - 1, int((f.box.m_max.x - g.x0) / g.cell) + 1);
    const int j0 = std::max(0, int((f.box.m_min.y - g.y0) / g.cell) - 1), j1 = std::min(g.ny - 1, int((f.box.m_max.y - g.y0) / g.cell) + 1);
    if (f.planar) {
        if (f.loops.empty() || std::fabs(f.n.z) < 1e-6) return;
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                const double x = g.cx(i), y = g.cy(j);
                if (!insidePlan(f.loops.front(), x, y)) continue;
                bool hole = false;
                for (size_t k = 1; k < f.loops.size() && !hole; ++k) hole = insidePlan(f.loops[k], x, y);
                if (!hole) fn(g.at(i, j), (f.d - f.n.x * x - f.n.y * y) / f.n.z);
            }
        return;
    }
    for (const Tri& t : f.tris) {
        const double bx0 = std::min({t[0].x, t[1].x, t[2].x}), bx1 = std::max({t[0].x, t[1].x, t[2].x});
        const double by0 = std::min({t[0].y, t[1].y, t[2].y}), by1 = std::max({t[0].y, t[1].y, t[2].y});
        const double den = (t[1].y - t[2].y) * (t[0].x - t[2].x) + (t[2].x - t[1].x) * (t[0].y - t[2].y);
        if (std::fabs(den) < 1e-18) continue;
        for (int j = std::max(0, int((by0 - g.y0) / g.cell)); j <= std::min(g.ny - 1, int((by1 - g.y0) / g.cell)); ++j)
            for (int i = std::max(0, int((bx0 - g.x0) / g.cell)); i <= std::min(g.nx - 1, int((bx1 - g.x0) / g.cell)); ++i) {
                const double x = g.cx(i), y = g.cy(j);
                const double a = ((t[1].y - t[2].y) * (x - t[2].x) + (t[2].x - t[1].x) * (y - t[2].y)) / den;
                const double b = ((t[2].y - t[0].y) * (x - t[2].x) + (t[0].x - t[2].x) * (y - t[2].y)) / den;
                const double c = 1 - a - b;
                if (a < -1e-9 || b < -1e-9 || c < -1e-9) continue;
                fn(g.at(i, j), a * t[0].z + b * t[1].z + c * t[2].z);
            }
    }
}

// Card 65C: the plan view other files' measures read (ArchFit.h PlanView): the courts as court_share finds them, each
// labelled; the columns; where the roofs start; the walls' tops.
const PlanView& viewOf(Analysis& A)
{
    if (A.view) return *A.view;
    A.view = std::make_unique<PlanView>();
    PlanView& v = *A.view;
    v.metre = A.m;
    v.z0 = A.z0;
    v.massBox = A.massBox;
    if (!A.massBox.IsValid()) return v;
    const Grid g = gridOf(A);
    v.x0 = g.x0, v.y0 = g.y0, v.cell = g.cell, v.nx = g.nx, v.ny = g.ny;
    std::vector<char> cov(size_t(g.nx * g.ny), 0);
    for (const Face& f : A.faces) {
        const std::string& p = A.b->parts[size_t(f.part)].part;
        if ((p != "roof" && p != "slab") || std::fabs(f.n.z) < 0.3 || f.box.m_max.z < A.z0 + 1.0 * A.m) continue;
        rasterFace(g, f, [&](int c, double) { cov[size_t(c)] = 1; });
    }
    // Card 65F: a wall standing free (no roof over the middle of its top: a group's enclosure) closes a court as the roofs
    // do: the cells its top's outline runs through are walls, neither covered nor open.
    std::vector<char> wallCell(cov.size(), 0);
    for (const Shell& s : A.shells) {
        if (!enclosing(s) || !s.box.IsValid() || s.box.m_max.z < A.z0 + 1.5 * A.m) continue;
        const int ci = int((0.5 * (s.box.m_min.x + s.box.m_max.x) - g.x0) / g.cell), cj = int((0.5 * (s.box.m_min.y + s.box.m_max.y) - g.y0) / g.cell);
        if (ci < 0 || cj < 0 || ci >= g.nx || cj >= g.ny || cov[size_t(g.at(ci, cj))]) continue;
        for (int fi : s.faces) {
            const Face& f = A.faces[size_t(fi)];
            if (!f.planar || f.loops.empty() || f.n.z < 0.9) continue;
            const auto& lp = f.loops.front();
            for (size_t k = 0; k < lp.size(); ++k) {
                const ON_3dPoint& p = lp[k];
                const ON_3dPoint& q = lp[(k + 1) % lp.size()];
                const int steps = std::max(1, int(std::ceil(p.DistanceTo(q) / (g.cell / 3))));
                for (int t = 0; t <= steps; ++t) {
                    const ON_3dPoint x = p + (q - p) * (double(t) / steps);
                    const int i = int((x.x - g.x0) / g.cell), j = int((x.y - g.y0) / g.cell);
                    if (i >= 0 && j >= 0 && i < g.nx && j < g.ny) wallCell[size_t(g.at(i, j))] = 1;
                }
            }
        }
    }
    v.court.assign(cov.size(), -2);
    std::vector<int> stack;
    auto flood = [&](int label) {
        double n = 0;
        while (!stack.empty()) {
            const int c = stack.back();
            stack.pop_back();
            if (cov[size_t(c)] || wallCell[size_t(c)] || v.court[size_t(c)] != -2) continue;
            v.court[size_t(c)] = label;
            ++n;
            const int i = c % g.nx, j = c / g.nx;
            if (i > 0) stack.push_back(c - 1);
            if (i + 1 < g.nx) stack.push_back(c + 1);
            if (j > 0) stack.push_back(c - g.nx);
            if (j + 1 < g.ny) stack.push_back(c + g.nx);
        }
        return n;
    };
    for (int i = 0; i < g.nx; ++i) stack.push_back(g.at(i, 0)), stack.push_back(g.at(i, g.ny - 1));
    for (int j = 0; j < g.ny; ++j) stack.push_back(g.at(0, j)), stack.push_back(g.at(g.nx - 1, j));
    flood(-1);
    const double cellArea = (g.cell / A.m) * (g.cell / A.m);
    for (size_t c = 0; c < cov.size(); ++c) {
        if (cov[c]) {
            v.coveredArea += cellArea;
            continue;
        }
        if (wallCell[c] || v.court[c] != -2) continue;
        stack.push_back(int(c));
        const int label = int(v.courtArea.size());
        v.courtArea.push_back(flood(label) * cellArea);
    }
    for (const Shell& s : A.shells) {
        if (s.column && s.box.IsValid()) v.columns.push_back(ON_2dPoint(0.5 * (s.box.m_min.x + s.box.m_max.x), 0.5 * (s.box.m_min.y + s.box.m_max.y)));
        if (enclosing(s) && s.box.IsValid() && s.vertArea > 0) v.wallTops.push_back({(s.box.m_max.z - A.z0) / A.m, s.vertArea / (A.m * A.m)});
    }
    for (const Face& f : A.faces) {
        if (A.b->parts[size_t(f.part)].part != "roof" || f.n.z <= 0.1 || !f.box.IsValid()) continue;
        v.roofFeet.push_back({(f.box.m_min.z - A.z0) / A.m, f.area / (A.m * A.m)});
    }
    return v;
}

struct Extra {
    std::string name, what, unit;
    ViewMeasure fn;
    PartsMeasure parts;  // card 74C3: on the parts instead of the plan view
};
std::vector<Extra>& extras()
{
    static std::vector<Extra> e;
    return e;
}
std::mutex& extrasMutex()
{
    static std::mutex m;
    return m;
}

using Fn = std::function<bool(Analysis& A, double& v, std::string& why)>;

struct ArchMeasure {
    const char* name;
    const char* what;
    const char* unit;
    Fn fn;
};

// Card 74C7: each column's head over the spacing to its nearest column: the head is what stands on its top (shells
// starting within 0.25 m of it whose plan box holds its axis: a flare, a canopy, arms, arches), no wider than 1.5
// spacings (wider is a slab); a column with nothing on it is its own width. Shares (capped at 1) and whether each head
// is at least 2.5 times the shaft.
void columnHeads(const Analysis& A, std::vector<double>& shares, std::vector<bool>& shaped)
{
    std::vector<const Shell*> cols;
    for (const Shell& s : A.shells)
        if (s.column && s.box.IsValid()) cols.push_back(&s);
    for (const Shell* c : cols) {
        const ON_3dPoint cc = c->box.Center();
        double spacing = 0;
        for (const Shell* o : cols) {
            if (o == c) continue;
            const ON_3dPoint oc = o->box.Center();
            const double d = std::hypot(oc.x - cc.x, oc.y - cc.y);
            if (d > 0.3 * A.m && (spacing == 0 || d < spacing)) spacing = d;
        }
        if (!(spacing > 0)) continue;
        const double top = c->box.m_max.z, slack = 0.25 * A.m;
        ON_BoundingBox head;
        for (const Shell& s : A.shells) {
            if (&s == c || s.column || !s.box.IsValid() || s.name == "slab" || s.name == "floor" || s.name == "site" || s.name == "glass") continue;
            if (s.box.m_min.z < top - slack || s.box.m_min.z > top + slack) continue;
            if (cc.x < s.box.m_min.x || cc.x > s.box.m_max.x || cc.y < s.box.m_min.y || cc.y > s.box.m_max.y) continue;
            const double w = std::max(s.box.m_max.x - s.box.m_min.x, s.box.m_max.y - s.box.m_min.y);
            if (w > 1.5 * spacing) continue;
            head.Union(s.box);
        }
        const double shaft = c->length * A.m;
        const double w = head.IsValid() ? std::max(head.m_max.x - head.m_min.x, head.m_max.y - head.m_min.y) : shaft;
        shares.push_back(std::min(1.0, w / spacing));
        shaped.push_back(head.IsValid() && w >= 2.5 * shaft);
    }
}

const std::vector<ArchMeasure>& table()
{
    static const std::vector<ArchMeasure> t = {
        {"wall_beyond_mass", "how far wall plates reach out past the mass in plan (metres; columns, low bands and sticks not counted)", "m",
         [](Analysis& A, double& v, std::string& why) {
             v = 0;
             bool any = false;
             for (const Shell& s : A.shells) {
                 if (s.name != "wall" || s.column || s.stick || s.band) continue;
                 any = true;
                 for (const ON_3dPoint& p : s.points) v = std::max(v, beyondBox(A.massBox, p.x, p.y) / A.m);
             }
             return any ? true : (why = "no walls", false);
         }},
        // 2026-12-23: of the roof seen from above. A pitched roof is built over a level slab (the top storey's
        // ceiling), and that slab, though no one sees it, counted as flat roof: a Gothic roof built at 55 degrees as
        // asked read 35, one at 35 read 19, and 18 styles failed their own pitch. A level roof face counts by the share
        // of it no sloping roof face covers.
        {"roof_pitch", "the roof's mean slope (degrees, by area; 0 flat; a level part under a sloping roof is not counted)", "deg",
         [](Analysis& A, double& v, std::string& why) {
             std::vector<const Face*> up;
             ON_BoundingBox bb;
             for (const Face& f : A.faces)
                 if (A.b->parts[size_t(f.part)].part == "roof" && f.n.z > 0.1) up.push_back(&f), bb.Union(f.box);
             if (up.empty()) return why = "no roof", false;
             auto slopeOf = [](const Face& f) { return std::acos(std::clamp(f.n.z, -1.0, 1.0)) * 180 / ON_PI; };
             // The sloping faces' heights on a grid seen from above (cells 1/160 of the roof's longer side, 5 cm at
             // the least).
             const double ex = bb.m_max.x - bb.m_min.x, ey = bb.m_max.y - bb.m_min.y;
             const double cell = std::max(std::max(ex, ey) / 160, 0.05 * A.m);
             const int nx = std::clamp(int(std::ceil(ex / cell)), 1, 400), ny = std::clamp(int(std::ceil(ey / cell)), 1, 400);
             std::vector<double> top(size_t(nx) * size_t(ny), -ON_DBL_MAX);
             auto inRing = [](const std::vector<ON_3dPoint>& r, double x, double y) {
                 bool in = false;
                 for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
                     if ((r[i].y > y) != (r[j].y > y) && x < (r[j].x - r[i].x) * (y - r[i].y) / (r[j].y - r[i].y) + r[i].x) in = !in;
                 return in;
             };
             // Each cell whose middle the face covers in plan, with the face's height there.
             auto cells = [&](const Face& f, const std::function<void(size_t, double)>& put) {
                 auto range = [&](double lo, double hi, double o, int n, int& a, int& b) {
                     a = std::clamp(int(std::floor((lo - o) / cell)), 0, n - 1), b = std::clamp(int(std::floor((hi - o) / cell)), 0, n - 1);
                 };
                 if (f.planar && !f.loops.empty() && f.loops[0].size() >= 3) {
                     int i0, i1, j0, j1;
                     range(f.box.m_min.x, f.box.m_max.x, bb.m_min.x, nx, i0, i1), range(f.box.m_min.y, f.box.m_max.y, bb.m_min.y, ny, j0, j1);
                     for (int j = j0; j <= j1; ++j)
                         for (int i = i0; i <= i1; ++i) {
                             const double x = bb.m_min.x + (i + 0.5) * cell, y = bb.m_min.y + (j + 0.5) * cell;
                             if (!inRing(f.loops[0], x, y)) continue;
                             bool hole = false;
                             for (size_t h = 1; h < f.loops.size() && !hole; ++h) hole = f.loops[h].size() >= 3 && inRing(f.loops[h], x, y);
                             if (!hole) put(size_t(j) * size_t(nx) + size_t(i), (f.d - f.n.x * x - f.n.y * y) / f.n.z);
                         }
                     return;
                 }
                 for (const Tri& t : f.tris) {
                     const double den = (t[1].y - t[2].y) * (t[0].x - t[2].x) + (t[2].x - t[1].x) * (t[0].y - t[2].y);
                     if (std::fabs(den) < 1e-12) continue;
                     int i0, i1, j0, j1;
                     range(std::min({t[0].x, t[1].x, t[2].x}), std::max({t[0].x, t[1].x, t[2].x}), bb.m_min.x, nx, i0, i1);
                     range(std::min({t[0].y, t[1].y, t[2].y}), std::max({t[0].y, t[1].y, t[2].y}), bb.m_min.y, ny, j0, j1);
                     for (int j = j0; j <= j1; ++j)
                         for (int i = i0; i <= i1; ++i) {
                             const double x = bb.m_min.x + (i + 0.5) * cell, y = bb.m_min.y + (j + 0.5) * cell;
                             const double a = ((t[1].y - t[2].y) * (x - t[2].x) + (t[2].x - t[1].x) * (y - t[2].y)) / den;
                             const double b = ((t[2].y - t[0].y) * (x - t[2].x) + (t[0].x - t[2].x) * (y - t[2].y)) / den;
                             if (a < 0 || b < 0 || a + b > 1) continue;
                             put(size_t(j) * size_t(nx) + size_t(i), a * t[0].z + b * t[1].z + (1 - a - b) * t[2].z);
                         }
                 }
             };
             bool sloping = false;
             for (const Face* f : up)
                 if (slopeOf(*f) >= 5) sloping = true, cells(*f, [&](size_t c, double z) { top[c] = std::max(top[c], z); });
             double s = 0, w = 0;
             for (const Face* f : up) {
                 const double slope = slopeOf(*f);
                 double share = 1;
                 if (sloping && slope < 5) {
                     long long open = 0, covered = 0;
                     cells(*f, [&](size_t c, double z) { (top[c] > z + 0.1 * A.m ? covered : open) += 1; });
                     if (open + covered > 0) share = double(open) / double(open + covered);
                 }
                 s += f->area * share * slope, w += f->area * share;
             }
             if (!(w > 0)) return why = "no roof", false;
             v = s / w;
             return true;
         }},
        {"roof_folds", "how many differently facing sloped roof planes (5 to 80 degrees; each at least 3 % of the sloped roof)", "count",
         [](Analysis& A, double& v, std::string&) {
             std::vector<std::pair<ON_3dVector, double>> groups;
             double total = 0;
             for (const Face& f : A.faces) {
                 if (A.b->parts[size_t(f.part)].part != "roof" || f.n.z <= 0) continue;
                 const double slope = std::acos(std::clamp(f.n.z, -1.0, 1.0)) * 180 / ON_PI;
                 if (slope < 5 || slope > 80) continue;
                 total += f.area;
                 bool put = false;
                 for (auto& [n, a] : groups)
                     if (n * f.n > std::cos(12 * ON_PI / 180)) {
                         a += f.area, put = true;
                         break;
                     }
                 if (!put) groups.push_back({f.n, f.area});
             }
             v = 0;
             for (const auto& g : groups) v += g.second >= 0.03 * total ? 1 : 0;
             return true;
         }},
        {"eave_overhang", "how far the roof reaches past the walls, the mean of the four sides (metres)", "m",
         [](Analysis& A, double& v, std::string& why) {
             const ON_BoundingBox roof = planBoxOf(A, [](const Shell& s) { return s.name == "roof"; });
             const ON_BoundingBox walls = planBoxOf(A, [](const Shell& s) { return enclosing(s); });
             if (!roof.IsValid()) return why = "no roof", false;
             if (!walls.IsValid()) return why = "no walls", false;
             v = (std::max(0.0, walls.m_min.x - roof.m_min.x) + std::max(0.0, roof.m_max.x - walls.m_max.x) + std::max(0.0, walls.m_min.y - roof.m_min.y) +
                  std::max(0.0, roof.m_max.y - walls.m_max.y)) /
                 4 / A.m;
             return true;
         }},
        // 2026-12-23: the window share of the building's own elevations, not its glass over the sides of the mass it
        // was made from. A style that makes less of the mass (a tower and a wing on a slab, a court, an open ground
        // floor) read low however much glass it had (Arne Jacobsen: 0.27 on a 30 x 18 x 12 slab, built 0.5), and 26
        // styles failed their own window share. With no wall and no glass, the mass's sides as before.
        {"window_ratio", "the window share of the building's elevations: seen level from its four sides, glass against walls and floor edges (what stands nearest counts)", "share",
         [](Analysis& A, double& v, std::string& why) {
             const Elevations e = elevations(A);
             if (e.window + e.solid > 0) return v = e.window / (e.window + e.solid), true;
             double g = 0;
             for (const Shell* s : panes(A)) g += paneArea(*s);
             if (!(A.facadeArea > 0)) return why = "no facade", false;
             v = std::clamp(g / A.facadeArea, 0.0, 1.0);
             return true;
         }},
        {"lattice_share", "the share of the facade screened by thin sticks (members at most 0.3 m across, fins, slats, a lattice), on a 0.4 m grid", "share",
         [](Analysis& A, double& v, std::string& why) {
             if (!A.massBox.IsValid()) return why = "no mass", false;
             const ON_3dPoint lo = A.massBox.m_min, hi = A.massBox.m_max;
             const double cell = 0.4 * A.m;
             const int nz = std::max(1, int(std::ceil((hi.z - lo.z) / cell)));
             struct Side {
                 ON_2dPoint a;
                 ON_2dVector u;
                 double len;
                 std::vector<char> on;
                 int ns;
             };
             std::vector<Side> sides;
             const ON_2dPoint c[4] = {ON_2dPoint(lo.x, lo.y), ON_2dPoint(hi.x, lo.y), ON_2dPoint(hi.x, hi.y), ON_2dPoint(lo.x, hi.y)};
             for (int k = 0; k < 4; ++k) {
                 Side s;
                 s.a = c[k];
                 ON_2dVector d = c[(k + 1) % 4] - c[k];
                 s.len = d.Length();
                 if (!(s.len > 0)) continue;
                 s.u = d / s.len;
                 s.ns = std::max(1, int(std::ceil(s.len / cell)));
                 s.on.assign(size_t(s.ns * nz), 0);
                 sides.push_back(std::move(s));
             }
             for (const Shell& sh : A.shells) {
                 if (!sh.stick || sh.name == "glass" || sh.name == "slab" || sh.name == "roof") continue;
                 const ON_2dPoint mid((sh.box.m_min.x + sh.box.m_max.x) / 2, (sh.box.m_min.y + sh.box.m_max.y) / 2);
                 Side* best = nullptr;
                 double bd = 1e300;
                 for (Side& s : sides) {
                     const double dd = segDistance(mid, {s.a, s.a + s.len * s.u});
                     if (dd < bd) bd = dd, best = &s;
                 }
                 if (!best) continue;
                 double s0 = 1e300, s1 = -1e300;
                 for (const ON_3dPoint& p : sh.points) {
                     const double t = (ON_2dPoint(p.x, p.y) - best->a) * best->u;
                     s0 = std::min(s0, t), s1 = std::max(s1, t);
                 }
                 const int i0 = std::max(0, int(std::floor(s0 / cell))), i1 = std::min(best->ns - 1, int(std::floor(s1 / cell)));
                 const int k0 = std::max(0, int(std::floor((sh.box.m_min.z - lo.z) / cell))), k1 = std::min(nz - 1, int(std::floor((sh.box.m_max.z - lo.z) / cell)));
                 for (int k = k0; k <= k1; ++k)
                     for (int i = i0; i <= i1; ++i) best->on[size_t(k * best->ns + i)] = 1;
             }
             double on = 0, all = 0;
             for (const Side& s : sides) {
                 all += double(s.on.size());
                 on += double(std::count(s.on.begin(), s.on.end(), 1));
             }
             v = all > 0 ? on / all : 0;
             return true;
         }},
        {"pilotis", "the share of the mass's outline left open 1.5 m above the ground (no wall or glass within 1 m of it): a ground storey on columns", "share",
         [](Analysis& A, double& v, std::string& why) {
             if (!A.massBox.IsValid()) return why = "no mass", false;
             const double z = A.z0 + std::min(1.5 * A.m, 0.5 * (A.z1 - A.z0));
             std::vector<Seg> walls;
             for (const Face& f : A.faces) {
                 const Shell& s = A.shells[size_t(f.shell)];
                 if (!enclosing(s) || !f.box.IsValid() || f.box.m_min.z > z || f.box.m_max.z < z) continue;
                 if (f.planar) {
                     if (std::fabs(f.n.z) > 0.3) continue;
                     const ON_2dVector h(-f.n.y, f.n.x);
                     double t0 = 1e300, t1 = -1e300;
                     ON_2dPoint p0, p1;
                     for (const ON_3dPoint& p : f.loops.empty() ? std::vector<ON_3dPoint>{} : f.loops.front()) {
                         const double t = p.x * h.x + p.y * h.y;
                         if (t < t0) t0 = t, p0 = ON_2dPoint(p.x, p.y);
                         if (t > t1) t1 = t, p1 = ON_2dPoint(p.x, p.y);
                     }
                     if (t1 > t0) walls.push_back({p0, p1});
                 } else {
                     for (const Tri& t : f.tris) {
                         ON_3dPoint hit[2];
                         int n = 0;
                         for (int k = 0; k < 3 && n < 2; ++k) {
                             const ON_3dPoint &p = t[size_t(k)], &q = t[size_t((k + 1) % 3)];
                             if ((p.z - z) * (q.z - z) < 0) hit[n++] = p + (z - p.z) / (q.z - p.z) * (q - p);
                         }
                         if (n == 2) walls.push_back({ON_2dPoint(hit[0].x, hit[0].y), ON_2dPoint(hit[1].x, hit[1].y)});
                     }
                 }
             }
             int total = 0, open = 0;
             for (const Seg& s : A.outline(z)) {
                 const double l = s.a.DistanceTo(s.b);
                 const int n = std::max(1, int(std::ceil(l / (0.5 * A.m))));
                 for (int k = 0; k < n; ++k) {
                     const ON_2dPoint p = s.a + ((k + 0.5) / n) * (s.b - s.a);
                     ++total;
                     bool near = false;
                     for (const Seg& w : walls)
                         if (segDistance(p, w) <= 1.0 * A.m) {
                             near = true;
                             break;
                         }
                     open += near ? 0 : 1;
                 }
             }
             if (!total) return why = "no outline", false;
             v = double(open) / total;
             return true;
         }},
        {"arched_openings", "card 74G: the share of the walls' window and door holes whose head is an arch (round, segmental or pointed) rather than a flat lintel", "share",
         [](Analysis& A, double& v, std::string& why) {
             if (A.holes.empty()) return why = "no holes in the walls", false;
             int n = 0;
             for (const Hole& h : A.holes) n += h.arched ? 1 : 0;
             v = double(n) / double(A.holes.size());
             return true;
         }},
        {"pointed_openings", "card 74G: the share of the walls' window and door holes whose head is a pointed arch (two arcs meeting in a point)", "share",
         [](Analysis& A, double& v, std::string& why) {
             if (A.holes.empty()) return why = "no holes in the walls", false;
             int n = 0;
             for (const Hole& h : A.holes) n += h.pointed ? 1 : 0;
             v = double(n) / double(A.holes.size());
             return true;
         }},
        {"round_openings", "round holes in the walls (circles and arcs of 0.4 m radius or more on the walls' edges, each hole once; card 74G: windows and doors under a round arch too)", "count",
         [](Analysis& A, double& v, std::string&) {
             std::vector<Arc> holes;
             for (const Arc& a : A.arcs) {
                 bool same = false;
                 for (const Arc& h : holes)
                     if (std::fabs(a.radius - h.radius) <= 0.2 * h.radius && std::hypot(a.centre.x - h.centre.x, a.centre.y - h.centre.y) <= std::max(1.0 * A.m, h.radius) &&
                         std::fabs(a.centre.z - h.centre.z) <= 0.5 * h.radius) {
                         same = true;
                         break;
                     }
                 if (!same) holes.push_back(a);
             }
             // Card 74G: a window or door under a round arch (0.4 m radius or more) is a round opening too.
             int archedRound = 0;
             for (const Hole& h : A.holes) archedRound += h.arched && !h.pointed && h.width >= 0.8 * A.m ? 1 : 0;
             v = double(holes.size() + size_t(archedRound));
             return true;
         }},
        {"wall_thickness", "the walls' typical thickness (metres, the median by volume; a flat wall piece across its plan, a curved one twice its volume over its area)", "m",
         [](Analysis& A, double& v, std::string& why) {
             std::vector<std::pair<double, double>> t;
             for (const Shell& s : A.shells) {
                 if (s.name != "wall" || s.column || s.stick || s.band || !s.closed || !(s.volume > 0) || !(s.area > 0)) continue;
                 bool flat = true;
                 for (int fi : s.faces) flat = flat && A.faces[size_t(fi)].planar;
                 t.push_back({flat && s.thick <= 2 ? s.thick : 2 * s.volume / s.area / A.m, s.volume});
             }
             if (t.empty()) return why = "no closed wall pieces", false;
             v = weightedMedian(t);
             return true;
         }},
        {"window_tall", "how tall the panes are: height over width, the median by area", "ratio",
         [](Analysis& A, double& v, std::string& why) {
             std::vector<std::pair<double, double>> t;
             for (const Shell* s : panes(A))
                 if (s->length > 0) t.push_back({s->height / s->length, paneArea(*s)});
             if (t.empty()) return why = "no glass", false;
             v = weightedMedian(t);
             return true;
         }},
        {"window_wide", "how wide the windows are: width over height of each band of window (panes side by side with only mullions between), the median by "
                        "glass area (a long horizontal window 3 or more)", "ratio",
         [](Analysis& A, double& v, std::string& why) {
             std::vector<std::pair<double, double>> t;
             for (const WindowBand& b : windowBands(A)) t.push_back({b.length / b.height, b.area});
             if (t.empty()) return why = "no glass", false;
             v = weightedMedian(t);
             return true;
         }},
        {"slit_share", "the share of the glass in slits: panes four or more times as long one way as the other", "share",
         [](Analysis& A, double& v, std::string& why) {
             double all = 0, slit = 0;
             for (const Shell* s : panes(A)) {
                 const double a = paneArea(*s);
                 all += a;
                 if (s->length > 0 && s->height > 0 && std::max(s->length / s->height, s->height / s->length) >= 4) slit += a;
             }
             if (!(all > 0)) return why = "no glass", false;
             v = slit / all;
             return true;
         }},
        {"opening_variety", "how much the panes differ in size (the spread of their areas over the mean; 0 all alike)", "ratio",
         [](Analysis& A, double& v, std::string& why) {
             std::vector<double> a;
             for (const Shell* s : panes(A)) a.push_back(paneArea(*s));
             if (a.size() < 2) return why = "fewer than two panes", false;
             const double mean = std::accumulate(a.begin(), a.end(), 0.0) / double(a.size());
             double var = 0;
             for (double x : a) var += (x - mean) * (x - mean);
             v = mean > 0 ? std::sqrt(var / double(a.size())) / mean : 0;
             return true;
         }},
        {"opening_density", "panes per 100 square metres of facade", "count",
         [](Analysis& A, double& v, std::string& why) {
             if (!(A.facadeArea > 0)) return why = "no facade", false;
             v = double(panes(A).size()) / (A.facadeArea / (A.m * A.m)) * 100;
             return true;
         }},
        {"cantilever", "how far upper floors reach out past the ground storey's walls and columns (metres)", "m",
         [](Analysis& A, double& v, std::string& why) {
             const double zg = A.z0 + 2.0 * A.m;
             const ON_BoundingBox ground = planBoxOf(A, [&](const Shell& s) { return (s.name == "wall" || s.name == "glass" || s.name == "frame") && !s.band && s.box.m_min.z < zg; });
             if (!ground.IsValid()) return why = "nothing stands on the ground", false;
             v = 0;
             for (const Shell& s : A.shells)
                 if (s.name == "slab" && s.box.m_min.z > A.z0 + 2.5 * A.m)
                     for (const ON_3dPoint& p : s.points) v = std::max(v, beyondBox(ground, p.x, p.y) / A.m);
             return true;
         }},
        {"curved_share", "the share of the facade (walls and glass) that is curved", "share",
         [](Analysis& A, double& v, std::string& why) {
             double all = 0, curved = 0;
             for (const Face& f : A.faces) {
                 if (!enclosing(A.shells[size_t(f.shell)]) || std::fabs(f.n.z) >= 0.7) continue;
                 all += f.area;
                 if (!f.planar) curved += f.area;
             }
             if (!(all > 0)) return why = "no facade", false;
             v = curved / all;
             return true;
         }},
        {"tilted_share", "the share of the facade leaning more than 5 degrees off upright", "share",
         [](Analysis& A, double& v, std::string& why) {
             double all = 0, tilt = 0;
             for (const Face& f : A.faces) {
                 if (!enclosing(A.shells[size_t(f.shell)]) || std::fabs(f.n.z) >= 0.7) continue;
                 all += f.area;
                 if (std::fabs(f.n.z) > 0.087) tilt += f.area;
             }
             if (!(all > 0)) return why = "no facade", false;
             v = tilt / all;
             return true;
         }},
        {"skew_share", "the share of the flat upright facade turned more than 8 degrees off the mass's axes", "share",
         [](Analysis& A, double& v, std::string& why) {
             double all = 0, skew = 0;
             for (const Face& f : A.faces) {
                 if (!enclosing(A.shells[size_t(f.shell)]) || !f.planar || std::fabs(f.n.z) > 0.087) continue;
                 all += f.area;
                 double a = std::fmod(std::atan2(f.n.y, f.n.x) * 180 / ON_PI + 360, 90.0);
                 if (std::min(a, 90 - a) > 8) skew += f.area;
             }
             if (!(all > 0)) return why = "no upright facade", false;
             v = skew / all;
             return true;
         }},
        {"court_share", "open courts: the plan left open to the sky inside the roofs and upper floors, over the plan they cover with it", "share",
         [](Analysis& A, double& v, std::string& why) {
             if (!A.massBox.IsValid()) return why = "no mass", false;
             // Card 65F: as the plan view finds the courts (a free-standing wall closes one as a roof does).
             const PlanView& pv = viewOf(A);
             double court = 0;
             for (double c : pv.courtArea) court += c;
             const double covered = pv.coveredArea;
             if (!(covered > 0)) return why = "no roof or upper floor", false;
             v = court / (covered + court);
             return true;
         }},
        {"wall_over_roof", "how high walls rise above the roof next to them (metres): gable walls stepped up over the roof", "m",
         [](Analysis& A, double& v, std::string& why) {
             if (!A.massBox.IsValid()) return why = "no mass", false;
             const Grid g = gridOf(A);
             std::vector<double> top(size_t(g.nx * g.ny), -1e300);
             bool any = false;
             for (const Face& f : A.faces) {
                 if (A.b->parts[size_t(f.part)].part != "roof" || f.n.z <= 0.1) continue;
                 rasterFace(g, f, [&](int c, double z) { top[size_t(c)] = std::max(top[size_t(c)], z), any = true; });
             }
             if (!any) return why = "no roof", false;
             v = 0;
             for (const Shell& s : A.shells) {
                 if (s.name != "wall" || s.column || s.stick || s.band) continue;
                 const int i0 = std::max(0, int((s.box.m_min.x - A.m - g.x0) / g.cell)), i1 = std::min(g.nx - 1, int((s.box.m_max.x + A.m - g.x0) / g.cell));
                 const int j0 = std::max(0, int((s.box.m_min.y - A.m - g.y0) / g.cell)), j1 = std::min(g.ny - 1, int((s.box.m_max.y + A.m - g.y0) / g.cell));
                 double roofZ = -1e300;
                 for (int j = j0; j <= j1; ++j)
                     for (int i = i0; i <= i1; ++i) roofZ = std::max(roofZ, top[size_t(g.at(i, j))]);
                 if (roofZ > -1e299) v = std::max(v, (s.box.m_max.z - roofZ) / A.m);
             }
             return true;
         }},
        {"columns", "free-standing columns and posts (upright, at most 1.2 m across, 3 times as tall)", "count",
         [](Analysis& A, double& v, std::string&) {
             v = 0;
             for (const Shell& s : A.shells) v += s.column ? 1 : 0;
             return true;
         }},
        // Card 74C4: the site elements and open sides.
        {"site_share", "the ground the site elements cover seen from above (pools, paths, sunken rings, walls) over the building's footprint", "share",
         [](Analysis& A, double& v, std::string& why) {
             ON_BoundingBox sb;
             for (const Shell& s : A.shells)
                 if (s.name == "site" && s.box.IsValid()) sb.Union(s.box);
             if (!sb.IsValid()) return why = "no site elements", false;
             Grid g;
             const double w = sb.m_max.x - sb.m_min.x, d = sb.m_max.y - sb.m_min.y;
             g.cell = std::max(0.25 * A.m, std::max(w, d) / 400);
             g.x0 = sb.m_min.x - g.cell, g.y0 = sb.m_min.y - g.cell;
             g.nx = int(std::ceil(w / g.cell)) + 2, g.ny = int(std::ceil(d / g.cell)) + 2;
             std::vector<char> cov(size_t(g.nx * g.ny), 0);
             for (const Face& f : A.faces)
                 if (A.b->parts[size_t(f.part)].part == "site" && std::fabs(f.n.z) >= 0.3) rasterFace(g, f, [&](int c, double) { cov[size_t(c)] = 1; });
             const double site = double(std::count(cov.begin(), cov.end(), 1)) * (g.cell / A.m) * (g.cell / A.m);
             double foot = viewOf(A).coveredArea;
             if (!(foot > 0) && A.massBox.IsValid()) foot = (A.massBox.m_max.x - A.massBox.m_min.x) * (A.massBox.m_max.y - A.massBox.m_min.y) / (A.m * A.m);
             if (!(foot > 0)) return why = "no footprint", false;
             v = site / foot;
             return true;
         }},
        {"path_length", "the longest site path's length (metres)", "m",
         [](Analysis& A, double& v, std::string& why) {
             v = 0;
             for (const Shell& s : A.shells) {
                 if (s.name != "site") continue;
                 const std::string& k = A.b->parts[size_t(s.part)].kind;
                 // a path's slab, or (read from a document, no kinds) a long slab at least a metre wide
                 if (k == "site_path" || (k.empty() && s.thick >= 1.0 && s.length >= 3 * s.thick && s.height <= 4.5)) v = std::max(v, s.length);
             }
             if (!(v > 0)) return why = "no site path", false;
             return true;
         }},
        {"open_sides", "sides of the building with no enclosure (no wall or glass along them at eye height: columns, posts and rails only)", "count",
         [](Analysis& A, double& v, std::string& why) {
             if (!A.massBox.IsValid()) return why = "no mass", false;
             std::vector<ON_2dPoint> pts;
             for (const Tri& t : A.massTris)
                 for (const ON_3dPoint& p : t) pts.push_back(ON_2dPoint(p.x, p.y));
             if (pts.empty())
                 for (int c = 0; c < 4; ++c) pts.push_back(ON_2dPoint(c & 1 ? A.massBox.m_max.x : A.massBox.m_min.x, c & 2 ? A.massBox.m_max.y : A.massBox.m_min.y));
             const dn::urban::Obb b = dn::urban::orientedBox(pts);
             const ON_2dVector u = b.u, w(-b.u.y, b.u.x);
             const double z = A.z0 + std::min(1.6 * A.m, 0.5 * (A.z1 - A.z0));
             std::vector<const Face*> walls;
             for (const Shell& s : A.shells)
                 if (enclosing(s))
                     for (int fi : s.faces)
                         if (std::fabs(A.faces[size_t(fi)].n.z) < 0.3 && A.faces[size_t(fi)].box.IsValid()) walls.push_back(&A.faces[size_t(fi)]);
             const double band = 0.6 * A.m;
             v = 0;
             for (int k = 0; k < 4; ++k) {
                 const ON_2dVector n = k == 0 ? u : k == 1 ? -u : k == 2 ? w : -w, t(-n.y, n.x);
                 const double dist = k < 2 ? b.hu : b.hv, half = k < 2 ? b.hv : b.hu;
                 const int ns = std::max(4, int(2 * half / (0.5 * A.m)));
                 int covered = 0;
                 for (int i = 0; i < ns; ++i) {
                     const ON_2dPoint p = b.c + n * (dist - 0.4 * A.m) + t * (-half + 2 * half * (i + 0.5) / ns);
                     for (const Face* f : walls)
                         if (p.x >= f->box.m_min.x - band && p.x <= f->box.m_max.x + band && p.y >= f->box.m_min.y - band && p.y <= f->box.m_max.y + band &&
                             z >= f->box.m_min.z && z <= f->box.m_max.z) {
                             ++covered;
                             break;
                         }
                 }
                 if (covered < 0.25 * ns) v += 1;
             }
             return true;
         }},
        // Card 74C7: the columns' kinds.
        {"capital_span", "the columns' heads (a flare, a canopy, arms, arches) across, over the spacing to the nearest column: the median (a plain column about 0.05, a mushroom 0.3-0.5, touching umbrellas 1)", "share",
         [](Analysis& A, double& v, std::string& why) {
             std::vector<double> sh;
             std::vector<bool> shaped;
             columnHeads(A, sh, shaped);
             if (sh.empty()) return why = "no columns (two at least)", false;
             std::sort(sh.begin(), sh.end());
             v = sh[sh.size() / 2];
             return true;
         }},
        {"shaped_columns", "the share of the columns whose head opens out (at least 2.5 times the shaft across: flared, umbrella, branching, arched)", "share",
         [](Analysis& A, double& v, std::string& why) {
             std::vector<double> sh;
             std::vector<bool> shaped;
             columnHeads(A, sh, shaped);
             if (sh.empty()) return why = "no columns (two at least)", false;
             v = double(std::count(shaped.begin(), shaped.end(), true)) / double(shaped.size());
             return true;
         }},
        {"plinth_height", "how high the walls start above the mass's foot (metres): a base or podium", "m",
         [](Analysis& A, double& v, std::string& why) {
             double z = 1e300;
             for (const Shell& s : A.shells)
                 // card 74D: posts (a thin upright stick, a column, a short pier under a deck: nothing in plan longer
                 // than 1.2 m) carry the walls; they are not where the walls start
                 if ((s.name == "wall" || s.name == "glass") && !s.band && !s.stick && !s.column && s.box.IsValid() &&
                     !(s.name == "wall" && s.length > 0 && s.length <= 1.2 && s.thick <= 1.2))
                     z = std::min(z, s.box.m_min.z);
             if (z > 1e299) return why = "no walls", false;
             v = std::max(0.0, (z - A.z0) / A.m);
             return true;
         }},
        {"terraces", "how many times a floor is smaller than the one below (by 10 % or more): setbacks and terraces", "count",
         [](Analysis& A, double& v, std::string& why) {
             const auto levels = slabLevels(A);
             if (levels.empty()) return why = "no slabs", false;
             v = 0;
             for (size_t i = 1; i < levels.size(); ++i) v += levels[i].second < 0.9 * levels[i - 1].second ? 1 : 0;
             return true;
         }},
        {"storeys", "storeys: the levels of slab (a metre and a half apart or more) less the roof's", "count",
         [](Analysis& A, double& v, std::string& why) {
             const auto levels = slabLevels(A);
             if (levels.empty()) return why = "no slabs", false;
             // Card 65C: the top slab is the roof's only under a flat roof; a pitched roof rising well over it (more
             // than 1.5 m) stands on the top storey's ceiling, which is no storey of its own to take away.
             double roofTop = -1e300;
             for (const Shell& s : A.shells)
                 if (s.name == "roof" && s.box.IsValid()) roofTop = std::max(roofTop, s.box.m_max.z);
             const bool pitched = roofTop > levels.back().first + 1.5 * A.m;
             v = double(std::max<size_t>(1, pitched ? levels.size() : levels.size() - 1));
             return true;
         }},
        {"reveal_depth", "how deep the panes sit behind the mass's face (metres, the median by area)", "m",
         [](Analysis& A, double& v, std::string& why) {
             std::vector<std::pair<double, double>> t;
             for (const Shell* s : panes(A)) {
                 const ON_3dPoint c = s->box.Center();
                 double d = 1e300;
                 for (const Seg& sg : A.outline(c.z)) d = std::min(d, segDistance(ON_2dPoint(c.x, c.y), sg));
                 if (d < 1e299) t.push_back({d / A.m, paneArea(*s)});
             }
             if (t.empty()) return why = "no glass", false;
             v = weightedMedian(t);
             return true;
         }},
    };
    return t;
}

std::once_flag g_registered;

void registerExtra(const Extra& e)
{
    const ViewMeasure fn = e.fn;
    const PartsMeasure parts = e.parts;
    dn::form::registerMeasure({e.name, e.what + " [architecture]", e.unit, [fn, parts](const FitShape& s, double& v, std::string& why) {
                                   Analysis* A = analysisOf(s, why);
                                   if (!A) return false;
                                   if (parts) return A->b ? parts(*A->b, v, why) : (why = "no building", false);
                                   return fn(viewOf(*A), v, why);
                               }});
}

}  // namespace

void addMeasure(const std::string& name, const std::string& what, const std::string& unit, ViewMeasure fn)
{
    std::lock_guard<std::mutex> lock(extrasMutex());
    for (Extra& e : extras())
        if (e.name == name) {
            e.what = what, e.unit = unit, e.fn = std::move(fn);
            registerExtra(e);
            return;
        }
    extras().push_back({name, what, unit, std::move(fn), {}});
    registerExtra(extras().back());
}

void addPartsMeasure(const std::string& name, const std::string& what, const std::string& unit, PartsMeasure fn)
{
    std::lock_guard<std::mutex> lock(extrasMutex());
    for (Extra& e : extras())
        if (e.name == name) {
            e.what = what, e.unit = unit, e.fn = nullptr, e.parts = std::move(fn);
            registerExtra(e);
            return;
        }
    extras().push_back({name, what, unit, nullptr, std::move(fn)});
    registerExtra(extras().back());
}

void registerMeasures()
{
    std::call_once(g_registered, [] {
        for (const ArchMeasure& a : table()) {
            const std::string name = a.name;
            const Fn fn = a.fn;
            dn::form::registerMeasure({name, std::string(a.what) + " [architecture]", a.unit, [fn](const FitShape& s, double& v, std::string& why) {
                                           Analysis* A = analysisOf(s, why);
                                           return A ? fn(*A, v, why) : false;
                                       }});
        }
    });
}

namespace {
[[maybe_unused]] const bool kRegistered = (registerMeasures(), true);
}  // namespace

std::vector<std::string> measureNames()
{
    std::vector<std::string> out;
    for (const ArchMeasure& a : table()) out.push_back(a.name);
    std::lock_guard<std::mutex> lock(extrasMutex());
    for (const Extra& e : extras()) out.push_back(e.name);  // card 65C
    return out;
}

namespace {

// The geometry the shared check looks at (the first mass, else the first part) and the analysis in its slot.
const ON_Geometry* anchorOf(const Building& b)
{
    for (const auto& g : b.masses)
        if (g) return g.get();
    for (const Part& p : b.parts)
        if (p.geometry) return p.geometry.get();
    return nullptr;
}

}  // namespace

dn::form::FitResult fit(const Building& b, const Json& style)
{
    registerMeasures();
    const ON_Geometry* g = anchorOf(b);
    if (!g) {
        dn::form::FitResult r;
        r.style = style.str("id", "own");
        r.error = "no building to measure";
        return r;
    }
    return dn::form::styleFit(*g, style, b.tol, [&](const FitShape& s) {
        auto a = std::make_shared<Analysis>();
        readBuilding(b, *a);
        s.slot(kSlot) = a;
    });
}

std::vector<std::pair<std::string, double>> measureAll(const Building& b)
{
    registerMeasures();
    std::vector<std::pair<std::string, double>> out;
    const ON_Geometry* g = anchorOf(b);
    if (!g) return out;
    Analysis A;
    readBuilding(b, A);
    for (const ArchMeasure& m : table()) {
        double v = 0;
        std::string why;
        if (m.fn(A, v, why)) out.push_back({m.name, v});
    }
    std::vector<Extra> more;
    {
        std::lock_guard<std::mutex> lock(extrasMutex());
        more = extras();
    }
    for (const Extra& e : more) {  // card 65C
        double v = 0;
        std::string why;
        if (e.parts ? (A.b && e.parts(*A.b, v, why)) : e.fn(viewOf(A), v, why)) out.push_back({e.name, v});
    }
    return out;
}

std::string partOfLayer(const std::string& layerName)
{
    std::string last = layerName;
    if (const size_t p = last.rfind("::"); p != std::string::npos) last = last.substr(p + 2);
    static const std::map<std::string, std::string> parts = {{"Slabs", "slab"},       {"Walls", "wall"},   {"Glass", "glass"},       {"Frames", "frame"},
                                                             {"Balconies", "balcony"}, {"Canopies", "canopy"}, {"Roof", "roof"},     {"Cores", "core"},
                                                             {"Floors", "floor"},     {"Partitions", "partition"}, {"Stairs", "stair"}, {"Units", "unit"},
                                                             {"Site", "site"}};  // card 74C4
    const auto it = parts.find(last);
    return it == parts.end() ? std::string() : it->second;
}

std::vector<std::pair<std::string, Building>> fromDocument(const Document& doc, const std::vector<const Object*>& objs)
{
    std::map<std::string, Building> by;
    std::vector<std::string> order;
    std::vector<std::shared_ptr<const ON_Geometry>> masses;
    const double m = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    static const std::regex kName(R"(^\s*(Building\s+\d+)\s*/)");
    for (const Object* o : objs) {
        if (!o || !o->geometry) continue;
        std::string layer;
        if (o->layer >= 0 && size_t(o->layer) < doc.layers().size()) {
            const dn::Layer& L = doc.layers()[size_t(o->layer)];
            layer = L.name;
            if (L.parent >= 0 && size_t(L.parent) < doc.layers().size()) layer = doc.layers()[size_t(L.parent)].name + "::" + layer;
        }
        const std::string part = partOfLayer(layer);
        // Card 65C: a mass ArchStyle Typology=Regroup laid out again is kept on its own layer for reference; the building
        // stands on the new masses, not on it.
        if (part.empty() && layer == kOriginalMassLayer) continue;
        if (part.empty()) {
            const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
            const ON_Extrusion* e = ON_Extrusion::Cast(o->geometry.get());
            if ((b && b->IsSolid()) || (e && e->IsSolid())) masses.push_back(o->geometry);
            continue;
        }
        std::smatch mt;
        const std::string label = std::regex_search(o->name, mt, kName) ? mt[1].str() : std::string("building");
        if (!by.count(label)) order.push_back(label);
        Building& B = by[label];
        B.metre = m;
        B.tol = doc.absoluteTolerance();
        Part p;
        p.geometry = o->geometry;
        p.part = part;
        p.id = (long long)o->id;
        // Card 74C6: the piece's kind from its name ("Building 1 / RF / roof plane": the last part, when it is not just the
        // part's own name), so measures that read kinds (a roof plane, a walkway) work on a building read from a model.
        if (const size_t sl = o->name.rfind(" / "); sl != std::string::npos) {
            const std::string k = o->name.substr(sl + 3);
            if (k != part && k != "building") p.kind = k;
        }
        B.parts.push_back(std::move(p));
    }
    // No mass among the objects: ArchStyle and Building Rules hide the masses they build on, and a check with no ids
    // (or with the pieces' ids) reads only what shows. Without the mass every measure that compares the building with it
    // (walls running past it, the court cut into it, what hangs over it) read the pieces' own box and found nothing
    // beyond it. So the hidden closed solids that lie where the pieces are, and are of their size, are taken.
    if (masses.empty() && !by.empty()) {
        ON_BoundingBox all;
        for (const auto& [label, B] : by)
            for (const Part& p : B.parts) {
                ON_BoundingBox bb;
                if (p.geometry && p.geometry->GetBoundingBox(bb, false) && bb.IsValid()) all.Union(bb);
            }
        if (all.IsValid()) {
            const double reach = 0.05 * all.Diagonal().Length();
            ON_BoundingBox roomy = all;
            roomy.m_min -= ON_3dVector(reach, reach, reach), roomy.m_max += ON_3dVector(reach, reach, reach);
            for (const Object& o : doc.objects()) {
                if (!o.geometry || !o.hidden || o.reference) continue;
                std::string layer;
                if (o.layer >= 0 && size_t(o.layer) < doc.layers().size()) layer = doc.layers()[size_t(o.layer)].name;
                if (!partOfLayer(layer).empty() || layer == kOriginalMassLayer) continue;
                const ON_Brep* b = ON_Brep::Cast(o.geometry.get());
                const ON_Extrusion* e = ON_Extrusion::Cast(o.geometry.get());
                if (!((b && b->IsSolid()) || (e && e->IsSolid()))) continue;
                ON_BoundingBox bb;
                if (!o.geometry->GetBoundingBox(bb, false) || !bb.IsValid()) continue;
                if (!roomy.Includes(bb) || bb.Diagonal().Length() < 0.3 * all.Diagonal().Length()) continue;
                masses.push_back(o.geometry);
            }
        }
    }
    std::vector<std::pair<std::string, Building>> out;
    for (const std::string& l : order) {
        Building B = std::move(by[l]);
        B.masses = masses;
        out.push_back({l, std::move(B)});
    }
    return out;
}

}  // namespace dn::arch::fit
