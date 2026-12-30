// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card undo_edit_more (docs/commands/undo_edit_more.md). See UndoEditMore.h.

#include "core/UndoEditMore.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

#include "core/Clipboard.h"
#include "core/ControlPoints.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SoftTransform.h"

namespace dn {

namespace {

std::unique_ptr<ON_NurbsCurve> nurbsOf(const ON_Curve& c)
{
    auto n = std::make_unique<ON_NurbsCurve>();
    if (const auto* nc = ON_NurbsCurve::Cast(&c)) *n = *nc;
    else if (!c.GetNurbForm(*n)) return nullptr;
    return n;
}

// How many control points PointsOn shows of `n` (a periodic curve's repeated ones and a closed clamped curve's last are
// the first ones again).
int distinctCount(const ON_NurbsCurve& n) { return int(controlPoints(n).size()); }

// For each parameter in `ts`, the row of the rational basis at it (derivative `der`: 0 the point, 1 the first derivative),
// summed over the control points that are one shown point (index k % m). Worked out with one evaluation per parameter of
// a curve of dimension m whose control point k is the unit vector of k % m.
std::vector<std::vector<double>> basisRows(const ON_NurbsCurve& n, const std::vector<double>& ts, int der)
{
    const int m = distinctCount(n), count = n.CVCount();
    std::vector<std::vector<double>> rows;
    if (m <= 0) return rows;
    ON_NurbsCurve u;
    const bool rational = n.IsRational();
    if (!u.Create(m, rational, n.Order(), count)) return rows;
    for (int k = 0; k < n.KnotCount(); ++k) u.SetKnot(k, n.Knot(k));
    for (int k = 0; k < count; ++k) {
        double* cv = u.CV(k);
        const double w = rational ? n.Weight(k) : 1.0;
        for (int d = 0; d < m; ++d) cv[d] = 0;
        cv[k % m] = w;
        if (rational) cv[m] = w;
    }
    std::vector<double> v(size_t(m) * size_t(der + 1));
    for (double t : ts) {
        if (!u.Evaluate(t, der, m, v.data())) return {};
        rows.emplace_back(v.begin() + ptrdiff_t(der) * m, v.begin() + ptrdiff_t(der + 1) * m);
    }
    return rows;
}

// Solves a * x = b in place (Gaussian elimination with partial pivoting); false when singular.
bool solve(std::vector<std::vector<double>> a, std::vector<std::vector<double>>& b)
{
    const size_t n = a.size();
    for (size_t c = 0; c < n; ++c) {
        size_t p = c;
        for (size_t r = c + 1; r < n; ++r)
            if (std::abs(a[r][c]) > std::abs(a[p][c])) p = r;
        if (std::abs(a[p][c]) < 1e-12) return false;
        std::swap(a[p], a[c]);
        std::swap(b[p], b[c]);
        for (size_t r = 0; r < n; ++r) {
            if (r == c) continue;
            const double f = a[r][c] / a[c][c];
            if (f == 0) continue;
            for (size_t k = c; k < n; ++k) a[r][k] -= f * a[c][k];
            for (size_t k = 0; k < b[r].size(); ++k) b[r][k] -= f * b[c][k];
        }
    }
    for (size_t r = 0; r < n; ++r)
        for (double& x : b[r]) x /= a[r][r];
    return true;
}

std::vector<double> greville(const ON_NurbsCurve& n)
{
    const int m = distinctCount(n), d = n.Degree();
    std::vector<double> ts;
    for (int i = 0; i < m; ++i) {
        // Control point i acts over knots i .. i + degree - 1 (openNURBS keeps no end knots past those).
        double s = 0;
        for (int k = i; k < i + d; ++k) s += n.Knot(k);
        ts.push_back(d > 0 ? s / d : n.Knot(i));
    }
    return ts;
}

const ON_Brep* untrimmedSurface(const ON_Geometry& g)
{
    const auto* b = ON_Brep::Cast(&g);
    return b && b->m_F.Count() == 1 && b->FaceIsSurface(0) ? b : nullptr;
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

}  // namespace

// ---------------------------------------------------------------- edit points

std::vector<double> editPointParameters(const ON_Curve& c)
{
    const auto n = nurbsOf(c);
    if (!n) return {};
    std::vector<double> ts = greville(*n);
    // The NURBS form of an arc, ellipse ... runs on parameters of its own: back onto the curve's.
    if (!ON_NurbsCurve::Cast(&c) && !ON_LineCurve::Cast(&c) && !ON_PolylineCurve::Cast(&c))
        for (double& t : ts) {
            double s = t;
            if (c.GetCurveParameterFromNurbFormParameter(t, &s)) t = s;
        }
    return ts;
}

std::vector<ON_3dPoint> editPoints(const ON_Geometry& g)
{
    const auto* c = ON_Curve::Cast(&g);
    if (!c) return {};
    // Lines and polylines (degree 1): their corners are their control points and edit points both.
    if (ON_LineCurve::Cast(c) || ON_PolylineCurve::Cast(c)) return controlPoints(g);
    std::vector<ON_3dPoint> out;
    for (double t : editPointParameters(*c)) out.push_back(c->PointAt(t));
    return out;
}

std::unique_ptr<ON_Geometry> withEditPoints(const ON_Geometry& g, const std::vector<ON_3dPoint>& points)
{
    const auto* c = ON_Curve::Cast(&g);
    if (!c) return nullptr;
    if (ON_LineCurve::Cast(c) || ON_PolylineCurve::Cast(c)) return withControlPoints(g, points);
    auto n = nurbsOf(*c);
    if (!n) return nullptr;
    const int m = distinctCount(*n);
    if (int(points.size()) != m) return nullptr;
    const auto rows = basisRows(*n, greville(*n), 0);
    if (int(rows.size()) != m) return nullptr;
    std::vector<std::vector<double>> b;
    for (const ON_3dPoint& p : points) b.push_back({p.x, p.y, p.z});
    if (!solve(rows, b)) return nullptr;
    std::vector<ON_3dPoint> cvs;
    for (const auto& r : b) cvs.emplace_back(r[0], r[1], r[2]);
    return withControlPoints(*n, cvs);
}

std::vector<ON_3dPoint> shownPoints(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return {};
    if (doc.editPointsOn(id)) {
        auto e = editPoints(*o->geometry);
        if (!e.empty()) return e;
    }
    return controlPoints(*o->geometry);
}

std::unique_ptr<ON_Geometry> shownPointsTransformed(const Document& doc, ObjectId id, const std::vector<int>& indices,
                                                    const ON_Xform& xf)
{
    const Object* o = doc.find(id);
    if (!o) return nullptr;
    if (doc.editPointsOn(id) && ON_Curve::Cast(o->geometry.get())) {
        std::vector<ON_3dPoint> pts = editPoints(*o->geometry);
        for (int i : indices)
            if (i >= 0 && i < int(pts.size())) pts[size_t(i)] = xf * pts[size_t(i)];
        return withEditPoints(*o->geometry, pts);
    }
    return pointsTransformed(doc, *o->geometry, indices, xf);
}

// ---------------------------------------------------------------- Weight

std::unique_ptr<ON_Geometry> withWeight(const ON_Geometry& g, const std::vector<int>& indices, double w, std::string* why)
{
    auto fail = [why](const char* s) {
        if (why) *why = s;
        return nullptr;
    };
    if (!(w >= 0.01 && w <= 100)) return fail("A weight is from 0.01 to 100.");
    if (const auto* c = ON_Curve::Cast(&g)) {
        auto n = nurbsOf(*c);
        if (!n) return fail("The curve has no NURBS form.");
        const int m = distinctCount(*n);
        const std::set<int> picked(indices.begin(), indices.end());
        if (picked.empty() || *picked.begin() < 0 || *picked.rbegin() >= m) return fail("No such control point.");
        n->MakeRational();
        for (int k = 0; k < n->CVCount(); ++k) {
            if (!picked.count(k % m)) continue;
            ON_3dPoint p;
            n->GetCV(k, p);  // stays where it is
            n->SetCV(k, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
        }
        return n;
    }
    if (const ON_Brep* b = untrimmedSurface(g)) {
        int nu = 0, nv = 0;
        std::vector<int> index;
        ON_NurbsSurface s;
        if (!controlPointGrid(g, nu, nv, index) || !b->m_F[0].GetNurbForm(s) || s.CVCount(0) != nu || s.CVCount(1) != nv)
            return fail("The surface has no NURBS form.");
        const std::set<int> picked(indices.begin(), indices.end());
        s.MakeRational();
        bool any = false;
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) {
                if (!picked.count(index[size_t(i + j * nu)])) continue;
                ON_3dPoint p;
                s.GetCV(i, j, p);
                s.SetCV(i, j, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
                any = true;
            }
        if (!any) return fail("No such control point.");
        auto out = std::make_unique<ON_Brep>();
        ON_Surface* srf = new ON_NurbsSurface(s);
        if (!out->Create(srf)) {
            delete srf;
            return fail("The surface could not be made again.");
        }
        if (!out->IsValid()) return fail("The surface could not be made again.");
        return out;
    }
    if (ON_Brep::Cast(&g)) return fail("Weight works on curves and untrimmed surfaces (untrim the surface first).");
    return fail("Weight works on the control points of curves and surfaces.");
}

std::optional<double> controlPointWeight(const ON_Geometry& g, int index)
{
    if (const auto* c = ON_Curve::Cast(&g)) {
        auto n = nurbsOf(*c);
        if (!n || index < 0 || index >= distinctCount(*n)) return std::nullopt;
        return n->Weight(index);
    }
    if (const ON_Brep* b = untrimmedSurface(g)) {
        int nu = 0, nv = 0;
        std::vector<int> idx;
        ON_NurbsSurface s;
        if (!controlPointGrid(g, nu, nv, idx) || !b->m_F[0].GetNurbForm(s) || s.CVCount(0) != nu || s.CVCount(1) != nv)
            return std::nullopt;
        for (int k = 0; k < nu * nv; ++k)
            if (idx[size_t(k)] == index) return s.Weight(k % nu, k / nu);
    }
    return std::nullopt;
}

// ---------------------------------------------------------------- HBar

std::unique_ptr<ON_NurbsCurve> handlebarEdit(const ON_Curve& c, double t, const ON_3dPoint& to, const ON_3dVector* tangent)
{
    auto n = nurbsOf(c);
    if (!n || n->Degree() < 2) return nullptr;  // a line or polyline has nothing to bend
    double tn = t;
    if (!ON_NurbsCurve::Cast(&c)) {
        double s = t;
        if (c.GetNurbFormParameterFromCurveParameter(t, &s)) tn = s;
    }
    const auto r0 = basisRows(*n, {tn}, 0), r1 = basisRows(*n, {tn}, 1);
    if (r0.empty() || r1.empty()) return nullptr;
    const int m = distinctCount(*n);
    ON_3dPoint now;
    ON_3dVector d1;
    if (!n->Ev1Der(tn, now, d1)) return nullptr;
    // The smallest change of the control points (least squares) meeting the point, and the derivative when given:
    // dP = A^T (A A^T)^-1 d, for each coordinate.
    std::vector<std::vector<double>> a{r0[0]};
    std::vector<std::vector<double>> d{{to.x - now.x, to.y - now.y, to.z - now.z}};
    if (tangent) {
        a.push_back(r1[0]);
        const ON_3dVector dt = *tangent - d1;
        d.push_back({dt.x, dt.y, dt.z});
    }
    std::vector<std::vector<double>> aat(a.size(), std::vector<double>(a.size(), 0));
    for (size_t i = 0; i < a.size(); ++i)
        for (size_t j = 0; j < a.size(); ++j)
            for (int k = 0; k < m; ++k) aat[i][j] += a[i][size_t(k)] * a[j][size_t(k)];
    if (!solve(aat, d)) return nullptr;
    std::vector<ON_3dPoint> cvs = controlPoints(*n);
    for (int k = 0; k < m; ++k) {
        ON_3dVector dp(0, 0, 0);
        for (size_t i = 0; i < a.size(); ++i) dp += a[i][size_t(k)] * ON_3dVector(d[i][0], d[i][1], d[i][2]);
        cvs[size_t(k)] += dp;
    }
    auto g = withControlPoints(*n, cvs);
    auto* out = ON_NurbsCurve::Cast(g.get());
    if (!out) return nullptr;
    g.release();
    return std::unique_ptr<ON_NurbsCurve>(out);
}

// ---------------------------------------------------------------- SelFacesToBoundary

std::vector<unsigned> subdFacesToBoundary(const ON_SubD& s, unsigned face)
{
    const ON_SubDFace* start = s.FaceFromId(face);
    if (!start) return {};
    std::vector<unsigned> out{face};
    std::set<unsigned> seen{face};
    for (size_t at = 0; at < out.size(); ++at) {
        const ON_SubDFace* f = s.FaceFromId(out[at]);
        if (!f) continue;
        for (unsigned i = 0; i < f->EdgeCount(); ++i) {
            const ON_SubDEdge* e = f->Edge(i);
            if (!e || e->FaceCount() != 2 || e->IsCreaseOrSharp()) continue;  // a boundary: creased, sharp or open
            for (unsigned k = 0; k < 2; ++k) {
                const ON_SubDFace* g = e->Face(k);
                if (g && seen.insert(g->m_id).second) out.push_back(g->m_id);
            }
        }
    }
    return out;
}

// ---------------------------------------------------------------- RemovePerFaceColors

std::unique_ptr<ON_Geometry> withoutPerFaceColors(const ON_Geometry& g, int* removed)
{
    int n = 0;
    std::unique_ptr<ON_Geometry> out;
    if (const auto* b = ON_Brep::Cast(&g)) {
        for (int f = 0; f < b->m_F.Count(); ++f) n += b->m_F[f].PerFaceColor() != ON_Color::UnsetColor ? 1 : 0;
        if (n) {
            auto copy = std::make_unique<ON_Brep>(*b);
            copy->ClearPerFaceColors();
            out = std::move(copy);
        }
    } else if (const auto* sd = ON_SubD::Cast(&g)) {
        ON_SubDFaceIterator it(*sd);
        for (const ON_SubDFace* f = it.FirstFace(); f; f = it.NextFace()) n += f->PerFaceColor() != ON_Color::UnsetColor ? 1 : 0;
        if (n) {
            auto copy = std::make_unique<ON_SubD>(*sd);
            copy->ClearPerFaceColors();
            out = std::move(copy);
        }
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        n = m->m_C.Count();
        if (n) {
            auto copy = std::make_unique<ON_Mesh>(*m);
            copy->m_C.Destroy();
            out = std::move(copy);
        }
    }
    if (removed) *removed = n;
    return out;
}

// ---------------------------------------------------------------- SaveGeometryOnly

bool saveGeometryOnly(const Document& doc, const std::string& path, std::string* error)
{
    Document out;
    out.reset(doc.layers(), doc.currentLayer());
    out.setUnits(doc.units());
    out.setAbsoluteTolerance(doc.absoluteTolerance());
    out.setLinetypes(doc.linetypes());
    out.setHatchPatterns(doc.hatchPatterns());
    out.setDimStyles(doc.dimStyles());
    out.setBlocks(doc.blocks());
    for (Object o : doc.objects()) {
        o.fileLook.reset();  // the geometry only: no materials
        out.restore(o);
    }
    return write3dm(out, path, error);
}

// ---------------------------------------------------------------- PasteChangeToCurrentLayer

std::vector<ObjectId> pasteToCurrentLayer(Document& doc, const std::string& bytes)
{
    const std::vector<ObjectId> ids = objectsFromBytes(doc, bytes);
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id); o && o->layer != doc.currentLayer()) doc.setObjectLayer(id, doc.currentLayer());
    return ids;
}

// ---------------------------------------------------------------- SetRedrawOff / SetRedrawOn

namespace {
struct RedrawState {
    bool off = false, inFile = false;
};
RedrawState& redraw()
{
    static RedrawState s;
    return s;
}
}  // namespace

bool redrawOff() { return redraw().off; }

std::function<void()>& redrawChanged()
{
    static std::function<void()> f;
    return f;
}

void setRedrawOff(bool off, bool inFile)
{
    RedrawState& s = redraw();
    const bool changed = s.off != off;
    s.off = off;
    s.inFile = off && inFile;
    if (changed && redrawChanged()) redrawChanged()();
}

bool redrawCommandEnded(const std::string& name, bool filePlaying)
{
    RedrawState& s = redraw();
    if (!s.off) return false;
    if (name.empty()) {  // a command file stopped: on again if it was the one that turned redraw off
        if (!s.inFile || filePlaying) return false;
        setRedrawOff(false);
        return true;
    }
    if (lower(name) == "setredrawoff") {  // the command that turned it off: whether a command file was playing it
        s.inFile = filePlaying;
        return false;
    }
    if (s.inFile && filePlaying) return false;  // off till the file ends
    setRedrawOff(false);
    return true;
}

// ---------------------------------------------------------------- DragMode

namespace {
DragMode& modeRef()
{
    static DragMode m = DragMode::CPlane;
    return m;
}
const std::pair<DragMode, const char*> kModes[] = {{DragMode::CPlane, "CPlane"},
                                                   {DragMode::World, "World"},
                                                   {DragMode::View, "View"},
                                                   {DragMode::UVN, "UVN"},
                                                   {DragMode::ControlPolygon, "ControlPolygon"}};
}  // namespace

DragMode dragMode() { return modeRef(); }

void setDragMode(DragMode m)
{
    const bool changed = modeRef() != m;
    modeRef() = m;
    if (changed && dragModeChanged()) dragModeChanged()();
}

const char* dragModeName(DragMode m)
{
    for (const auto& [k, n] : kModes)
        if (k == m) return n;
    return "CPlane";
}

std::optional<DragMode> dragModeNamed(const std::string& name)
{
    const std::string l = lower(name);
    if (l.empty()) return std::nullopt;
    for (const auto& [k, n] : kModes)
        if (lower(n).rfind(l, 0) == 0) return k;
    return std::nullopt;
}

std::function<void()>& dragModeChanged()
{
    static std::function<void()> f;
    return f;
}

DragConstraint dragConstraint(const Document& doc, ObjectId id, int index, const ON_3dPoint& from, DragMode mode,
                              const ON_Plane& cplane, const ON_Plane& viewPlane)
{
    DragConstraint c;
    c.plane = cplane;
    c.plane.SetOrigin(from);
    auto viewOne = [&] {
        c.plane = viewPlane;
        c.plane.SetOrigin(from);
    };
    auto planeOf = [&](ON_3dVector a, ON_3dVector b) {
        if (!a.Unitize()) return false;
        b = b - (b * a) * a;
        if (!b.Unitize()) return false;
        c.plane = ON_Plane(from, a, b);
        return c.plane.IsValid();
    };
    const Object* o = doc.find(id);
    const ON_Geometry* g = o ? o->geometry.get() : nullptr;
    const auto* curve = g ? ON_Curve::Cast(g) : nullptr;
    switch (mode) {
    case DragMode::CPlane: break;
    case DragMode::View: viewOne(); break;
    case DragMode::World:
        c.plane = ON_Plane(from, ON_3dVector::ZAxis);
        if (std::abs(viewPlane.zaxis * ON_3dVector::ZAxis) < 0.02) viewOne();  // looking along the floor
        break;
    case DragMode::UVN: {
        // Along the object's own directions at the point: a curve's tangent (and the CPlane's normal); a surface's U and V.
        if (curve) {
            const auto ts = editPointParameters(*curve);
            if (index >= 0 && index < int(ts.size()) && planeOf(curve->TangentAt(ts[size_t(index)]), cplane.zaxis)) break;
        } else if (const ON_Brep* b = g ? untrimmedSurface(*g) : nullptr) {
            ON_NurbsSurface s;
            int nu = 0, nv = 0;
            std::vector<int> idx;
            if (b->m_F[0].GetNurbForm(s) && controlPointGrid(*g, nu, nv, idx) && s.CVCount(0) == nu && s.CVCount(1) == nv) {
                std::vector<double> gu(static_cast<size_t>(nu)), gv(static_cast<size_t>(nv));
                s.GetGrevilleAbcissae(0, gu.data());
                s.GetGrevilleAbcissae(1, gv.data());
                for (int k = 0; k < nu * nv; ++k)
                    if (idx[size_t(k)] == index) {
                        ON_3dPoint p;
                        ON_3dVector du, dv;
                        if (s.Ev1Der(gu[size_t(k % nu)], gv[size_t(k / nu)], p, du, dv) && planeOf(du, dv)) return c;
                        break;
                    }
            }
        }
        c.plane = cplane;
        c.plane.SetOrigin(from);
        break;
    }
    case DragMode::ControlPolygon: {
        // Along the control polygon at the point: between its neighbours on a curve; in the plane of its neighbours along
        // U and V on a surface.
        if (!g) break;
        const std::vector<ON_3dPoint> pts = controlPoints(*g);
        if (curve && !doc.editPointsOn(id) && pts.size() >= 2 && index >= 0 && index < int(pts.size())) {
            const bool closed = curve->IsClosed();
            const int n = int(pts.size());
            const int a = index > 0 ? index - 1 : closed ? n - 1 : index, b = index + 1 < n ? index + 1 : closed ? 0 : index;
            ON_3dVector dir = pts[size_t(b)] - pts[size_t(a)];
            if (dir.Unitize()) {
                c.alongLine = true;
                c.line = ON_Line(from, from + dir);
            }
        } else if (!curve) {
            bool atEnd = false;
            const int u1 = nextControlPoint(*g, index, 0, 1, atEnd), u0 = nextControlPoint(*g, index, 0, -1, atEnd);
            const int v1 = nextControlPoint(*g, index, 1, 1, atEnd), v0 = nextControlPoint(*g, index, 1, -1, atEnd);
            if (u0 >= 0 && u1 >= 0 && v0 >= 0 && v1 >= 0)
                planeOf(pts[size_t(u1)] - pts[size_t(u0)], pts[size_t(v1)] - pts[size_t(v0)]);
        }
        break;
    }
    }
    return c;
}

ON_3dVector dragMove(const DragConstraint& c, const ON_Line& start, const ON_Line& now)
{
    if (c.alongLine) {
        double a0 = 0, b0 = 0, a1 = 0, b1 = 0;
        if (!ON_Intersect(start, c.line, &a0, &b0) || !ON_Intersect(now, c.line, &a1, &b1)) return ON_3dVector::ZeroVector;
        return c.line.PointAt(b1) - c.line.PointAt(b0);
    }
    auto hit = [&](const ON_Line& ray, ON_3dPoint& p) {
        ON_3dVector d = ray.Direction();
        if (!d.Unitize() || std::abs(d * c.plane.zaxis) < 1e-3) return false;
        double t = 0;
        if (!ON_Intersect(ray, c.plane, &t)) return false;
        p = ray.PointAt(t);
        return p.IsValid();
    };
    ON_3dPoint p0, p1;
    if (!hit(start, p0) || !hit(now, p1)) return ON_3dVector::ZeroVector;
    return p1 - p0;
}

}  // namespace dn
