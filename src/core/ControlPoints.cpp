// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ControlPoints.h"

#include "core/DimPoints.h"
#include "core/UndoEditMore.h"
#include "core/SoftTransform.h"
#include "core/SubDMirrorEdit.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

#include "core/Document.h"
#include "core/MoveEdge.h"
#include "core/OffsetSrf.h"
#include "core/SurfaceTools.h"
#include "core/SubD.h"
#include "core/SubDMirrorEdit.h"

namespace dn {

namespace {

// The NURBS form of a curve that is not a line, polyline or NURBS curve already.
std::unique_ptr<ON_NurbsCurve> nurbsForm(const ON_Curve& c)
{
    auto n = std::make_unique<ON_NurbsCurve>();
    if (!c.GetNurbForm(*n)) return nullptr;
    return n;
}

// A periodic NURBS curve repeats its first `degree` control points at the end, and a closed clamped one
// (a circle's NURBS form) repeats its first at the end: only the distinct ones are shown.
int distinctCVCount(const ON_NurbsCurve& n)
{
    if (n.IsPeriodic()) return n.CVCount() - n.Degree();
    if (n.IsClosed() && n.CVCount() > 2) {
        ON_3dPoint a, b;
        n.GetCV(0, a);
        n.GetCV(n.CVCount() - 1, b);
        if (a.DistanceTo(b) <= 1e-12 * (1 + a.MaximumCoordinate()) && std::abs(n.Weight(0) - n.Weight(n.CVCount() - 1)) <= 1e-12)
            return n.CVCount() - 1;
    }
    return n.CVCount();
}

std::vector<ON_3dPoint> cvs(const ON_NurbsCurve& n)
{
    std::vector<ON_3dPoint> out;
    for (int i = 0; i < distinctCVCount(n); ++i) {
        ON_3dPoint p;
        n.GetCV(i, p);
        out.push_back(p);
    }
    return out;
}

bool setCVs(ON_NurbsCurve& n, const std::vector<ON_3dPoint>& points)
{
    const int distinct = distinctCVCount(n);
    if (int(points.size()) != distinct) return false;
    for (int i = 0; i < n.CVCount(); ++i) {
        const ON_3dPoint& p = points[size_t(i % distinct)];  // a periodic curve's repeated points follow
        const double w = n.Weight(i);
        if (n.IsRational()) n.SetCV(i, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
        else n.SetCV(i, p);
    }
    return true;
}

// A surface's control net: every control point's place in the list of points shown.
struct SurfaceNet {
    ON_NurbsSurface s;
    std::vector<int> index;  // for (i, j): index[i + j * nu]
    int count = 0;
    int nu() const { return s.CVCount(0); }
    int nv() const { return s.CVCount(1); }
    ON_3dPoint cv(int i, int j) const
    {
        ON_3dPoint p;
        s.GetCV(i, j, p);
        return p;
    }
};

thread_local std::string tNotMovedWhy;

// A solid whose corners are its control points (SolidPtOn).
const ON_Brep* cornerSolid(const ON_Geometry& g)
{
    const auto* b = ON_Brep::Cast(&g);
    return b && b->m_F.Count() > 1 && flatSolid(*b, 0.001) ? b : nullptr;
}

const ON_Brep* singleSurface(const ON_Geometry& g)
{
    const auto* b = ON_Brep::Cast(&g);
    return b && b->m_F.Count() == 1 ? b : nullptr;
}

bool netOf(const ON_Brep& b, SurfaceNet& net)
{
    if (!b.m_F[0].GetNurbForm(net.s)) return false;
    const int nu = net.nu(), nv = net.nv();
    // Control points that must stay together, joined: seams and sides collapsed to a point.
    std::vector<int> parent(size_t(nu * nv));
    for (size_t k = 0; k < parent.size(); ++k) parent[k] = int(k);
    auto find = [&](int x) {
        while (parent[size_t(x)] != x) x = parent[size_t(x)] = parent[size_t(parent[size_t(x)])];
        return x;
    };
    auto join = [&](int a, int b2) {
        a = find(a), b2 = find(b2);
        if (a != b2) parent[size_t(std::max(a, b2))] = std::min(a, b2);
    };
    auto at = [nu](int i, int j) { return i + j * nu; };
    const double same = 1e-9 * (1 + net.s.BoundingBox().Diagonal().Length());
    for (int dir = 0; dir < 2; ++dir) {
        const int n = dir == 0 ? nu : nv, m = dir == 0 ? nv : nu;
        const bool periodic = net.s.IsPeriodic(dir), closed = net.s.IsClosed(dir);
        const int wrap = periodic ? net.s.Degree(dir) : closed ? 1 : 0;
        for (int w = 0; w < wrap; ++w)
            for (int c = 0; c < m; ++c) {
                const int p = dir == 0 ? at(w, c) : at(c, w), q = dir == 0 ? at(n - wrap + w, c) : at(c, n - wrap + w);
                const auto cvOf = [&](int k) { return net.cv(k % nu, k / nu); };
                if (cvOf(p).DistanceTo(cvOf(q)) <= same) join(p, q);
            }
    }
    for (int side = 0; side < 4; ++side) {  // south, east, north, west
        if (!net.s.IsSingular(side)) continue;
        if (side == 0 || side == 2) {
            const int j = side == 0 ? 0 : nv - 1;
            for (int i = 1; i < nu; ++i) join(at(0, j), at(i, j));
        } else {
            const int i = side == 3 ? 0 : nu - 1;
            for (int j = 1; j < nv; ++j) join(at(i, 0), at(i, j));
        }
    }
    net.index.assign(size_t(nu * nv), -1);
    std::vector<int> number(size_t(nu * nv), -1);
    for (int k = 0; k < nu * nv; ++k) {
        const int r = find(k);
        if (number[size_t(r)] < 0) number[size_t(r)] = net.count++;
        net.index[size_t(k)] = number[size_t(r)];
    }
    return true;
}

std::vector<ON_3dPoint> netPoints(const SurfaceNet& net)
{
    std::vector<ON_3dPoint> out(size_t(net.count));
    std::vector<char> seen(size_t(net.count), 0);
    for (int j = 0; j < net.nv(); ++j)
        for (int i = 0; i < net.nu(); ++i) {
            const int k = net.index[size_t(i + j * net.nu())];
            if (!seen[size_t(k)]) seen[size_t(k)] = 1, out[size_t(k)] = net.cv(i, j);
        }
    return out;
}

// Whether the NURBS form runs on the surface's own parameters.
bool sameParameters(const ON_Surface& s, const ON_NurbsSurface& n)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    if (n.Domain(0) != du || n.Domain(1) != dv) return false;
    const double same = 1e-9 * (1 + n.BoundingBox().Diagonal().Length());
    for (double f : {0.13, 0.37, 0.71})
        for (double g : {0.19, 0.53, 0.83}) {
            const double u = du.ParameterAt(f), v = dv.ParameterAt(g);
            if (s.PointAt(u, v).DistanceTo(n.PointAt(u, v)) > same) return false;
        }
    return true;
}

std::unique_ptr<ON_Brep> brepWithPoints(const ON_Brep& b, const std::vector<ON_3dPoint>& points, double tol)
{
    SurfaceNet net;
    if (!netOf(b, net) || int(points.size()) != net.count) return nullptr;
    auto* srf = new ON_NurbsSurface(net.s);
    for (int j = 0; j < net.nv(); ++j)
        for (int i = 0; i < net.nu(); ++i) {
            const ON_3dPoint& p = points[size_t(net.index[size_t(i + j * net.nu())])];
            if (srf->IsRational()) {
                const double w = srf->Weight(i, j);
                srf->SetCV(i, j, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
            } else {
                srf->SetCV(i, j, p);
            }
        }
    if (!b.IsSurface()) {
        // Trimmed: the trims stay where they are on the surface; the edges are made anew.
        std::unique_ptr<ON_Surface> made(srf);
        const ON_Surface* old = b.m_F[0].SurfaceOf();
        std::unique_ptr<ON_Brep> r;
        if (sameParameters(*old, net.s)) {
            r = replaceSurface(b, std::move(made), tol);
        } else {
            auto map = [old](double u, double v) {
                double nu = u, nv = v;
                old->GetNurbFormParameterFromSurfaceParameter(u, v, &nu, &nv);
                return ON_2dPoint(nu, nv);
            };
            const ON_2dPoint q = map(old->Domain(0).Mid(), old->Domain(1).Mid());
            if (old->PointAt(old->Domain(0).Mid(), old->Domain(1).Mid()).DistanceTo(net.s.PointAt(q.x, q.y)) > tol) return nullptr;
            r = replaceSurfaceRemapped(b, std::move(made), map, tol);
        }
        return r && r->IsValid() ? std::move(r) : nullptr;
    }
    auto out = std::make_unique<ON_Brep>();
    ON_Surface* made = srf;
    if (!out->Create(made)) {
        delete made;
        return nullptr;
    }
    if (b.m_F[0].m_bRev) out->Flip();  // the same side stays the front
    if (out->IsSolid()) {
        const double v = untrimmedVolume(*out);
        if (v < 0) out->Flip();
        if (!std::isnan(v)) out->SetSolidOrientationForExperts(1);
    }
    if (!out->IsValid()) return nullptr;
    return out;
}

// A polysurface that is not a flat-faced solid (batch 19, docs/commands/points_on.md 第 13 节): every face's control
// points, those of different faces lying at one place (along joined edges) shown and moved as one point.
const ON_Brep* polysurface(const ON_Geometry& g)
{
    const auto* b = ON_Brep::Cast(&g);
    return b && b->m_F.Count() > 1 && !cornerSolid(g) ? b : nullptr;
}

struct PolyNet {
    std::vector<std::unique_ptr<ON_Brep>> faces;  // each face on its own
    std::vector<SurfaceNet> nets;
    std::vector<std::vector<int>> shared;  // per face: its own point k -> the polysurface's point number
    std::vector<ON_3dPoint> points;
};

bool polyNetOf(const ON_Brep& b, PolyNet& pn)
{
    const double same = 1e-7 * (1 + b.BoundingBox().Diagonal().Length());
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        std::unique_ptr<ON_Brep> f(b.DuplicateFace(fi, false));
        SurfaceNet net;
        if (!f || !netOf(*f, net)) return false;
        std::vector<int> map;
        for (const ON_3dPoint& p : netPoints(net)) {
            int k = -1;
            for (size_t q = 0; q < pn.points.size() && k < 0; ++q)
                if (pn.points[q].DistanceTo(p) <= same) k = int(q);
            if (k < 0) {
                k = int(pn.points.size());
                pn.points.push_back(p);
            }
            map.push_back(k);
        }
        pn.faces.push_back(std::move(f));
        pn.nets.push_back(std::move(net));
        pn.shared.push_back(std::move(map));
    }
    return true;
}

std::unique_ptr<ON_Brep> polysurfaceWithPoints(const ON_Brep& b, const std::vector<ON_3dPoint>& points, double tol)
{
    PolyNet pn;
    if (!polyNetOf(b, pn) || points.size() != pn.points.size()) return nullptr;
    std::vector<std::unique_ptr<ON_Brep>> made;
    for (size_t fi = 0; fi < pn.faces.size(); ++fi) {
        std::vector<ON_3dPoint> local;
        for (int k : pn.shared[fi]) local.push_back(points[size_t(k)]);
        auto f = brepWithPoints(*pn.faces[fi], local, tol);
        if (!f) return nullptr;
        made.push_back(std::move(f));
    }
    // Joined again where the faces still meet; edges pulled apart stay open.
    std::vector<const ON_Brep*> parts;
    for (const auto& f : made) parts.push_back(f.get());
    JoinBrepsResult j = joinBreps(parts, tol);
    auto out = std::make_unique<ON_Brep>();
    std::vector<char> used(made.size(), 0);
    for (size_t r = 0; r < j.breps.size(); ++r) {
        out->Append(*j.breps[r]);
        for (int i : j.used[r]) used[size_t(i)] = 1;
    }
    for (size_t i = 0; i < made.size(); ++i)
        if (!used[i]) out->Append(*made[i]);
    if (j.breps.size() == 1 && j.used[0].size() == made.size()) out = std::move(j.breps[0]);
    if (!out->IsValid()) return nullptr;
    return out;
}

}  // namespace

std::vector<ON_3dPoint> controlPoints(const ON_Geometry& g)
{
    // A cage (docs/commands/cage_edit.md): its control points, x fastest, then y, then z.
    if (const auto* mc = ON_MorphControl::Cast(&g); mc && mc->m_varient == 3) {
        const ON_NurbsCage& c = mc->m_nurbs_cage;
        std::vector<ON_3dPoint> out;
        for (int k = 0; k < c.CVCount(2); ++k)
            for (int j = 0; j < c.CVCount(1); ++j)
                for (int i = 0; i < c.CVCount(0); ++i) {
                    ON_3dPoint p;
                    c.GetCV(i, j, k, p);
                    out.push_back(p);
                }
        return out;
    }
    // A clipping plane (docs/commands/clipping_planes.md): its four corners, a 2 x 2 grid (the user, 2026-11-15: it could
    // not be changed once drawn).
    if (const auto* cp = ON_ClippingPlaneSurface::Cast(&g)) {
        const ON_Interval u = cp->Extents(0), v = cp->Extents(1);
        return {cp->m_plane.PointAt(u[0], v[0]), cp->m_plane.PointAt(u[1], v[0]), cp->m_plane.PointAt(u[0], v[1]),
                cp->m_plane.PointAt(u[1], v[1])};
    }
    // A dimension or a leader (docs/commands/dim_linear.md, section 8; the user, 2026-12-28).
    if (const auto* a = ON_Annotation::Cast(&g)) return dimensionPoints(*a);
    // A SubD (docs/commands/subd_basics.md): its control net's points.
    if (const auto* s = ON_SubD::Cast(&g)) return subdControlPoints(*s);
    // A mesh: its vertices, one per place (a vertex split along a sharp edge is still one point to pick and move).
    if (const auto* m = ON_Mesh::Cast(&g)) {
        const ON_MeshTopology& top = m->Topology();
        std::vector<ON_3dPoint> out;
        out.reserve(size_t(top.m_topv.Count()));
        for (int i = 0; i < top.m_topv.Count(); ++i) out.push_back(top.TopVertexPoint(i));
        return out;
    }
    // A point cloud: its points (docs/commands/toolbar_variants_1.md, PointCloud Remove picks them this way).
    if (const auto* pc = ON_PointCloud::Cast(&g)) {
        std::vector<ON_3dPoint> out;
        out.reserve(size_t(pc->m_P.Count()));
        for (int i = 0; i < pc->m_P.Count(); ++i) out.push_back(pc->m_P[i]);
        return out;
    }
    if (const auto* l = ON_LineCurve::Cast(&g)) return {l->m_line.from, l->m_line.to};
    if (const auto* pl = ON_PolylineCurve::Cast(&g)) {
        std::vector<ON_3dPoint> out;
        int n = pl->m_pline.Count();
        if (pl->IsClosed() && n > 1) --n;
        for (int i = 0; i < n; ++i) out.push_back(pl->m_pline[i]);
        return out;
    }
    if (const auto* n = ON_NurbsCurve::Cast(&g)) return cvs(*n);
    if (const auto* c = ON_Curve::Cast(&g))
        if (auto n = nurbsForm(*c)) return cvs(*n);
    if (const ON_Brep* b = singleSurface(g)) {
        SurfaceNet net;
        if (netOf(*b, net)) return netPoints(net);
    }
    if (const ON_Brep* b = cornerSolid(g)) {
        std::vector<ON_3dPoint> out;
        for (int v = 0; v < b->m_V.Count(); ++v) out.push_back(b->m_V[v].point);
        return out;
    }
    if (const ON_Brep* b = polysurface(g)) {
        PolyNet pn;
        if (polyNetOf(*b, pn)) return pn.points;
    }
    return {};
}

std::vector<ON_3dPoint> controlPolygon(const ON_Geometry& g)
{
    std::vector<ON_3dPoint> pts = controlPoints(g);
    const auto* c = ON_Curve::Cast(&g);
    if (c && c->IsClosed() && pts.size() > 2) pts.push_back(pts.front());
    return pts;
}

std::vector<std::vector<ON_3dPoint>> controlPolygons(const ON_Geometry& g)
{
    std::vector<std::vector<ON_3dPoint>> out;
    if (ON_Annotation::Cast(&g)) return out;  // a dimension's own lines join its points
    if (const auto* mc = ON_MorphControl::Cast(&g); mc && mc->m_varient == 3) {
        // A cage's net: the lines of control points along each of its three directions.
        const ON_NurbsCage& c = mc->m_nurbs_cage;
        const int n[3] = {c.CVCount(0), c.CVCount(1), c.CVCount(2)};
        for (int dir = 0; dir < 3; ++dir) {
            const int a = (dir + 1) % 3, b = (dir + 2) % 3;
            for (int ia = 0; ia < n[a]; ++ia)
                for (int ib = 0; ib < n[b]; ++ib) {
                    std::vector<ON_3dPoint> line;
                    for (int i = 0; i < n[dir]; ++i) {
                        int ijk[3];
                        ijk[dir] = i, ijk[a] = ia, ijk[b] = ib;
                        ON_3dPoint p;
                        c.GetCV(ijk[0], ijk[1], ijk[2], p);
                        line.push_back(p);
                    }
                    out.push_back(std::move(line));
                }
        }
        return out;
    }
    if (const ON_Brep* b = singleSurface(g)) {
        SurfaceNet net;
        if (!netOf(*b, net)) return out;
        for (int j = 0; j < net.nv(); ++j) {
            std::vector<ON_3dPoint> row;
            for (int i = 0; i < net.nu(); ++i) row.push_back(net.cv(i, j));
            out.push_back(std::move(row));
        }
        for (int i = 0; i < net.nu(); ++i) {
            std::vector<ON_3dPoint> column;
            for (int j = 0; j < net.nv(); ++j) column.push_back(net.cv(i, j));
            out.push_back(std::move(column));
        }
        return out;
    }
    if (const auto* s = ON_SubD::Cast(&g)) {
        // The control net's edges, each on its own.
        const auto pts = subdControlPoints(*s);
        for (const auto& [a, b] : subdNetEdges(*s)) out.push_back({pts[size_t(a)], pts[size_t(b)]});
        return out;
    }
    if (const ON_Brep* b = polysurface(g)) {
        // Each face's net, rows and columns (batch 19).
        PolyNet pn;
        if (!polyNetOf(*b, pn)) return out;
        for (const SurfaceNet& net : pn.nets) {
            for (int j = 0; j < net.nv(); ++j) {
                std::vector<ON_3dPoint> row;
                for (int i = 0; i < net.nu(); ++i) row.push_back(net.cv(i, j));
                out.push_back(std::move(row));
            }
            for (int i = 0; i < net.nu(); ++i) {
                std::vector<ON_3dPoint> column;
                for (int j = 0; j < net.nv(); ++j) column.push_back(net.cv(i, j));
                out.push_back(std::move(column));
            }
        }
        return out;
    }
    if (cornerSolid(g) || ON_Mesh::Cast(&g)) return out;  // a solid's edges, a mesh's face edges are drawn already
    if (ON_PointCloud::Cast(&g)) return out;               // loose points: nothing joins them
    out.push_back(controlPolygon(g));
    return out;
}

bool controlPointGrid(const ON_Geometry& g, int& nu, int& nv, std::vector<int>& index)
{
    const ON_Brep* b = singleSurface(g);
    SurfaceNet net;
    if (!b || !netOf(*b, net)) return false;
    nu = net.nu();
    nv = net.nv();
    index = net.index;
    return true;
}

std::vector<int> controlPointsInLine(const ON_Geometry& g, const std::vector<int>& indices, bool alongU, bool alongV, int& tips)
{
    std::set<int> out(indices.begin(), indices.end());
    if (ON_Curve::Cast(&g)) {
        if (alongU)
            for (int i = 0; i < int(controlPoints(g).size()); ++i) out.insert(i);
        return {out.begin(), out.end()};
    }
    const ON_Brep* b = singleSurface(g);
    SurfaceNet net;
    if (!b || !netOf(*b, net)) return {out.begin(), out.end()};
    const int nu = net.nu(), nv = net.nv();
    // The points of grid line `c` running along `dir`.
    auto line = [&](int dir, int c) {
        std::set<int> l;
        const int n = dir == 0 ? nu : nv;
        for (int k = 0; k < n; ++k) l.insert(net.index[size_t(dir == 0 ? k + c * nu : c + k * nu)]);
        return l;
    };
    for (int k : indices) {
        std::set<int> across[2];  // the rows (0) and columns (1) this point is on
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i)
                if (net.index[size_t(i + j * nu)] == k) across[0].insert(j), across[1].insert(i);
        bool tip = false;
        std::set<int> add;
        for (int dir = 0; dir < 2; ++dir) {
            if (!(dir == 0 ? alongU : alongV)) continue;
            // A seam's two sides give the same line; a tip's many lines differ, or are just the tip.
            const std::set<int> first = line(dir, *across[dir].begin());
            bool one = true;
            for (int c : across[dir]) one = one && line(dir, c) == first;
            if (!one || first.size() == 1) tip = true;
            else add.insert(first.begin(), first.end());
        }
        if (tip) ++tips;
        else out.insert(add.begin(), add.end());
    }
    return {out.begin(), out.end()};
}

int nextControlPoint(const ON_Geometry& g, int index, int dir, int step, bool& atEnd)
{
    atEnd = false;
    if (const auto* c = ON_Curve::Cast(&g)) {
        if (dir != 0) return -1;
        const int n = int(controlPoints(g).size());
        if (index < 0 || index >= n) return -1;
        int k = index + step;
        if (c->IsClosed()) return ((k % n) + n) % n;  // the points of a closed curve are listed once each
        if (k < 0 || k >= n) {
            atEnd = true;
            return index;
        }
        return k;
    }
    const ON_Brep* b = singleSurface(g);
    SurfaceNet net;
    if (!b || !netOf(*b, net)) return -1;
    const int nu = net.nu(), nv = net.nv();
    // The point's first place in the grid (a seam's or tip's point stands in several).
    int pi = -1, pj = -1;
    for (int j = 0; j < nv && pi < 0; ++j)
        for (int i = 0; i < nu; ++i)
            if (net.index[size_t(i + j * nu)] == index) {
                pi = i, pj = j;
                break;
            }
    if (pi < 0) return -1;
    const int n = dir == 0 ? nu : nv;
    int at = dir == 0 ? pi : pj;
    int k = at + step;
    if (net.s.IsClosed(dir)) {
        // The distinct rows round the seam: a periodic surface repeats its first `degree`, a closed one its first.
        const int m = net.s.IsPeriodic(dir) ? n - net.s.Degree(dir) : n - 1;
        if (m > 0) k = ((k % m) + m) % m;
    } else if (k < 0 || k >= n) {
        atEnd = true;
        return index;
    }
    return net.index[size_t(dir == 0 ? k + pj * nu : pi + k * nu)];
}

std::string pointsNotMovedWhy() { return tNotMovedWhy.empty() ? std::string(kPointsNotMoved) : "Points not moved: " + tNotMovedWhy; }

std::unique_ptr<ON_Geometry> withControlPoints(const ON_Geometry& g, const std::vector<ON_3dPoint>& points, double tol)
{
    tNotMovedWhy.clear();
    if (const auto* mc = ON_MorphControl::Cast(&g); mc && mc->m_varient == 3) {
        const ON_NurbsCage& c = mc->m_nurbs_cage;
        if (int(points.size()) != c.CVCount(0) * c.CVCount(1) * c.CVCount(2)) return nullptr;
        auto out = std::make_unique<ON_MorphControl>(*mc);  // its user data (the cage's id) comes along
        size_t at = 0;
        for (int k = 0; k < c.CVCount(2); ++k)
            for (int j = 0; j < c.CVCount(1); ++j)
                for (int i = 0; i < c.CVCount(0); ++i) out->m_nurbs_cage.SetCV(i, j, k, points[at++]);
        out->ClearBoundingBox();
        return out;
    }
    // A clipping plane: the corners kept in its plane, its rectangle the one round them.
    if (const auto* cp = ON_ClippingPlaneSurface::Cast(&g)) {
        if (points.size() != 4) return nullptr;
        ON_BoundingBox box;
        for (const ON_3dPoint& p : points) {
            double a = 0, b = 0;
            cp->m_plane.ClosestPointTo(p, &a, &b);
            box.Set(ON_3dPoint(a, b, 0), box.IsValid());
        }
        if (box.m_max.x - box.m_min.x <= tol || box.m_max.y - box.m_min.y <= tol) {
            tNotMovedWhy = "the clipping plane would have no width or height.";
            return nullptr;
        }
        auto out = std::make_unique<ON_ClippingPlaneSurface>(*cp);
        out->SetExtents(0, ON_Interval(box.m_min.x, box.m_max.x), true);
        out->SetExtents(1, ON_Interval(box.m_min.y, box.m_max.y), true);
        return out;
    }
    if (const auto* a = ON_Annotation::Cast(&g)) return withDimensionPoints(*a, points, tNotMovedWhy);
    if (const auto* s = ON_SubD::Cast(&g)) return subdWithControlPoints(*s, points);
    if (const auto* m = ON_Mesh::Cast(&g)) {
        // Every vertex at a place moved with it; normals worked out again from the faces each vertex is in (a vertex
        // split along a sharp edge is in one side's faces only, so the edge stays sharp).
        const ON_MeshTopology& top = m->Topology();
        if (int(points.size()) != top.m_topv.Count()) return nullptr;
        auto out = std::make_unique<ON_Mesh>(*m);
        for (int i = 0; i < m->VertexCount(); ++i) {
            const int t = top.m_topv_map[i];
            if (t < 0 || t >= int(points.size())) continue;
            out->SetVertex(i, points[size_t(t)]);
        }
        out->m_FN.Destroy(), out->m_N.Destroy();
        out->ComputeFaceNormals();
        out->ComputeVertexNormals();
        out->DestroyTopology();
        out->InvalidateBoundingBoxes();
        return out;
    }
    if (const auto* pc = ON_PointCloud::Cast(&g)) {
        // The points moved; colours, normals and the rest kept with them.
        if (int(points.size()) != pc->m_P.Count()) return nullptr;
        auto out = std::make_unique<ON_PointCloud>(*pc);
        for (size_t i = 0; i < points.size(); ++i) out->m_P[int(i)] = points[i];
        out->InvalidateBoundingBox();
        return out;
    }
    if (const ON_Brep* b = cornerSolid(g)) {
        MoveEdgesResult r = moveCorners(*b, points, tol);
        if (!r.brep) tNotMovedWhy = r.why;
        return std::move(r.brep);
    }
    if (ON_LineCurve::Cast(&g)) {
        if (points.size() != 2) return nullptr;
        return std::make_unique<ON_LineCurve>(points[0], points[1]);
    }
    if (const auto* pl = ON_PolylineCurve::Cast(&g)) {
        const bool closed = pl->IsClosed() && pl->m_pline.Count() > 1;
        if (int(points.size()) != pl->m_pline.Count() - (closed ? 1 : 0)) return nullptr;
        ON_Polyline out;
        for (const ON_3dPoint& p : points) out.Append(p);
        if (closed) out.Append(points.front());
        return std::make_unique<ON_PolylineCurve>(out);
    }
    if (const ON_Brep* b = singleSurface(g)) return brepWithPoints(*b, points, tol);
    if (const ON_Brep* b = polysurface(g)) return polysurfaceWithPoints(*b, points, tol);
    std::unique_ptr<ON_NurbsCurve> n;
    if (const auto* nc = ON_NurbsCurve::Cast(&g)) n = std::make_unique<ON_NurbsCurve>(*nc);
    else if (const auto* c = ON_Curve::Cast(&g)) n = nurbsForm(*c);
    if (!n || !setCVs(*n, points)) return nullptr;
    return n;
}

std::unique_ptr<ON_Geometry> withPointsTransformed(const ON_Geometry& g, const std::vector<int>& indices,
                                                   const ON_Xform& xf, double tol)
{
    std::vector<ON_3dPoint> pts = controlPoints(g);
    for (int i : indices)
        if (i >= 0 && i < int(pts.size())) pts[size_t(i)] = xf * pts[size_t(i)];
    return withControlPoints(g, pts, tol);
}

std::vector<ObjectId> transformTargets(const Document& doc)
{
    std::vector<ObjectId> out = doc.selected();
    for (const auto& [id, idx] : doc.selectedPoints())
        if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    // Symmetry editing (docs/commands/subd_symmetry_edit.md): SubDs whose points follow across the mirror.
    for (ObjectId id : mirrorTransformTargets(doc))
        if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    return out;
}

bool movesPointsOnly(const Document& doc, ObjectId id)
{
    return !doc.isSelected(id) && doc.selectedPoints().count(id) != 0;
}

// A brep ready for a transform its circles and extrusions cannot follow: those surfaces and edge curves as NURBS. The trims
// stay as they are, which is right only on whole faces (a circle's NURBS form runs on other parameters inside the span),
// so a trimmed face on such a surface gives false.
bool bakeToNurbs(ON_Brep& b)
{
    auto kept = [](const ON_Surface* s) { return !s || ON_NurbsSurface::Cast(s) || ON_PlaneSurface::Cast(s); };
    // Card 50D: a surface whose NURBS form runs on the same parameters (GetNurbForm answers 1: a sum of lines, a plane
    // cut by a Boolean ...) keeps its trims right too (a host with windows cut in it is scaled along one axis).
    auto sameParams = [](const ON_Surface* s) {
        ON_NurbsSurface n;
        return s && s->GetNurbForm(n) == 1;
    };
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (!kept(b.m_F[f].SurfaceOf()) && !b.FaceIsSurface(f) && !sameParams(b.m_F[f].SurfaceOf())) return false;
    for (int si = 0; si < b.m_S.Count(); ++si) {
        ON_Surface* old = b.m_S[si];
        if (kept(old)) continue;
        auto* n = new ON_NurbsSurface;
        if (!old->GetNurbForm(*n)) {
            delete n;
            return false;
        }
        n->SetDomain(0, old->Domain(0).Min(), old->Domain(0).Max());
        n->SetDomain(1, old->Domain(1).Min(), old->Domain(1).Max());
        b.m_S[si] = n;
        delete old;
        for (int f = 0; f < b.m_F.Count(); ++f)
            if (b.m_F[f].m_si == si) b.m_F[f].SetProxySurface(n);
    }
    for (int e = 0; e < b.m_E.Count(); ++e) {
        ON_BrepEdge& edge = b.m_E[e];
        const ON_Curve* c = edge.ProxyCurve();
        if (!c || ON_NurbsCurve::Cast(c) || ON_LineCurve::Cast(c) || ON_PolylineCurve::Cast(c)) continue;
        auto* n = new ON_NurbsCurve;
        if (!edge.GetNurbForm(*n)) {
            delete n;
            return false;
        }
        edge.ChangeEdgeCurve(b.AddEdgeCurve(n));
    }
    b.Compact();
    return true;
}

std::unique_ptr<ON_Geometry> transformedTarget(const Document& doc, ObjectId id, const ON_Xform& xf)
{
    const Object* o = doc.find(id);
    if (!o) return nullptr;
    if (auto g = mirrorTransformed(doc, id, xf)) return g;  // symmetry editing: the points' partners follow
    // Soft transform (docs/commands/soft_transform.md): the points round the picked ones follow when it is on.
    // Card undo_edit_more: edit points (EditPtOn) move the curve through them.
    if (movesPointsOnly(doc, id)) return shownPointsTransformed(doc, id, doc.selectedPoints().at(id), xf);
    std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
    // A circle or arc stays one only under a similarity (Scale2D out of its plane is not);
    // otherwise it becomes the equivalent NURBS curve first.
    if (const auto* arc = ON_ArcCurve::Cast(g.get()); arc && !xf.IsSimilarity()) {
        auto* nurbs = new ON_NurbsCurve;
        if (arc->GetNurbForm(*nurbs)) g.reset(nurbs);
        else delete nurbs;
    }
    // Card 50E: the same for the arcs inside a polycurve (an arc and lines joined): ScaleNU left such a curve as it
    // was (its arcs, no longer arcs, made it invalid and the change was dropped without a word).
    if (auto* pc = ON_PolyCurve::Cast(g.get()); pc && !xf.IsSimilarity()) {
        std::function<void(ON_PolyCurve&)> arcsToNurbs = [&](ON_PolyCurve& p) {
            for (int i = 0; i < p.Count(); ++i) {
                ON_Curve* seg = p.SegmentCurve(i);
                if (auto* inner = ON_PolyCurve::Cast(seg)) {
                    arcsToNurbs(*inner);
                } else if (ON_ArcCurve::Cast(seg)) {
                    auto* nurbs = new ON_NurbsCurve;
                    if (seg->GetNurbForm(*nurbs)) {
                        nurbs->SetDomain(seg->Domain()[0], seg->Domain()[1]);
                        p.SetSegment(i, nurbs);  // the polycurve owns it now; the arc is ours to delete
                        delete seg;
                    } else {
                        delete nurbs;
                    }
                }
            }
        };
        arcsToNurbs(*pc);
    }
    if (auto* b = ON_Brep::Cast(g.get()); b && !xf.IsSimilarity() && !bakeToNurbs(*b)) return nullptr;
    // A hatch's pattern grows and shrinks with it (docs/commands/hatch.md).
    if (auto* h = ON_Hatch::Cast(g.get())) h->ScalePattern(xf);
    if (!g || !g->Transform(xf)) return nullptr;
    subdAfterTransform(*g, xf);
    // A mirror image turns a solid inside out as far as its parameters go: its normals have to face out again.
    // A SubD mirrored: its faces turned back to face out (docs/commands/subd_basics.md).
    if (auto* s = ON_SubD::Cast(g.get()); s && xf.Determinant() < 0) s->ReverseOrientation();
    if (auto* b = ON_Brep::Cast(g.get()); b && xf.Determinant() < 0 && b->IsSolid()) {
        b->Flip();
        b->SetSolidOrientationForExperts(1);
    }
    return g;
}

}  // namespace dn
