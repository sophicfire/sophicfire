// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DCUT (docs/commands/draw_cut.md): a cutter drawn on a face (core/DrawCut.h).
#include "core/DrawCut.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#include <sstream>

#include "core/Boolean.h"
#include "core/Contour.h"
#include "core/CurveMath.h"
#include "core/CurveCorners.h"
#include "core/CurveTools.h"
#include "core/Cutting.h"
#include "core/DirectEdit.h"  // DrawCut follow-up 2: many tools at once
#include "core/Document.h"
#include "core/ExtrudeVariants.h"
#include "core/FaceOps.h"
#include "core/HardSurface.h"
#include "core/Measure.h"
#include "core/MergeFaces.h"
#include "core/MeshBoolean.h"
#include "core/Modifiers.h"
#include "core/MoreIntersect.h"
#include "core/ObjectInfo.h"
#include "core/Offset.h"
#include "core/PartNames.h"
#include "core/SurfaceTools.h"
#include "core/SubDFieldSplit.h"  // card MTOOLS
#include "core/SubDNet.h"

namespace dn {

namespace {

constexpr const char* kCutterKey = "DNURBS.Cutter";

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string g17(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return buf;
}

template <class T>
T failed(std::string* why, const std::string& text, T value)
{
    if (why) *why = text;
    return value;
}

std::string short6(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.6g", std::abs(v) < 1e-9 ? 0.0 : v);
    return buf;
}

std::vector<std::string> split(const std::string& s, char sep)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    out.push_back(cur);
    return out;
}

std::vector<double> numbers(const std::string& s, char sep = ',')
{
    std::vector<double> out;
    for (const std::string& p : split(s, sep)) {
        const std::string t = trim(p);
        if (t.empty()) continue;
        char* end = nullptr;
        const double v = std::strtod(t.c_str(), &end);
        if (!end || *end) return {};
        out.push_back(v);
    }
    return out;
}

std::string uuidText(const ON_UUID& u)
{
    char buf[64];
    ON_UuidToString(u, buf);
    return buf;
}

std::unique_ptr<ON_Brep> brepForm(const ON_Geometry& g)
{
    if (const ON_Brep* b = ON_Brep::Cast(&g)) return std::make_unique<ON_Brep>(*b);
    if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) return std::unique_ptr<ON_Brep>(e->BrepForm());
    if (const ON_Surface* s = ON_Surface::Cast(&g)) return std::unique_ptr<ON_Brep>(s->BrepForm());
    return nullptr;
}

// Every connected piece of a brep (itself when one).
std::vector<std::unique_ptr<ON_Brep>> pieces(const ON_Brep& b)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    ON_SimpleArray<ON_Brep*> parts;
    if (b.GetConnectedComponents(parts, false) == 0) {
        out.push_back(std::make_unique<ON_Brep>(b));
        return out;
    }
    for (int i = 0; i < parts.Count(); ++i)
        if (parts[i]) out.emplace_back(parts[i]);
    return out;
}

void outward(ON_Brep& b)
{
    // SolidOrientation cannot tell in from out without Rhino: the display mesh's signed volume does.
    if (!b.IsSolid()) return;
    const double v = meshVolume(b);
    if (v == v && v < 0) b.Flip();
}

ON_3dVector unitOr(const ON_3dVector& v, const ON_3dVector& fallback)
{
    ON_3dVector u = v;
    return u.Unitize() ? u : fallback;
}

// The plane's x turned by the spec's angle (the rectangle's own direction).
ON_3dVector shapeX(const CutSpec& s)
{
    const double a = s.angle * ON_PI / 180.0;
    return unitOr(std::cos(a) * s.plane.xaxis + std::sin(a) * s.plane.yaxis, s.plane.xaxis);
}

// ---- outlines ---------------------------------------------------------------------------------------------------------

// A closed polygon (plane coordinates) with its corners rounded (radius r) or cut (distance c), as a world curve.
// Card DCUT-4: open too (`closed` false: its two ends are no corners; a polyline drawn open, made a slot).
std::unique_ptr<ON_Curve> roundedPolygon(const ON_Plane& pl, const std::vector<ON_2dPoint>& pts, double r, double c, bool closed = true)
{
    const size_t n = pts.size();
    auto P = [&](const ON_2dPoint& q) { return pl.PointAt(q.x, q.y); };
    if (n < (closed ? 3u : 2u)) return nullptr;
    if ((!(r > 0) && !(c > 0)) || (!closed && n < 3)) {
        ON_3dPointArray a;
        for (const ON_2dPoint& q : pts) a.Append(P(q));
        if (closed) a.Append(P(pts[0]));
        return std::make_unique<ON_PolylineCurve>(a);
    }
    // Each corner: where the rounding starts and ends along its two sides, kept within half of each side.
    struct Corner {
        ON_2dPoint a, b, mid;
        bool round = false;
        bool cut = false;
    };
    std::vector<Corner> cs(n);
    for (size_t i = 0; i < n; ++i) {
        if (!closed && (i == 0 || i + 1 == n)) {
            cs[i].a = cs[i].b = cs[i].mid = pts[i];
            continue;
        }
        const ON_2dPoint v = pts[i], p = pts[(i + n - 1) % n], q = pts[(i + 1) % n];
        ON_2dVector u1 = p - v, u2 = q - v;
        const double l1 = u1.Length(), l2 = u2.Length();
        Corner& k = cs[i];
        k.a = k.b = k.mid = v;
        if (l1 < 1e-12 || l2 < 1e-12) continue;
        u1 = u1 / l1, u2 = u2 / l2;
        const double cosPhi = std::clamp(u1.x * u2.x + u1.y * u2.y, -1.0, 1.0);
        const double phi = std::acos(cosPhi);
        if (phi > ON_PI - 1e-6 || phi < 1e-6) continue;  // straight on, or folded back
        double t = r > 0 ? r / std::tan(phi / 2) : c;
        // Half of each side at most; an open line's end side is all its own (no corner at its far end).
        const double m1 = (!closed && i == 1) ? l1 : 0.5 * l1, m2 = (!closed && i + 2 == n) ? l2 : 0.5 * l2;
        t = std::min(t, std::min(m1, m2) * 0.999);
        k.a = v + t * u1;
        k.b = v + t * u2;
        if (r > 0) {
            const double rr = t * std::tan(phi / 2);
            ON_2dVector bis = u1 + u2;
            bis.Unitize();
            const ON_2dPoint centre = v + (rr / std::sin(phi / 2)) * bis;
            ON_2dVector toV = v - centre;
            toV.Unitize();
            k.mid = centre + rr * toV;
            k.round = true;
        } else {
            k.cut = true;
        }
    }
    auto pc = std::make_unique<ON_PolyCurve>();
    for (size_t i = 0; i < (closed ? n : n - 1); ++i) {
        const Corner& k = cs[i];
        const Corner& nx = cs[(i + 1) % n];
        if (k.round) {
            ON_Arc arc;
            if (arc.Create(P(k.a), P(k.mid), P(k.b))) pc->Append(new ON_ArcCurve(arc));
        } else if (k.cut) {
            pc->Append(new ON_LineCurve(P(k.a), P(k.b)));
        }
        if (k.b.DistanceTo(nx.a) > 1e-12) pc->Append(new ON_LineCurve(P(k.b), P(nx.a)));
    }
    if (pc->Count() == 0) return nullptr;
    return pc;
}

// An open curve made a closed band `width` wide (half each side), in the plane.
std::unique_ptr<ON_Curve> band(const ON_Curve& c, const ON_Plane& pl, double width, double tol, std::string& why)
{
    OffsetResult l = offsetCurve(c, pl, width / 2, OffsetCorner::Sharp, tol);
    OffsetResult r = offsetCurve(c, pl, -width / 2, OffsetCorner::Sharp, tol);
    if (l.curves.empty() || r.curves.empty()) return why = "the open outline could not be widened: " + (l.why.empty() ? r.why : l.why), nullptr;
    std::unique_ptr<ON_Curve> a = std::move(l.curves.front()), b = std::move(r.curves.front());
    auto pc = std::make_unique<ON_PolyCurve>();
    const ON_3dPoint a0 = a->PointAtStart(), a1 = a->PointAtEnd(), b0 = b->PointAtStart(), b1 = b->PointAtEnd();
    b->Reverse();
    pc->Append(a.release());
    pc->Append(new ON_LineCurve(a1, b1));
    pc->Append(b.release());
    pc->Append(new ON_LineCurve(b0, a0));
    return pc;
}

// Points lying on the straight line between their neighbours (within tol) taken out; a closed outline wraps round.
void dropStraightPoints(std::vector<ON_2dPoint>& pts, bool closed, double tol)
{
    bool changed = true;
    while (changed && pts.size() > (closed ? 3u : 2u)) {
        changed = false;
        const size_t n = pts.size();
        for (size_t i = closed ? 0 : 1; i < (closed ? n : n - 1); ++i) {
            const ON_2dPoint& a = pts[(i + n - 1) % n];
            const ON_2dPoint& b = pts[(i + 1) % n];
            const ON_2dPoint& p = pts[i];
            const ON_2dVector ab = b - a;
            const double len = ab.Length();
            if (len <= tol) continue;
            const double off = std::abs(ab.x * (p.y - a.y) - ab.y * (p.x - a.x)) / len;
            const double t = ((p - a) * ab) / (len * len);
            if (off <= tol && t > 0 && t < 1) {
                pts.erase(pts.begin() + long(i));
                changed = true;
                break;
            }
        }
    }
}

// The outline turned to run anticlockwise seen from the plane's normal (so a positive offset goes in).
void anticlockwise(ON_Curve& c, const ON_Plane& pl)
{
    if (ON_ClosedCurveOrientation(c, pl) == -1) c.Reverse();
}

std::unique_ptr<ON_Curve> drawnIn(const ON_Curve& c, const ON_Plane& pl, double by, double tol, std::string& why)
{
    std::unique_ptr<ON_Curve> cc(c.DuplicateCurve());
    anticlockwise(*cc, pl);
    OffsetResult r = offsetCurve(*cc, pl, by, OffsetCorner::Sharp, tol);
    if (r.curves.empty()) return why = "the outline is too small to be drawn in by " + short6(by) + (r.why.empty() ? "" : ": " + r.why), nullptr;
    size_t best = 0;
    double bestLen = -1;
    for (size_t i = 0; i < r.curves.size(); ++i) {
        const double len = r.curves[i]->BoundingBox().Diagonal().Length();
        if (r.curves[i]->IsClosed() && len > bestLen) bestLen = len, best = i;
    }
    if (bestLen < 0) return why = "the outline drawn in by " + short6(by) + " does not close", nullptr;
    return std::move(r.curves[best]);
}

// ---- the cutter -------------------------------------------------------------------------------------------------------

std::unique_ptr<ON_Brep> prism(const ON_Curve& outline, const ON_Plane& pl, double top, double bottom, double taperDeg, bool fromBottom,
                               double tol, std::string& why)
{
    const ON_3dVector n = pl.zaxis;
    std::unique_ptr<ON_Curve> c(outline.DuplicateCurve());
    c->Translate(n * (fromBottom ? bottom : top));
    const ON_3dVector v = n * (fromBottom ? (top - bottom) : (bottom - top));
    std::unique_ptr<ON_Brep> b;
    if (std::abs(taperDeg) > 1e-9) b = extrudeCurveTapered(*c, v, taperDeg * ON_PI / 180.0, false, true, tol, why);
    else b = extrudeCurve(*c, v, true, tol, why);
    if (!b) return nullptr;
    if (!b->IsSolid()) return why = "the cutter could not be closed (" + (why.empty() ? std::string("its outline may cross itself") : why) + ")", nullptr;
    outward(*b);
    return b;
}

// The heights (along the plane's normal) of the target's surface over the outline: the highest and the lowest.
void surfaceHeights(const ON_Brep& body, const ON_Curve& outline, const ON_Plane& pl, double& hi, double& lo)
{
    const ON_3dVector n = pl.zaxis;
    const double R = std::max(1.0, body.BoundingBox().Diagonal().Length() + outline.BoundingBox().Diagonal().Length()) * 2;
    std::vector<ON_3dPoint> pts{pl.origin};
    const ON_Interval d = outline.Domain();
    for (int i = 0; i < 48; ++i) pts.push_back(outline.PointAt(d.ParameterAt(i / 48.0)));
    ON_BoundingBox ob = outline.BoundingBox();
    pts.push_back(ob.Center());
    bool any = false;
    for (ON_3dPoint& p : pts) p = p + n * R;
    // Card DCUT-4: one mesh for all 50 rays (each rayToBrep meshed the body again: a second cut on a solid with holes
    // took seconds).
    for (const double t : raysToBrep(body, pts, -n, 2 * R)) {
        if (t < 0) continue;
        const double h = R - t;
        if (!any) hi = lo = h, any = true;
        hi = std::max(hi, h), lo = std::min(lo, h);
    }
    if (!any) hi = lo = 0;
}

// The copies' transforms: the row, the turns round the radial centre, then each mirror of all so far.
std::vector<ON_Xform> copyTransforms(const CutSpec& s, const ON_3dPoint& radialCentre)
{
    std::vector<ON_Xform> xs{ON_Xform::IdentityTransformation};
    if (s.arrayCount > 1 && std::abs(s.arraySpacing) > 0) {
        const ON_3dVector dir = s.arrayAxis == 1 ? s.plane.yaxis : s.plane.xaxis;
        for (int i = 1; i < s.arrayCount; ++i) xs.push_back(ON_Xform::TranslationTransformation(dir * (s.arraySpacing * i)));
    }
    // Card DCUT-4: rows of the row (a grid), along the plane's other axis.
    if (s.arrayRows > 1 && std::abs(s.arrayRowSpacing) > 0) {
        const ON_3dVector dir = s.arrayAxis == 1 ? s.plane.xaxis : s.plane.yaxis;
        const std::vector<ON_Xform> row = xs;
        for (int j = 1; j < s.arrayRows; ++j)
            for (const ON_Xform& x : row) xs.push_back(ON_Xform::TranslationTransformation(dir * (s.arrayRowSpacing * j)) * x);
    }
    if (s.radialCount > 1) {
        // Card DCUT-4: over a total angle (all round: evenly; an arc: from end to end), about an axis of its own, each copy
        // turned to face the centre or only moved there (kept as drawn).
        const double total = (std::abs(s.radialAngle) > 1e-9 ? s.radialAngle : 360.0) * ON_PI / 180.0;
        const bool full = std::abs(std::abs(total) - 2 * ON_PI) < 1e-9 || std::abs(total) > 2 * ON_PI;
        const double step = full ? total / s.radialCount : total / (s.radialCount - 1);
        ON_3dVector axis = s.radialAxis.Length() > 0 ? s.radialAxis : s.plane.zaxis;
        axis = unitOr(axis, s.plane.zaxis);
        const std::vector<ON_Xform> row = xs;
        for (int j = 1; j < s.radialCount; ++j) {
            ON_Xform r;
            r.Rotation(step * j, axis, radialCentre);
            if (!s.radialTurn) {
                const ON_3dPoint p0 = s.plane.origin;
                r = ON_Xform::TranslationTransformation((r * p0) - p0);
            }
            for (const ON_Xform& x : row) xs.push_back(r * x);
        }
    }
    for (const ON_Plane& m : s.mirrors) {
        ON_Xform mx;
        mx.Mirror(m.origin, m.zaxis);
        const std::vector<ON_Xform> so = xs;
        for (const ON_Xform& x : so) xs.push_back(mx * x);
    }
    return xs;
}

}  // namespace (DrawCut follow-up 2: the frame helpers are public)

const char* cutFrameName(CutFrame f)
{
    switch (f) {
    case CutFrame::World: return "World";
    case CutFrame::CPlane: return "CPlane";
    default: return "Object";
    }
}

std::optional<CutFrame> cutFrameNamed(const std::string& s)
{
    std::string t;
    for (char ch : s) t += char(std::tolower(static_cast<unsigned char>(ch)));
    if (t == "object" || t == "local") return CutFrame::Object;
    if (t == "world") return CutFrame::World;
    if (t == "cplane") return CutFrame::CPlane;
    return std::nullopt;
}

namespace {

// The points an object's shape is made of (control points, a SubD's cage, a mesh's vertices), for the axes it lies along.
std::vector<ON_3dPoint> shapePoints(const ON_Geometry& g)
{
    std::vector<ON_3dPoint> out;
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) {
        for (int i = 0; i < m->VertexCount(); ++i) out.push_back(ON_3dPoint(m->m_V[i]));
        return out;
    }
    if (const ON_SubD* d = ON_SubD::Cast(&g)) {
        ON_SubDVertexIterator vi(*d);
        for (const ON_SubDVertex* v = vi.FirstVertex(); v; v = vi.NextVertex()) out.push_back(v->ControlNetPoint());
        return out;
    }
    auto b = brepForm(g);
    if (!b) return out;
    for (int f = 0; f < b->m_S.Count(); ++f) {
        ON_NurbsSurface ns;
        if (!b->m_S[f] || !b->m_S[f]->GetNurbForm(ns)) continue;
        for (int i = 0; i < ns.CVCount(0); ++i)
            for (int j = 0; j < ns.CVCount(1); ++j) {
                ON_3dPoint p;
                if (ns.GetCV(i, j, p)) out.push_back(p);
            }
    }
    return out;
}

// The box of `g` in the frame `f` (its corners in f's coordinates).
ON_BoundingBox boxIn(const ON_Geometry& g, const ON_Plane& f)
{
    ON_Xform x;
    x.ChangeBasis(ON_Plane::World_xy, f);  // world coordinates to f's
    ON_BoundingBox bb;
    if (!g.GetTightBoundingBox(bb, false, &x)) bb = ON_BoundingBox();
    return bb;
}

bool isWorldFrame(const ON_Plane& p)
{
    return (p.xaxis - ON_3dVector::XAxis).Length() < 1e-9 && (p.yaxis - ON_3dVector::YAxis).Length() < 1e-9 &&
           (p.zaxis - ON_3dVector::ZAxis).Length() < 1e-9;
}

}  // namespace

ON_Plane objectFrameOf(const ON_Geometry& g, const ON_Plane& stored)
{
    ON_Plane f = ON_Plane::World_xy;
    if (stored.IsValid() && !isWorldFrame(stored)) {
        f = stored;
    } else {
        // The axes the shape lies along (its points' spread), kept when they fit it clearly tighter than the world's (an
        // ellipsoid made leaning, a part brought in turned); a box, a sphere or an L shape keeps the world's.
        const std::vector<ON_3dPoint> pts = shapePoints(g);
        if (pts.size() >= 4) {
            ON_3dPoint c(0, 0, 0);
            for (const ON_3dPoint& p : pts) c += p;
            c = c / double(pts.size());
            double xx = 0, yy = 0, zz = 0, xy = 0, yz = 0, zx = 0;
            for (const ON_3dPoint& p : pts) {
                const ON_3dVector d = p - c;
                xx += d.x * d.x, yy += d.y * d.y, zz += d.z * d.z, xy += d.x * d.y, yz += d.y * d.z, zx += d.z * d.x;
            }
            double ev[3];
            ON_3dVector E[3];
            if (ON_Sym3x3EigenSolver(xx, yy, zz, xy, yz, zx, &ev[0], E[0], &ev[1], E[1], &ev[2], E[2])) {
                // Each axis given to the world axis it lies nearest (pointing the same way), so X stays roughly X.
                const ON_3dVector world[3] = {ON_3dVector::XAxis, ON_3dVector::YAxis, ON_3dVector::ZAxis};
                ON_3dVector axis[3];
                bool used[3] = {false, false, false};
                for (int w = 0; w < 3; ++w) {
                    int best = -1;
                    for (int i = 0; i < 3; ++i)
                        if (!used[i] && (best < 0 || std::abs(E[i] * world[w]) > std::abs(E[best] * world[w]))) best = i;
                    used[best] = true;
                    axis[w] = E[best] * world[w] < 0 ? -E[best] : E[best];
                    axis[w].Unitize();
                }
                ON_Plane p(c, axis[0], ON_CrossProduct(axis[2], axis[0]));
                if (p.IsValid()) {
                    const ON_BoundingBox a = boxIn(g, p), w = boxIn(g, ON_Plane::World_xy);
                    auto vol = [](const ON_BoundingBox& b) { return b.IsValid() ? b.Volume() : 0.0; };
                    if (vol(a) > 0 && vol(a) < 0.97 * vol(w)) f = p;
                }
            }
        }
    }
    const ON_BoundingBox bb = boxIn(g, ON_Plane(ON_3dPoint::Origin, f.xaxis, f.yaxis));
    if (bb.IsValid()) {
        const ON_3dPoint m = bb.Center();
        f.origin = ON_3dPoint::Origin + f.xaxis * m.x + f.yaxis * m.y + f.zaxis * m.z;
    } else {
        f.origin = g.BoundingBox().Center();
    }
    f.UpdateEquation();
    return f;
}

ON_Plane cutFrameFor(const Object& target, CutFrame kind, const ON_Plane& cplane)
{
    if (!target.geometry) return ON_Plane::World_xy;
    if (kind == CutFrame::World) {
        ON_Plane w = ON_Plane::World_xy;
        w.origin = target.geometry->BoundingBox().Center();
        w.UpdateEquation();
        return w;
    }
    ON_Plane f = objectFrameOf(*target.geometry, target.frame);
    if (kind == CutFrame::CPlane) {
        f = ON_Plane(f.origin, cplane.xaxis, cplane.yaxis);
        f.UpdateEquation();
    }
    return f;
}

namespace {

ON_3dPoint radialCentreFor(const CutSpec& s, const ON_Brep* target)
{
    if (s.radialCenter.IsValid()) return s.radialCenter;
    if (target) {
        // DrawCut follow-up 2: the middle of the frame the cutter was made in (the object's own: turned with it).
        const ON_3dPoint c = s.frameSet ? s.frame.origin : target->BoundingBox().Center();
        // Card DCUT-4: about an axis of its own (not the plane's normal): the object's middle itself.
        if (s.radialAxis.Length() > 0) {
            ON_3dVector a = s.radialAxis;
            if (a.Unitize() && std::abs(a * s.plane.zaxis) < 0.999) return c;
        }
        return c - s.plane.zaxis * ((c - s.plane.origin) * s.plane.zaxis);
    }
    return s.plane.origin;
}

// The copies of one cutter as one brep of separate shells (mirrored ones turned right way out).
std::unique_ptr<ON_Brep> copiesOf(const ON_Brep& one, const std::vector<ON_Xform>& xs)
{
    auto all = std::make_unique<ON_Brep>();
    for (const ON_Xform& x : xs) {
        ON_Brep c(one);
        c.Transform(x);
        if (x.Determinant() < 0) outward(c);
        all->Append(c);
    }
    return all;
}

// newFaces (HardSurface.h) on only the faces near `region` (the cutter's box): the rest of a big body is untouched by the
// cut, and testing every face's points against every face made a cut on a 1000-face solid take minutes.
std::vector<int> newFacesNear(const ON_Brep& before, const ON_Brep& after, const ON_BoundingBox& region, double tol)
{
    if (!region.IsValid()) return newFaces(before, after, tol);
    ON_BoundingBox r = region;
    const double pad = std::max(100 * tol, 1e-3 * region.Diagonal().Length());
    r.m_min -= ON_3dVector(pad, pad, pad);
    r.m_max += ON_3dVector(pad, pad, pad);
    auto near = [&](const ON_Brep& b) {
        ON_SimpleArray<int> idx;
        for (int f = 0; f < b.m_F.Count(); ++f)
            if (!r.IsDisjoint(b.m_F[f].BoundingBox())) idx.Append(f);  // (Intersection would shrink r)
        return idx;
    };
    const ON_SimpleArray<int> ia = near(after), ib = near(before);
    if (ia.Count() == 0) return {};
    if (ib.Count() == before.m_F.Count()) return newFaces(before, after, tol);
    // `after` stays whole (its faces are sampled on its closed mesh); `before` is cut down to the faces near the cutter,
    // so each point is tested against a few faces; only the faces near the cutter are taken (far ones are untouched).
    std::unique_ptr<ON_Brep> sb(ib.Count() ? before.DuplicateFaces(ib.Count(), ib.Array(), false) : nullptr);
    std::vector<bool> nearAfter(size_t(after.m_F.Count()), false);
    for (int i = 0; i < ia.Count(); ++i) nearAfter[size_t(ia[i])] = true;
    std::vector<int> out;
    if (!sb) {
        for (int i = 0; i < ia.Count(); ++i) out.push_back(ia[i]);
        return out;
    }
    for (int k : newFaces(*sb, after, tol))
        if (k >= 0 && size_t(k) < nearAfter.size() && nearAfter[size_t(k)]) out.push_back(k);
    return out;
}

}  // namespace

// ---- names ----------------------------------------------------------------------------------------------------------------

const char* cutModeName(CutMode m)
{
    switch (m) {
    case CutMode::Cut: return "Cut";
    case CutMode::Join: return "Join";
    case CutMode::Slice: return "Slice";
    case CutMode::Intersect: return "Intersect";
    case CutMode::Inset: return "Inset";
    case CutMode::Knife: return "Knife";
    case CutMode::Make: return "Make";
    case CutMode::Loop: return "Loop";
    case CutMode::Gap: return "Gap";
    }
    return "Cut";
}
const char* cutShapeName(CutShape s)
{
    switch (s) {
    case CutShape::Rect: return "Rect";
    case CutShape::Circle: return "Circle";
    case CutShape::Polygon: return "Polygon";
    case CutShape::Polyline: return "Polyline";
    case CutShape::Custom: return "Custom";
    case CutShape::Curve: return "Curve";
    case CutShape::Ring: return "Ring";
    case CutShape::Plane: return "Plane";
    }
    return "Rect";
}
const char* cutAlignName(CutAlign a)
{
    switch (a) {
    case CutAlign::Surface: return "Surface";
    case CutAlign::View: return "View";
    case CutAlign::CPlane: return "CPlane";
    case CutAlign::Object: return "Object";
    }
    return "Surface";
}
const char* cutSideName(CutSide s)
{
    switch (s) {
    case CutSide::None: return "None";
    case CutSide::Top: return "Top";
    case CutSide::Bottom: return "Bottom";
    case CutSide::Both: return "Both";
    }
    return "None";
}
std::optional<CutMode> cutModeNamed(const std::string& s)
{
    const std::string t = lower(trim(s));
    if (t == "cut" || t == "difference") return CutMode::Cut;
    if (t == "join" || t == "union" || t == "add") return CutMode::Join;
    if (t == "slice") return CutMode::Slice;
    if (t == "intersect" || t == "intersection") return CutMode::Intersect;
    if (t == "inset") return CutMode::Inset;
    if (t == "knife" || t == "score") return CutMode::Knife;
    if (t == "make") return CutMode::Make;
    if (t == "loop" || t == "around" || t == "seam") return CutMode::Loop;
    if (t == "gap" || t == "panel" || t == "panels" || t == "split") return CutMode::Gap;  // card MTOOLS
    return std::nullopt;
}
std::optional<CutShape> cutShapeNamed(const std::string& s)
{
    const std::string t = lower(trim(s));
    if (t == "rect" || t == "rectangle" || t == "box") return CutShape::Rect;
    if (t == "circle" || t == "round") return CutShape::Circle;
    if (t == "polygon" || t == "ngon") return CutShape::Polygon;
    if (t == "polyline" || t == "line") return CutShape::Polyline;
    if (t == "custom") return CutShape::Custom;
    if (t == "curve" || t == "nurbs" || t == "freeform") return CutShape::Curve;  // card DCUT-4
    if (t == "ring" || t == "annulus") return CutShape::Ring;
    if (t == "plane" || t == "slab" || t == "halfspace") return CutShape::Plane;  // card MTOOLS
    return std::nullopt;
}
std::optional<CutAlign> cutAlignNamed(const std::string& s)
{
    const std::string t = lower(trim(s));
    if (t == "surface" || t == "face") return CutAlign::Surface;
    if (t == "view") return CutAlign::View;
    if (t == "cplane") return CutAlign::CPlane;
    if (t == "object") return CutAlign::Object;
    return std::nullopt;
}
const char* cutCornerName(CutCorner c)
{
    switch (c) {
    case CutCorner::Auto: return "Auto";
    case CutCorner::Sharp: return "Sharp";
    case CutCorner::Round: return "Round";
    case CutCorner::Chamfer: return "Chamfer";
    }
    return "Auto";
}
std::optional<CutCorner> cutCornerNamed(const std::string& s)
{
    const std::string t = lower(trim(s));
    if (t == "auto" || t.empty()) return CutCorner::Auto;
    if (t == "sharp" || t == "none" || t == "no") return CutCorner::Sharp;
    if (t == "round" || t == "fillet" || t == "rounded") return CutCorner::Round;
    if (t == "chamfer" || t == "bevel" || t == "chamfered") return CutCorner::Chamfer;
    return std::nullopt;
}
const char* loopProfileName(LoopProfile p)
{
    switch (p) {
    case LoopProfile::Square: return "Square";
    case LoopProfile::Round: return "Round";
    case LoopProfile::V: return "V";
    }
    return "Square";
}
std::optional<LoopProfile> loopProfileNamed(const std::string& s)
{
    const std::string t = lower(trim(s));
    if (t == "square" || t == "flat" || t == "box") return LoopProfile::Square;
    if (t == "round" || t == "u") return LoopProfile::Round;
    if (t == "v" || t == "vee") return LoopProfile::V;
    return std::nullopt;
}
std::optional<CutSide> cutSideNamed(const std::string& s)
{
    const std::string t = lower(trim(s));
    if (t == "none" || t.empty() || t == "no") return CutSide::None;
    if (t == "top") return CutSide::Top;
    if (t == "bottom") return CutSide::Bottom;
    if (t == "both") return CutSide::Both;
    return std::nullopt;
}

// ---- the recipe as text -----------------------------------------------------------------------------------------------

namespace {

std::string ptText(const ON_3dPoint& p) { return g17(p.x) + "," + g17(p.y) + "," + g17(p.z); }
std::string vecText(const ON_3dVector& v) { return g17(v.x) + "," + g17(v.y) + "," + g17(v.z); }

std::string curveText(const ON_Curve& c)
{
    ON_NurbsCurve nc;
    if (!c.GetNurbForm(nc)) return {};
    std::string s = std::to_string(nc.Order()) + ":" + std::to_string(nc.CVCount()) + ":" + (nc.IsRational() ? "1" : "0") + ":";
    for (int i = 0; i < nc.CVCount(); ++i) {
        const double* cv = nc.CV(i);
        const int dim = nc.IsRational() ? 4 : 3;
        for (int k = 0; k < dim; ++k) s += (i || k ? "," : "") + g17(cv[k]);
    }
    s += ":";
    for (int i = 0; i < nc.KnotCount(); ++i) s += (i ? "," : "") + g17(nc.Knot(i));
    return s;
}

std::shared_ptr<const ON_Curve> curveFromText(const std::string& t)
{
    const auto parts = split(t, ':');
    if (parts.size() != 5) return nullptr;
    const int order = std::atoi(parts[0].c_str()), count = std::atoi(parts[1].c_str());
    const bool rat = parts[2] == "1";
    const auto cvs = numbers(parts[3]), knots = numbers(parts[4]);
    const int dim = rat ? 4 : 3;
    if (order < 2 || count < order || int(cvs.size()) != count * dim || int(knots.size()) != order + count - 2) return nullptr;
    auto nc = std::make_shared<ON_NurbsCurve>(3, rat, order, count);
    for (int i = 0; i < count; ++i) {
        double* cv = nc->CV(i);
        for (int k = 0; k < dim; ++k) cv[k] = cvs[size_t(i * dim + k)];
    }
    for (int i = 0; i < int(knots.size()); ++i) nc->m_knot[i] = knots[size_t(i)];
    if (!nc->IsValid()) return nullptr;
    return nc;
}

}  // namespace

std::string cutSpecText(const CutSpec& s)
{
    std::string t = std::string("Mode=") + cutModeName(s.mode) + ";Shape=" + cutShapeName(s.shape) + ";Align=" + cutAlignName(s.align);
    t += ";Plane=" + ptText(s.plane.origin) + "," + vecText(s.plane.xaxis) + "," + vecText(s.plane.yaxis);
    t += ";Size=" + g17(s.width) + "," + g17(s.height) + ";Angle=" + g17(s.angle) + ";From=" + (s.fromCenter ? "Center" : "Corner");
    t += ";Radius=" + g17(s.radius) + ";Sides=" + std::to_string(s.sides);
    if (!s.points.empty()) {
        t += ";Points=";
        for (size_t i = 0; i < s.points.size(); ++i) t += (i ? "|" : "") + g17(s.points[i].x) + "," + g17(s.points[i].y);
    }
    t += std::string(";Closed=") + (s.closed ? "Yes" : "No");
    if (s.custom) t += ";Curve=" + curveText(*s.custom) + (s.customLocal ? ";CurveLocal=Yes" : "");
    t += ";Depth=" + (s.depthKind == CutDepth::Through ? std::string("Through") : s.depthKind == CutDepth::ToFace ? std::string("ToFace") : g17(s.depth));
    t += ";Offset=" + g17(s.offset) + ";Fillet=" + g17(s.fillet) + ";Chamfer=" + g17(s.chamfer) + ";Side=" + cutSideName(s.side);
    t += ";EdgeFillet=" + g17(s.edgeFillet) + ";Taper=" + g17(s.taper) + ";Wedge=" + g17(s.wedge) + ";Thickness=" + g17(s.thickness);
    t += ";Gap=" + g17(s.gap) + ";Array=" + std::to_string(s.arrayCount) + "," + g17(s.arraySpacing) + "," + (s.arrayAxis == 1 ? "Y" : "X");
    t += ";Radial=" + std::to_string(s.radialCount);
    if (s.radialCenter.IsValid()) t += ";RadialCenter=" + ptText(s.radialCenter);
    // Card DCUT-4 (written only when set, so older recipes read the same).
    if (s.corner != CutCorner::Auto) t += std::string(";Corner=") + cutCornerName(s.corner) + ";CornerSize=" + g17(s.cornerSize);
    if (s.arrayRows > 1) t += ";Rows=" + std::to_string(s.arrayRows) + "," + g17(s.arrayRowSpacing);
    if (s.radialCount > 1 && (std::abs(s.radialAngle - 360) > 1e-9 || !s.radialTurn))
        t += ";RadialAngle=" + g17(s.radialAngle) + std::string(";RadialTurn=") + (s.radialTurn ? "Yes" : "No");
    if (s.radialAxis.Length() > 0) t += ";RadialAxis=" + vecText(s.radialAxis);
    if (s.shape == CutShape::Curve) t += std::string(";CurveKind=") + (s.curveThrough ? "Through" : "Control");
    if (s.shape == CutShape::Ring) t += ";RingWidth=" + g17(s.ringWidth) + ";Inner=" + g17(s.ringInner);
    if (s.mode == CutMode::Loop)
        t += ";LoopWidth=" + g17(s.loopWidth) + ";Profile=" + loopProfileName(s.profile) + ";LoopPlane=" + (s.loopAcross ? "Across" : "Face") +
             ";LoopOffset=" + g17(s.loopOffset);
    if (!s.mirrors.empty()) {
        t += ";Mirror=";
        for (size_t i = 0; i < s.mirrors.size(); ++i) t += (i ? "|" : "") + ptText(s.mirrors[i].origin) + "," + vecText(s.mirrors[i].zaxis);
    }
    // DrawCut follow-up 2 (written only when set).
    if (s.modFrame != CutFrame::Object) t += std::string(";MirrorFrame=") + cutFrameName(s.modFrame);
    if (s.frameSet) t += ";Frame=" + ptText(s.frame.origin) + "," + vecText(s.frame.xaxis) + "," + vecText(s.frame.yaxis);
    // Card MTOOLS (written only when set).
    if (s.shape == CutShape::Plane) {
        t += ";Tilt=" + g17(s.tilt) + std::string(";Flip=") + (s.flip ? "Yes" : "No");
        if (s.roll != 0) t += ";Roll=" + g17(s.roll);
        if (s.spin != 0) t += ";Spin=" + g17(s.spin);
        if (s.slide.Length() > 0) t += ";Slide=" + g17(s.slide.x) + "," + g17(s.slide.y);
    }
    if (s.mode == CutMode::Gap && !s.lipSharp) t += ";Lip=Soft";
    t += std::string(";Live=") + (s.live ? "Yes" : "No");
    if (!s.targetUuid.empty()) t += ";Target=" + s.targetUuid;
    return t;
}

bool cutSpecFromText(const std::string& text, CutSpec& s, std::string& why)
{
    for (const std::string& item : split(text, ';')) {
        if (trim(item).empty()) continue;
        const size_t eq = item.find('=');
        if (eq == std::string::npos) return why = "no '=' in '" + item + "'", false;
        const std::string k = lower(trim(item.substr(0, eq))), v = trim(item.substr(eq + 1));
        auto bad = [&] { return why = "bad " + k + " '" + v + "'", false; };
        if (k == "mode") {
            auto m = cutModeNamed(v);
            if (!m) return bad();
            s.mode = *m;
        } else if (k == "shape") {
            auto m = cutShapeNamed(v);
            if (!m) return bad();
            s.shape = *m;
        } else if (k == "align") {
            auto m = cutAlignNamed(v);
            if (!m) return bad();
            s.align = *m;
        } else if (k == "plane") {
            const auto n = numbers(v);
            if (n.size() != 9) return bad();
            s.plane = ON_Plane(ON_3dPoint(n[0], n[1], n[2]), ON_3dVector(n[3], n[4], n[5]), ON_3dVector(n[6], n[7], n[8]));
        } else if (k == "size") {
            const auto n = numbers(v);
            if (n.size() != 2) return bad();
            s.width = n[0], s.height = n[1];
        } else if (k == "angle") {
            s.angle = std::atof(v.c_str());
        } else if (k == "from") {
            s.fromCenter = lower(v) != "corner";
        } else if (k == "radius") {
            s.radius = std::atof(v.c_str());
        } else if (k == "sides") {
            s.sides = std::atoi(v.c_str());
        } else if (k == "points") {
            s.points.clear();
            for (const std::string& p : split(v, '|')) {
                const auto n = numbers(p);
                if (n.size() != 2) return bad();
                s.points.emplace_back(n[0], n[1]);
            }
        } else if (k == "closed") {
            s.closed = lower(v) != "no";
        } else if (k == "curve") {
            s.custom = curveFromText(v);
            if (!s.custom) return bad();
        } else if (k == "curvelocal") {
            s.customLocal = lower(v) != "no";
        } else if (k == "depth") {
            if (lower(v) == "through") s.depthKind = CutDepth::Through;
            else if (lower(v) == "toface") s.depthKind = CutDepth::ToFace;
            else s.depthKind = CutDepth::Value, s.depth = std::atof(v.c_str());
        } else if (k == "offset") {
            s.offset = std::atof(v.c_str());
        } else if (k == "fillet") {
            s.fillet = std::atof(v.c_str());
        } else if (k == "chamfer") {
            s.chamfer = std::atof(v.c_str());
        } else if (k == "side") {
            auto m = cutSideNamed(v);
            if (!m) return bad();
            s.side = *m;
        } else if (k == "edgefillet") {
            s.edgeFillet = std::atof(v.c_str());
        } else if (k == "taper") {
            s.taper = std::atof(v.c_str());
        } else if (k == "wedge") {
            s.wedge = std::atof(v.c_str());
        } else if (k == "thickness") {
            s.thickness = std::atof(v.c_str());
        } else if (k == "gap") {
            s.gap = std::atof(v.c_str());
        } else if (k == "array") {
            const auto p = split(v, ',');
            if (p.size() < 2) return bad();
            s.arrayCount = std::atoi(p[0].c_str());
            s.arraySpacing = std::atof(p[1].c_str());
            s.arrayAxis = p.size() > 2 && lower(trim(p[2])) == "y" ? 1 : 0;
        } else if (k == "radial") {
            s.radialCount = std::atoi(v.c_str());
        } else if (k == "radialcenter") {
            const auto n = numbers(v);
            if (n.size() != 3) return bad();
            s.radialCenter = ON_3dPoint(n[0], n[1], n[2]);
        } else if (k == "mirrorframe") {
            auto f = cutFrameNamed(v);
            if (!f) return bad();
            s.modFrame = *f;
        } else if (k == "frame") {
            const auto n = numbers(v);
            if (n.size() != 9) return bad();
            s.frame = ON_Plane(ON_3dPoint(n[0], n[1], n[2]), ON_3dVector(n[3], n[4], n[5]), ON_3dVector(n[6], n[7], n[8]));
            s.frameSet = s.frame.IsValid();
        } else if (k == "mirror") {
            s.mirrors.clear();
            for (const std::string& p : split(v, '|')) {
                const auto n = numbers(p);
                if (n.size() != 6) return bad();
                s.mirrors.push_back(ON_Plane(ON_3dPoint(n[0], n[1], n[2]), ON_3dVector(n[3], n[4], n[5])));
            }
        } else if (k == "corner") {
            auto m = cutCornerNamed(v);
            if (!m) return bad();
            s.corner = *m;
        } else if (k == "cornersize") {
            s.cornerSize = std::atof(v.c_str());
        } else if (k == "rows") {
            const auto n = numbers(v);
            if (n.size() != 2) return bad();
            s.arrayRows = int(n[0]), s.arrayRowSpacing = n[1];
        } else if (k == "radialangle") {
            s.radialAngle = std::atof(v.c_str());
        } else if (k == "radialturn") {
            s.radialTurn = lower(v) != "no";
        } else if (k == "radialaxis") {
            const auto n = numbers(v);
            if (n.size() != 3) return bad();
            s.radialAxis = ON_3dVector(n[0], n[1], n[2]);
        } else if (k == "curvekind") {
            s.curveThrough = lower(v) != "control";
        } else if (k == "ringwidth") {
            s.ringWidth = std::atof(v.c_str());
        } else if (k == "inner") {
            s.ringInner = std::atof(v.c_str());
        } else if (k == "loopwidth") {
            s.loopWidth = std::atof(v.c_str());
        } else if (k == "profile") {
            auto m = loopProfileNamed(v);
            if (!m) return bad();
            s.profile = *m;
        } else if (k == "loopplane") {
            s.loopAcross = lower(v) != "face";
        } else if (k == "loopoffset") {
            s.loopOffset = std::atof(v.c_str());
        } else if (k == "tilt") {  // card MTOOLS
            s.tilt = std::atof(v.c_str());
        } else if (k == "flip") {
            s.flip = lower(v) == "yes";
        } else if (k == "roll") {  // MTOOLS follow-up
            s.roll = std::atof(v.c_str());
        } else if (k == "spin") {
            s.spin = std::atof(v.c_str());
        } else if (k == "slide") {
            const auto c = v.find(',');
            if (c != std::string::npos) s.slide = ON_2dVector(std::atof(v.substr(0, c).c_str()), std::atof(v.substr(c + 1).c_str()));
        } else if (k == "lip") {
            s.lipSharp = lower(v) != "soft";
        } else if (k == "live") {
            s.live = lower(v) != "no";
        } else if (k == "target") {
            s.targetUuid = v;
        }
    }
    return true;
}

void transformCutSpec(CutSpec& s, const ON_Xform& xf)
{
    const double scale = std::cbrt(std::abs(xf.Determinant()));
    ON_Plane pl = s.plane;
    if (pl.Transform(xf)) {
        // A mirror turns the plane left-handed: keep its normal pointing out of the face, x along the mirrored x.
        if (xf.Determinant() < 0) pl = ON_Plane(pl.origin, pl.xaxis, -pl.yaxis), pl.zaxis = ON_CrossProduct(pl.xaxis, pl.yaxis);
        s.plane = pl;
    }
    if (s.radialCenter.IsValid()) s.radialCenter = xf * s.radialCenter;
    if (s.radialAxis.Length() > 0) {
        ON_3dVector a = xf * s.radialAxis;
        if (a.Unitize()) s.radialAxis = a;
    }
    for (ON_Plane& m : s.mirrors) {
        ON_Plane q = m;
        if (q.Transform(xf)) m = q;
    }
    if (s.frameSet) {  // DrawCut follow-up 2
        ON_Plane q = s.frame;
        if (q.Transform(xf)) s.frame = q;
    }
    if (s.custom && !s.customLocal) {
        std::unique_ptr<ON_Curve> c(s.custom->DuplicateCurve());
        c->Transform(xf);
        s.custom = std::shared_ptr<const ON_Curve>(c.release());
    }
    if (std::abs(scale - 1) > 1e-9 && scale > 0) {
        s.width *= scale, s.height *= scale, s.radius *= scale, s.depth *= scale, s.offset *= scale, s.fillet *= scale, s.slide = s.slide * scale;
        s.chamfer *= scale, s.edgeFillet *= scale, s.thickness *= scale, s.arraySpacing *= scale;
        s.cornerSize *= scale, s.arrayRowSpacing *= scale, s.ringWidth *= scale, s.ringInner *= scale, s.loopWidth *= scale, s.loopOffset *= scale;
        if (s.gap > 0) s.gap *= scale;
        for (ON_2dPoint& p : s.points) p = ON_2dPoint(p.x * scale, p.y * scale);
    }
}

// ---- the plane on a face ----------------------------------------------------------------------------------------------

bool cutPlaneOnFace(const ON_Brep& b, int face, const ON_3dPoint& near, ON_Plane& out)
{
    if (face < 0 || face >= b.m_F.Count()) return false;
    const ON_BrepFace& f = b.m_F[face];
    double u = 0, v = 0;
    if (!f.SurfaceOf() || !(nearestOnSurface(*f.SurfaceOf(), near, u, v) >= 0)) {
        const ON_2dPoint m = faceMiddleUv(b, face);
        u = m.x, v = m.y;
    }
    ON_3dPoint p = f.PointAt(u, v);
    ON_3dVector n = outwardNormalAt(b, face, u, v);
    if (!n.Unitize()) return false;
    // On a fine grid: the nearest point is found by steps that can end a last digit apart for a point a last digit apart
    // (a cutter moved and moved back, on Windows), and the same cut must give the same cutter, or the kept Boolean is not
    // found and it is cut again (an ellipsoid's cut moved back: 26 s instead of 0.3).
    for (int k = 0; k < 3; ++k) n[k] = std::round(n[k] * 1e12) / 1e12, p[k] = std::round(p[k] * 1e9) / 1e9;
    if (!n.Unitize()) return false;
    ON_3dVector x;
    if (std::abs(n.z) > 0.9) {
        x = ON_3dVector::XAxis - n * (ON_3dVector::XAxis * n);
    } else {
        x = ON_CrossProduct(ON_3dVector::ZAxis, n);  // level, to the right seen from outside
    }
    if (!x.Unitize()) return false;
    const ON_3dVector y = ON_CrossProduct(n, x);
    out = ON_Plane(p, x, y);
    return out.IsValid();
}

// ---- outline ----------------------------------------------------------------------------------------------------------

std::unique_ptr<ON_Curve> cutOutline(const CutSpec& s, double tol, std::string& why)
{
    if (s.mode == CutMode::Gap && s.shape != CutShape::Plane && std::abs(s.thickness - gapWidthOf(s)) > 1e-12) {
        // Card MTOOLS: a gap is a slot as wide as the gap along the line drawn.
        CutSpec t = s;
        t.thickness = gapWidthOf(s);
        t.fillet = t.chamfer = 0;  // those round the gap's lips (rimOf), not the line's corners (Corner= does)
        return cutOutline(t, tol, why);
    }
    const ON_Plane& pl = s.plane;
    std::vector<ON_2dPoint> poly;
    std::unique_ptr<ON_Curve> c;
    switch (s.shape) {
    case CutShape::Rect: {
        if (!(s.width > tol) || !(s.height > tol)) return why = "Size= must be two lengths above zero (width,height)", nullptr;
        const double a = s.angle * ON_PI / 180.0, ca = std::cos(a), sa = std::sin(a);
        const double x0 = s.fromCenter ? -s.width / 2 : 0, y0 = s.fromCenter ? -s.height / 2 : 0;
        for (const ON_2dPoint& q : {ON_2dPoint(x0, y0), ON_2dPoint(x0 + s.width, y0), ON_2dPoint(x0 + s.width, y0 + s.height), ON_2dPoint(x0, y0 + s.height)})
            poly.emplace_back(q.x * ca - q.y * sa, q.x * sa + q.y * ca);
        break;
    }
    case CutShape::Polygon: {
        if (!(s.radius > tol) || s.sides < 3) return why = "Polygon needs Radius= above zero and Sides= of 3 or more", nullptr;
        const double a0 = s.angle * ON_PI / 180.0;
        for (int i = 0; i < s.sides; ++i) {
            const double a = a0 + 2 * ON_PI * i / s.sides;
            poly.emplace_back(s.radius * std::cos(a), s.radius * std::sin(a));
        }
        break;
    }
    case CutShape::Circle: {
        if (!(s.radius > tol)) return why = "Circle needs Radius= above zero", nullptr;
        ON_Circle circ(pl, s.radius);
        c = std::make_unique<ON_ArcCurve>(circ);
        break;
    }
    case CutShape::Ring:  // card DCUT-4: its outer circle (buildCutter takes the inner one out)
        if (!(s.radius > tol)) return why = "Ring needs Radius= above zero (its outer radius)", nullptr;
        if (!(ringWidthOf(s) > tol) || ringWidthOf(s) >= s.radius - tol) return why = "Ring's width (RingWidth= or Inner=) must be above zero and less than its radius", nullptr;
        c = std::make_unique<ON_ArcCurve>(ON_Circle(pl, s.radius));
        break;
    case CutShape::Curve: {  // card DCUT-4: a free curve through (or controlled by) the points
        std::vector<ON_2dPoint> pts = s.points;
        pts.erase(std::unique(pts.begin(), pts.end(), [&](const ON_2dPoint& a, const ON_2dPoint& b) { return a.DistanceTo(b) <= tol; }), pts.end());
        bool closed = s.closed;
        if (pts.size() > 3 && pts.front().DistanceTo(pts.back()) <= tol) pts.pop_back(), closed = true;
        if (pts.size() < (closed ? 3u : 2u)) return why = "Shape=Curve needs Points= x,y;x,y;... (two or more; three when closed)", nullptr;
        std::vector<ON_3dPoint> w;
        for (const ON_2dPoint& q : pts) w.push_back(pl.PointAt(q.x, q.y));
        std::unique_ptr<ON_NurbsCurve> nc = s.curveThrough ? curveThroughPoints(w, 3, closed) : curveFromControlPoints(w, 3, closed);
        if (!nc) return why = "the curve could not be made from these points (two in one place?)", nullptr;
        if (!closed) {
            if (!(s.thickness > tol)) return why = "an open curve needs Thickness= (the width of the curved slot it cuts)", nullptr;
            return band(*nc, pl, s.thickness, tol, why);
        }
        c = std::move(nc);
        break;
    }
    case CutShape::Polyline: {
        std::vector<ON_2dPoint> pts = s.points;
        // Points given twice in a row count once; the last equal to the first closes it.
        pts.erase(std::unique(pts.begin(), pts.end(), [&](const ON_2dPoint& a, const ON_2dPoint& b) { return a.DistanceTo(b) <= tol; }), pts.end());
        bool closed = s.closed;
        if (pts.size() > 2 && pts.front().DistanceTo(pts.back()) <= tol) pts.pop_back(), closed = true;
        // A point on the straight line between its neighbours (a corner clicked in the middle of a side, a start point on
        // a side) is dropped: one straight side makes one wall (card DCUT-2).
        dropStraightPoints(pts, closed && pts.size() >= 3, tol);
        if (pts.size() < 2) return why = "Polyline needs Points= x,y;x,y;... (two or more)", nullptr;
        if (closed && pts.size() >= 3) {
            poly = pts;
            break;
        }
        if (!(s.thickness > tol)) return why = "an open polyline needs Thickness= (the width of the slot it cuts)", nullptr;
        // Card DCUT-4: an open line's corners rounded or cut too (rounded at least half the slot's width round, so the
        // slot's inner side stays a curve).
        double shortest = 1e300;
        for (size_t i = 0; i + 1 < pts.size(); ++i) shortest = std::min(shortest, pts[i].DistanceTo(pts[i + 1]));
        CornerFinish cf = cornerFinishOf(s, shortest);
        if (cf.round > 0) cf.round = std::max(cf.round, 0.55 * s.thickness);
        auto centre = roundedPolygon(pl, pts, cf.round, cf.chamfer, false);
        if (!centre) return why = "the open outline could not be made", nullptr;
        return band(*centre, pl, s.thickness, tol, why);
    }
    case CutShape::Plane: {
        // Card MTOOLS: the line drawn, and a square beside it on the side taken away (what the previews and handles show).
        if (s.points.size() < 2 || s.points[0].DistanceTo(s.points[1]) <= tol) return why = "Shape=Plane needs a line: two points on the face (Points=x,y;x,y)", nullptr;
        const ON_2dPoint a = s.points[0], b = s.points[1];
        ON_2dVector n(-(b.y - a.y), b.x - a.x);
        if (s.flip) n = -n;
        n = 0.5 * n;
        poly = {a, b, ON_2dPoint(b.x + n.x, b.y + n.y), ON_2dPoint(a.x + n.x, a.y + n.y)};
        break;
    }
    case CutShape::Custom: {
        if (!s.custom) return why = "Shape=Custom needs Curve=#id (a closed curve) or a cutter before it", nullptr;
        c.reset(s.custom->DuplicateCurve());
        if (s.customLocal) {
            ON_Xform place;
            place.Rotation(ON_xy_plane, pl);
            c->Transform(place);
        }
        ON_Xform proj;
        proj.PlanarProjection(pl);
        c->Transform(proj);
        // Card DCUT-4: a custom outline's corners rounded or cut too: a polyline's by its points, any other curve's sharp
        // corners rounded (FilletCorners).
        const bool closedC = c->IsClosed() != 0;
        const ON_BoundingBox cbb = c->BoundingBox();
        ON_SimpleArray<ON_3dPoint> vp;
        if (c->IsPolyline(&vp) >= (closedC ? 4 : 3)) {
            std::vector<ON_2dPoint> pts;
            for (int i = 0; i < vp.Count(); ++i) {
                double x = 0, y = 0;
                pl.ClosestPointTo(vp[i], &x, &y);
                pts.emplace_back(x, y);
            }
            if (closedC) pts.pop_back();
            double shortest = 1e300;
            for (size_t i = 0; i + 1 < pts.size(); ++i) shortest = std::min(shortest, pts[i].DistanceTo(pts[i + 1]));
            CornerFinish cf = cornerFinishOf(s, shortest);
            if (!closedC && cf.round > 0) cf.round = std::max(cf.round, 0.55 * s.thickness);
            if (cf.round > 0 || cf.chamfer > 0) {
                if (closedC) {
                    poly = pts;  // rounded below
                    break;
                }
                if (auto rc = roundedPolygon(pl, pts, cf.round, cf.chamfer, false)) c = std::move(rc);
            }
        } else {
            const double shorter = std::min(cbb.m_max.x - cbb.m_min.x, std::min(cbb.m_max.y - cbb.m_min.y, cbb.m_max.z - cbb.m_min.z));
            const double extent = std::max(shorter, 0.2 * cbb.Diagonal().Length());
            const CornerFinish cf = cornerFinishOf(s, extent);
            if (cf.round > 0) {
                CornersResult cr = filletCorners(*c, closedC ? cf.round : std::max(cf.round, 0.55 * s.thickness), tol, 1.0 * ON_PI / 180.0);
                if (cr.curve) c = std::move(cr.curve);
            }
        }
        if (!c->IsClosed()) {
            if (!(s.thickness > tol)) return why = "the custom curve is open: give Thickness= (a slot along it) or a closed curve", nullptr;
            return band(*c, pl, s.thickness, tol, why);
        }
        break;
    }
    }
    if (!poly.empty()) {
        double shortest = 1e300;
        for (size_t i = 0; i < poly.size(); ++i) shortest = std::min(shortest, poly[i].DistanceTo(poly[(i + 1) % poly.size()]));
        const CornerFinish cf = cornerFinishOf(s, shortest);
        c = roundedPolygon(pl, poly, cf.round, cf.chamfer);
        if (!c) return why = "the outline could not be made", nullptr;
    }
    if (!c || !c->IsClosed()) return why = "the outline is not closed", nullptr;
    anticlockwise(*c, pl);
    return c;
}

// ---- card DCUT-4: corners, ring, loop ---------------------------------------------------------------------------------

CornerFinish cornerFinishOf(const CutSpec& s, double shorterSide)
{
    CornerFinish f;
    const double automatic = shorterSide > 0 && shorterSide < 1e299 ? 0.15 * shorterSide : 0;
    switch (s.corner) {
    case CutCorner::Auto: f.round = s.fillet, f.chamfer = s.fillet > 0 ? 0 : s.chamfer; break;
    case CutCorner::Sharp: break;
    case CutCorner::Round: f.round = s.cornerSize > 0 ? s.cornerSize : automatic; break;
    case CutCorner::Chamfer: f.chamfer = s.cornerSize > 0 ? s.cornerSize : automatic; break;
    }
    return f;
}

double ringWidthOf(const CutSpec& s)
{
    if (s.ringWidth > 0) return s.ringWidth;
    if (s.ringInner > 0) return s.radius - s.ringInner;
    if (s.thickness > 0) return s.thickness;
    return 0.25 * s.radius;
}

double loopWidthOf(const CutSpec& s, const ON_BoundingBox& target)
{
    if (s.loopWidth > 0) return s.loopWidth;
    // About a fiftieth of the object, rounded to 1, 2 or 5 times a power of ten.
    const double x = std::max(1e-6, target.IsValid() ? target.Diagonal().Length() / 50 : 1.0);
    const double p = std::pow(10.0, std::floor(std::log10(x)));
    const double q = x / p;
    return p * (q < 1.5 ? 1 : q < 3.5 ? 2 : q < 7.5 ? 5 : 10);
}

double loopDepthOf(const CutSpec& s, const ON_BoundingBox& target)
{
    if (s.depthKind == CutDepth::Value && s.depth > 0) return s.depth;
    return loopWidthOf(s, target) / 2;
}

ON_Plane loopPlaneOf(const CutSpec& s)
{
    const ON_Plane& pl = s.plane;
    if (!s.loopAcross) {
        ON_Plane q = pl;
        q.origin = pl.origin - pl.zaxis * s.loopOffset;
        q.UpdateEquation();
        return q;
    }
    // Across the face: square to it, along the shape's own y (the shape's x lies in the loop's plane with the normal).
    // x and the face's normal span it, so its own normal is the shape's y (against it: z x x).
    return ON_Plane(pl.origin, shapeX(s), pl.zaxis);
}

// ---- buildCutter ----------------------------------------------------------------------------------------------------------

namespace {

// The outline's extent along the plane's x and y (for an array's worked-out spacing).
void outlineExtent(const ON_Curve& c, const ON_Plane& pl, double& ex, double& ey)
{
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    const ON_Interval d = c.Domain();
    for (int i = 0; i <= 96; ++i) {
        double x = 0, y = 0;
        pl.ClosestPointTo(c.PointAt(d.ParameterAt(i / 96.0)), &x, &y);
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    ex = x1 - x0, ey = y1 - y0;
}

// Mode=Loop (card DCUT-4): a ring round the object where the loop's plane cuts it, `w` wide and `d` deep, with its
// profile (square, round, V). Null with `why`.
std::unique_ptr<ON_Brep> loopCutter(const CutSpec& s, const ON_Brep& target, double tol, std::string& why)
{
    ON_Plane lp = loopPlaneOf(s);
    const ON_BoundingBox tb = target.BoundingBox();
    const double w = loopWidthOf(s, tb), d = loopDepthOf(s, tb);
    if (!s.loopAcross && !(s.loopOffset > 0)) {  // a seam along the face: twice its width in from it unless told
        lp.origin = lp.origin - lp.zaxis * (2 * w);
        lp.UpdateEquation();
    }
    if (!(w > tol) || !(d > tol)) return why = "Loop needs a width and a depth above zero", nullptr;
    std::vector<const ON_Geometry*> objs{&target};
    PlaneCut pc = cutWithPlane(objs, lp, tol);
    std::vector<std::unique_ptr<ON_Curve>> loops;
    for (auto& c : pc.curves)
        if (c && c->IsClosed()) loops.push_back(std::move(c));
    if (loops.empty()) return why = "the loop's plane does not go round the object there (no closed section): click nearer its middle or turn it (Rotate90)", nullptr;
    const double margin = std::max(w, 0.05 * tb.Diagonal().Length());
    const double H = w / 2;
    auto all = std::make_unique<ON_Brep>();
    for (const auto& c : loops) {
        std::unique_ptr<ON_Curve> outer = drawnIn(*c, lp, -margin, tol, why);
        std::unique_ptr<ON_Curve> inner = drawnIn(*c, lp, d, tol, why);
        if (!outer) return why = "the loop's outside could not be made: " + why, nullptr;
        std::unique_ptr<ON_Brep> ring;
        if (!inner) {
            // Deeper than the object is thick there: the slab cuts it through.
            ring = prism(*outer, lp, H, -H, 0, false, tol, why);
            if (!ring) return nullptr;
        } else if (s.profile == LoopProfile::V) {
            // The groove's sides meet the surface at +-H and the inner line at the middle: k in per unit of height. The slab
            // stands a little taller (+-Hs, its caps only outside the object); two frusta, each from a little past the middle
            // growing out to past the slab's caps, take away the inside (two cuts, no faces in one plane: those make the
            // Boolean move the tool and fail).
            const double k = 2 * d / w;
            const double delta = std::min(0.25 * H, 0.2 * margin / k);
            const double Hs = H + delta, Hc = Hs + delta;
            auto slab = prism(*outer, lp, Hs, -Hs, 0, false, tol, why);
            if (!slab) return nullptr;
            ring = std::move(slab);
            for (const double sgn : {1.0, -1.0}) {
                std::unique_ptr<ON_Curve> start = drawnIn(*c, lp, d + k * delta, tol, why);
                if (!start) return why = "the V groove is too deep for the object there: " + why, nullptr;
                start->Translate(lp.zaxis * (-sgn * delta));
                auto cone = extrudeCurveTapered(*start, lp.zaxis * (sgn * (Hc + delta)), -std::atan(k), false, true, tol, why);
                if (!cone || !cone->IsSolid()) return why = "the V groove's sides could not be made" + (why.empty() ? std::string() : ": " + why), nullptr;
                outward(*cone);
                BooleanResult r = booleanSolids(*ring, *cone, BooleanOp::Difference, tol);
                if (r.breps.empty()) return why = "the V groove could not be made: " + r.error, nullptr;
                ring = std::move(r.breps.front());
            }
        } else {
            const double r0 = std::min(0.7 * d, 0.95 * H);  // Round: the floor's round meets the sides well inside the surface
            if (s.profile == LoopProfile::Round) {
                // The floor's corners (a box's) rounded first: rounding the floor's edges into a sharp corner fails.
                CornersResult cr = filletCorners(*inner, r0, tol, 1.0 * ON_PI / 180.0);
                if (cr.curve) inner = std::move(cr.curve);
            }
            auto slab = prism(*outer, lp, H, -H, 0, false, tol, why);
            // The core well past the slab's caps (caps a hair apart count as one plane and the Boolean moves the tool).
            const double e = std::max(100 * tol, w);
            auto core = prism(*inner, lp, H + e, -H - e, 0, false, tol, why);
            if (!slab || !core) return nullptr;
            BooleanResult r = booleanSolids(*slab, *core, BooleanOp::Difference, tol);
            if (r.breps.empty()) return why = "the groove could not be made: " + r.error, nullptr;
            ring = std::move(r.breps.front());
            if (s.profile == LoopProfile::Round) {
                // The floor's two edges (the inner wall's, at the slab's faces) rounded: a U-shaped groove.
                std::vector<int> edges;
                for (int ei = 0; ei < ring->m_E.Count(); ++ei) {
                    const ON_BrepEdge& ed = ring->m_E[ei];
                    const ON_3dPoint m = ed.PointAt(ed.Domain().Mid());
                    if (std::abs(std::abs(lp.DistanceTo(m)) - H) > 10 * tol) continue;
                    const ON_3dPoint onOuter = outer->PointAt(closestParameter(*outer, lp.ClosestPointTo(m)));
                    if (onOuter.DistanceTo(lp.ClosestPointTo(m)) > 0.5 * margin) edges.push_back(ei);
                }
                EdgeRoundResult er = finishEdges(*ring, edges, EdgeFinish::Fillet, r0, tol);
                if (!er.brep) er = finishEdges(*ring, edges, EdgeFinish::Fillet, r0 * 0.8, tol);
                if (er.brep) ring = std::move(er.brep);
            }
        }
        outward(*ring);
        all->Append(*ring);
    }
    return all;
}

}  // namespace

bool cutPlaneBase(const CutSpec& s, ON_Plane& out)
{
    if (s.points.size() < 2) return false;
    const ON_3dPoint A = s.plane.PointAt(s.points[0].x, s.points[0].y), B = s.plane.PointAt(s.points[1].x, s.points[1].y);
    ON_3dVector u = B - A;
    if (!u.Unitize()) return false;
    out = ON_Plane(0.5 * (A + B), u, -s.plane.zaxis);  // y straight into the face, z = u x y: the line's left
    return out.IsValid();
}

namespace {

ON_3dVector turned(const ON_3dVector& v, double deg, const ON_3dVector& axis)
{
    ON_Xform r;
    r.Rotation(deg * ON_PI / 180.0, axis, ON_3dPoint::Origin);
    ON_3dVector out = v;
    out.Transform(r);
    return out;
}

}  // namespace

bool cutPlaneOf(const CutSpec& s, ON_Plane& out)
{
    ON_Plane b;
    if (!cutPlaneBase(s, b)) return false;
    // Turned about its own axes in turn: x by Tilt (leaning towards the line's left), the new y by Roll, the new z by Spin.
    ON_3dVector x = b.xaxis, y = b.yaxis, z = b.zaxis;
    y = turned(y, s.tilt, x), z = turned(z, s.tilt, x);
    x = turned(x, s.roll, y), z = turned(z, s.roll, y);
    x = turned(x, s.spin, z), y = turned(y, s.spin, z);
    if (!x.Unitize() || !y.Unitize()) return false;
    if (s.flip) y = -y;  // z = x cross y: the side taken away
    const ON_3dVector n = ON_CrossProduct(x, y);
    out = ON_Plane(b.origin + s.slide.x * x + s.slide.y * (s.flip ? -y : y) + s.offset * n, x, y);
    return out.IsValid();
}

bool setPlaneAngles(CutSpec& s, const ON_3dVector& x0, const ON_3dVector& y0)
{
    ON_Plane b;
    if (!cutPlaneBase(s, b)) return false;
    ON_3dVector x = x0, y = y0;
    if (!x.Unitize() || !y.Unitize() || std::abs(x * y) > 1e-6) return false;
    const ON_3dVector z = ON_CrossProduct(x, y);
    // M = B^T F = Rx(tilt) Ry(roll) Rz(spin): the frame's axes in the base frame's.
    const ON_3dVector B[3] = {b.xaxis, b.yaxis, b.zaxis}, F[3] = {x, y, z};
    double M[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) M[i][j] = B[i] * F[j];
    const double r = std::asin(std::clamp(M[0][2], -1.0, 1.0));
    double t = 0, sp = 0;
    if (std::abs(M[0][2]) < 1 - 1e-9) {
        t = std::atan2(-M[1][2], M[2][2]);
        sp = std::atan2(-M[0][1], M[0][0]);
    } else {  // rolled a quarter turn: tilt and spin turn about one axis; all of it called spin
        sp = std::atan2(M[1][0], M[1][1]);
    }
    auto deg = [](double a) {
        const double d = a * 180.0 / ON_PI;
        return std::abs(d) < 1e-9 ? 0.0 : d;
    };
    s.tilt = deg(t), s.roll = deg(r), s.spin = deg(sp);
    return true;
}

std::vector<ON_3dPoint> planeInBox(const ON_Plane& p, const ON_BoundingBox& box0, double margin)
{
    std::vector<ON_3dPoint> out;
    if (!box0.IsValid()) return out;
    ON_BoundingBox box = box0;
    box.m_min -= ON_3dVector(margin, margin, margin), box.m_max += ON_3dVector(margin, margin, margin);
    ON_3dPoint c[8];
    box.GetCorners(c);
    static const int E[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    std::vector<ON_3dPoint> hits;
    for (const auto& e : E) {
        const double da = (c[e[0]] - p.origin) * p.zaxis, db = (c[e[1]] - p.origin) * p.zaxis;
        if ((da < 0) == (db < 0) || da == db) continue;
        hits.push_back(c[e[0]] + (c[e[1]] - c[e[0]]) * (da / (da - db)));
    }
    if (hits.size() < 3) return out;
    ON_3dPoint mid(0, 0, 0);
    for (const auto& h : hits) mid += h / double(hits.size());
    std::sort(hits.begin(), hits.end(), [&](const ON_3dPoint& a, const ON_3dPoint& b) {
        const ON_3dVector va = a - mid, vb = b - mid;
        return std::atan2(va * p.yaxis, va * p.xaxis) < std::atan2(vb * p.yaxis, vb * p.xaxis);
    });
    for (const auto& h : hits)
        if (out.empty() || out.back().DistanceTo(h) > 1e-9) out.push_back(h);
    return out;
}

double gapWidthOf(const CutSpec& s) { return s.gap > 0 ? s.gap : s.thickness > 0 ? s.thickness : 0.5; }

long cutCopyCount(const CutSpec& s)
{
    long n = long(std::max(1, s.arrayCount)) * long(std::max(1, s.arrayRows)) * long(std::max(1, s.radialCount));
    for (size_t i = 0; i < s.mirrors.size() && n < 1000000; ++i) n *= 2;
    return n;
}

std::vector<ON_Xform> cutCopyTransforms(const CutSpec& s, const ON_Brep* target, double tol)
{
    std::string why;
    CutSpec t = s;
    if ((s.arrayCount > 1 && !(std::abs(s.arraySpacing) > 0)) || (s.arrayRows > 1 && !(std::abs(s.arrayRowSpacing) > 0))) {
        double ex = 0, ey = 0;
        if (s.mode == CutMode::Loop) {
            const double w = loopWidthOf(s, target ? target->BoundingBox() : ON_BoundingBox());
            ex = ey = w;
        } else if (auto c = cutOutline(s, tol, why)) {
            outlineExtent(*c, s.plane, ex, ey);
        }
        const double along = s.arrayAxis == 1 ? ey : ex, across = s.arrayAxis == 1 ? ex : ey;
        if (!(std::abs(t.arraySpacing) > 0)) t.arraySpacing = 1.5 * along;
        if (!(std::abs(t.arrayRowSpacing) > 0)) t.arrayRowSpacing = 1.5 * across;
    }
    return copyTransforms(t, radialCentreFor(t, target));
}

CutterBuild buildCutter(const CutSpec& s, const ON_Brep* target, double tol)
{
    CutterBuild out;
    std::string why;
    auto fail = [&](const std::string& w) {
        out.solid.reset();
        out.inner.reset();
        out.why = w;
        return std::move(out);
    };
    // DrawCut follow-up 2: Array x Rows x Radial x 2 per Mirror copies, capped (each is a Boolean tool).
    if (const long n = cutCopyCount(s); n > kMaxCutCopies)
        return fail("Array, Radial and Mirror make " + std::to_string(n) + " copies of this cutter; at most " + std::to_string(kMaxCutCopies) +
                    " (fewer copies, or two cutters)");
    if (s.mode == CutMode::Loop) {  // card DCUT-4: a groove all round where a plane cuts the object
        if (!target) return fail("Mode=Loop goes round an object: pick one (it needs the object to find the loop)");
        auto ring = loopCutter(s, *target, tol, why);
        if (!ring) return fail(why);
        const auto xs = cutCopyTransforms(s, target, tol);
        out.copies = int(xs.size());
        out.solid = copiesOf(*ring, xs);
        out.top = 0, out.bottom = -loopDepthOf(s, target->BoundingBox());
        return out;
    }
    if (s.shape == CutShape::Plane) {
        // Card MTOOLS: everything on one side of the cutting plane: a box past the object's far ends.
        ON_Plane cp;
        if (!cutPlaneOf(s, cp)) return fail("Shape=Plane needs a line: two points on the face (Points=x,y;x,y)");
        const ON_2dPoint a = s.points[0], b = s.points[1];
        double L = 4 * std::max(a.DistanceTo(b), 10 * tol);
        if (target) {
            const ON_BoundingBox tb = target->BoundingBox();
            L = std::max(L, 2 * (tb.Diagonal().Length() + tb.Center().DistanceTo(cp.origin)));
        }
        ON_3dPoint c[8];
        int i = 0;
        for (double z : {0.0, L})
            for (const auto& [x, y] : {std::pair{-L, -L}, std::pair{L, -L}, std::pair{L, L}, std::pair{-L, L}}) c[i++] = cp.PointAt(x, y, z);
        std::unique_ptr<ON_Brep> half(ON_BrepBox(c));
        if (!half || !half->IsSolid()) return fail("the cutting plane's solid could not be made");
        outward(*half);
        const auto xs = cutCopyTransforms(s, target, tol);
        out.copies = int(xs.size());
        out.solid = copiesOf(*half, xs);
        out.top = 0, out.bottom = -L;
        return out;
    }
    auto outline = cutOutline(s, tol, why);
    if (!outline) return fail(why);
    const ON_Plane& pl = s.plane;
    const double size = std::max(outline->BoundingBox().Diagonal().Length(), 10 * tol);
    const double eps = std::max(10 * tol, 1e-3 * size);
    double hi = 0, lo = 0;
    if (target) surfaceHeights(*target, *outline, pl, hi, lo);
    const bool join = s.mode == CutMode::Join;
    double top = 0, bottom = 0;
    if (join) {
        // Added: from a little inside the surface (so it overlaps and the union holds) out to the depth.
        if (!(s.depth > tol)) return fail("Join needs Depth= a length above zero (how far it stands out)");
        bottom = std::min(lo, 0.0) - std::max(eps, s.offset);
        top = s.depth;
    } else {
        // Well clear of the surface: the rays found the highest face over the outline, so nothing of the body is above it
        // there, and a cutter moved down a little (or the face moved up) still opens the cut.
        // Card DCUT-3: a small fixed lift (it stood a fifth of the outline's size out of the face before); a cutter moved
        // down later is made again from its recipe against the target (cutterAfterReplace), so its cut stays open.
        top = std::max(hi, 0.0) + std::max(2 * eps, std::min(0.05 * size, 100 * tol)) + std::max(0.0, s.offset);
        if (s.mode == CutMode::Make && !target) top = std::max(0.0, s.offset);  // only made: exactly its depth
        CutDepth dk = s.depthKind;
        if (!target && dk != CutDepth::Value) dk = CutDepth::Value;
        if (s.mode == CutMode::Inset) {
            if (!(s.thickness > tol)) return fail("Inset needs Thickness= (how far the plate is pressed in)");
            const double d = s.depthKind == CutDepth::Value && s.depth > s.thickness ? s.depth : 2 * s.thickness;
            bottom = -d;
        } else if (dk == CutDepth::Value || dk == CutDepth::Through) {
            if (dk == CutDepth::Value && !(s.depth > tol)) return fail("Depth= must be above zero (or Through, ToFace)");
            // Through (and a depth past the far side): only just past the far side (card DCUT-2: a through cutter reaching
            // far below the object cluttered the views). The far side is the body's tight extent along the normal.
            double far = 0;
            if (target) {
                ON_Xform toPlane;
                toPlane.Rotation(pl, ON_xy_plane);
                ON_BoundingBox tb;
                if (target->GetTightBoundingBox(tb, false, &toPlane) && tb.IsValid()) {
                    far = std::max(0.0, -tb.m_min.z);
                } else {
                    const ON_BoundingBox bb = target->BoundingBox();
                    ON_3dPoint corners[8];
                    bb.GetCorners(corners);
                    for (const ON_3dPoint& q : corners) far = std::max(far, (pl.origin - q) * pl.zaxis);
                }
            }
            const double past = far + std::max(eps, 0.02 * far);
            if (dk == CutDepth::Through || (target && s.depth >= far - 10 * tol)) bottom = -past;
            else bottom = -s.depth;
        } else {
            const double d = rayToBrep(*target, pl.origin - pl.zaxis * (20 * tol), -pl.zaxis, 4 * target->BoundingBox().Diagonal().Length());
            if (d < 0) return fail("no face on the other side under the cut's middle (Depth=ToFace); give a depth");
            bottom = -(d + 20 * tol + eps);
        }
    }
    out.top = top, out.bottom = bottom;
    // One cutter: the outline swept from top to bottom (tapered in going in).
    std::unique_ptr<ON_Brep> one = prism(*outline, pl, top, bottom, s.taper, join, tol, why);
    if (!one) return fail(why);
    // A closed outline with a thickness (not Inset): a frame, the outline drawn in by the thickness taken out.
    const bool openShape = ((s.shape == CutShape::Polyline || s.shape == CutShape::Curve) && !(s.closed && s.points.size() >= 3)) ||
                           (s.shape == CutShape::Custom && s.custom && !s.custom->IsClosed());
    // Card DCUT-4: a ring is its circle made a frame of the ring's width.
    const bool ring = s.shape == CutShape::Ring && s.mode != CutMode::Inset;
    const double frameW = ring ? ringWidthOf(s) : s.mode == CutMode::Gap ? gapWidthOf(s) : s.thickness;  // card MTOOLS: a closed gap line
    if ((ring || s.mode == CutMode::Gap || (s.thickness > tol && s.mode != CutMode::Inset && s.shape != CutShape::Ring)) && !openShape && frameW > tol) {
        auto in = drawnIn(*outline, pl, frameW, tol, why);
        if (!in) return fail((ring ? "Ring: " : "Thickness: ") + why);
        auto hole = prism(*in, pl, top + eps, bottom - eps, s.taper, join, tol, why);
        if (!hole) return fail(why);
        BooleanResult r = booleanSolids(*one, *hole, BooleanOp::Difference, tol);
        if (r.breps.empty()) return fail("the frame could not be made: " + r.error);
        one = std::move(r.breps.front());
    }
    // A wedge: the far end slopes up to the face from `wedge` of the way along the shape's own x.
    if (s.wedge >= 0 && s.wedge < 1) {
        const ON_3dVector wx = shapeX(s), wy = ON_CrossProduct(pl.zaxis, wx);
        double umin = 1e300, umax = -1e300;
        const ON_Interval d = outline->Domain();
        for (int i = 0; i <= 96; ++i) {
            const double u = (outline->PointAt(d.ParameterAt(i / 96.0)) - pl.origin) * wx;
            umin = std::min(umin, u), umax = std::max(umax, u);
        }
        const double x0 = umin + s.wedge * (umax - umin);
        const double F = join ? top : -bottom;  // how far the far end is from the face
        // It would reach the face a hair past the far end, so the far wall keeps a tiny step: the slope meeting the face on
        // the far wall's line (an edge lying in the face) or just inside it (a sliver of face left) defeats the Boolean.
        const double reach = (umax - x0) * 1.01;
        const double k = F / std::max(reach, tol);
        const double B = 4 * (size + std::abs(top) + std::abs(bottom)), e = 0.05 * (umax - umin) + eps;
        const double sign = join ? 1 : -1;  // the far side along the normal
        auto W = [&](double u, double dd) { return pl.origin + wx * u + pl.zaxis * (sign * dd); };
        ON_3dPointArray q;
        q.Append(W(x0 - e, F + e * k));
        q.Append(W(umax + B, F - k * (umax + B - x0)));
        q.Append(W(umax + B, F + B));
        q.Append(W(x0 - e, F + B));
        q.Append(q[0]);
        ON_PolylineCurve quad(q);
        quad.Translate(-wy * B);
        auto wedgeBrep = extrudeCurve(quad, wy * (2 * B), true, tol, why);
        if (!wedgeBrep || !wedgeBrep->IsSolid()) return fail("the wedge could not be made");
        outward(*wedgeBrep);
        BooleanResult r = booleanSolids(*one, *wedgeBrep, BooleanOp::Difference, tol);
        if (r.breps.empty()) return fail("the wedge could not be cut: " + r.error);
        one = std::move(r.breps.front());
    }
    const auto xs = cutCopyTransforms(s, target, tol);
    out.copies = int(xs.size());
    out.solid = copiesOf(*one, xs);
    if (s.mode == CutMode::Inset) {
        const double gap = s.gap >= 0 ? s.gap : s.thickness / 2;
        std::unique_ptr<ON_Curve> in = gap > tol ? drawnIn(*outline, pl, gap, tol, why) : std::unique_ptr<ON_Curve>(outline->DuplicateCurve());
        if (!in) return fail("Inset's gap: " + why);
        auto plate = prism(*in, pl, top, bottom + s.thickness, s.taper, false, tol, why);
        if (!plate) return fail(why);
        out.inner = copiesOf(*plate, xs);
    }
    return out;
}

// ---- the Boolean layer ------------------------------------------------------------------------------------------------------

// ---- DrawCut follow-up 2 (docs/commands/model_tools.md, "Many copies"): the Booleans made lately, by what went in (the
// object's and the cutter's data, the operation and its settings), so a cutter that did not change, or one worked out in the
// background before the command applies it, is not cut again.
namespace {

struct CutMemo {
    std::string key;
    std::shared_ptr<const ON_Geometry> result;  // null: it failed, `why` says why
    std::string why;
};
std::mutex g_cutMemoLock;
std::vector<CutMemo> g_cutMemo;  // the newest last
std::atomic<int> g_cutMemoHits{0};
constexpr size_t kCutMemoSize = 12;

std::string cutMemoKey(const ON_Geometry& input, const ON_Geometry& shape, const std::string& op, const ON_3dVector& move, double rim,
                       CutSide side, const ON_3dVector& up, double tol, bool chamfer, const ON_3dPoint* keepNear)
{
    char buf[512];
    std::snprintf(buf, sizeof buf, "%u|%u|%d|%d|%s|%.17g,%.17g,%.17g|%.17g|%d|%.17g,%.17g,%.17g|%.17g|%d|%s", input.DataCRC(0), shape.DataCRC(0),
                  int(input.ObjectType()), int(shape.ObjectType()), op.c_str(), move.x, move.y, move.z, rim, int(side), up.x, up.y, up.z, tol,
                  int(chamfer), keepNear && keepNear->IsValid() ? (std::to_string(keepNear->x) + "," + std::to_string(keepNear->y) + "," +
                                                                   std::to_string(keepNear->z)).c_str()
                                                                : "-");
    return std::string(buf) + "|" + std::to_string(input.BoundingBox().Diagonal().Length()) + "|" +
           std::to_string(shape.BoundingBox().Diagonal().Length());
}

std::unique_ptr<ON_Geometry> applyCutterBooleanNow(const ON_Geometry& input, const ON_Geometry& shape, const std::string& opText,
                                                   const ON_3dVector& move, double rim, CutSide side, const ON_3dVector& up, double tol,
                                                   std::string& why, bool chamfer, const ON_3dPoint* keepNear);

}  // namespace

int cutMemoHits() { return g_cutMemoHits; }
void clearCutMemo()
{
    std::lock_guard<std::mutex> g(g_cutMemoLock);
    g_cutMemo.clear();
    g_cutMemoHits = 0;
}

std::unique_ptr<ON_Geometry> applyCutterBoolean(const ON_Geometry& input, const ON_Geometry& shape, const std::string& opText,
                                                const ON_3dVector& move, double rim, CutSide side, const ON_3dVector& up, double tol,
                                                std::string& why, bool chamfer, const ON_3dPoint* keepNear)
{
    const std::string key = cutMemoKey(input, shape, opText, move, rim, side, up, tol, chamfer, keepNear);
    {
        std::lock_guard<std::mutex> g(g_cutMemoLock);
        for (size_t i = 0; i < g_cutMemo.size(); ++i)
            if (g_cutMemo[i].key == key) {
                CutMemo m = g_cutMemo[i];
                g_cutMemo.erase(g_cutMemo.begin() + long(i));
                g_cutMemo.push_back(m);
                ++g_cutMemoHits;
                if (!m.result) return why = m.why, nullptr;
                return std::unique_ptr<ON_Geometry>(ON_Geometry::Cast(m.result->Duplicate()));
            }
    }
    if (std::getenv("DNURBS_CUT_TIMING")) std::fprintf(stderr, "    cut memo: not kept before: %s\n", key.c_str());  // (the timings' runs)
    const auto t0 = std::chrono::steady_clock::now();
    auto out = applyCutterBooleanNow(input, shape, opText, move, rim, side, up, tol, why, chamfer, keepNear);
    // Only what took a while is kept (a quick cut is as quick made again).
    if (std::chrono::steady_clock::now() - t0 > std::chrono::milliseconds(30)) {
        CutMemo m;
        m.key = key;
        m.why = why;
        if (out) m.result = std::shared_ptr<const ON_Geometry>(ON_Geometry::Cast(out->Duplicate()));
        std::lock_guard<std::mutex> g(g_cutMemoLock);
        g_cutMemo.push_back(std::move(m));
        if (g_cutMemo.size() > kCutMemoSize) g_cutMemo.erase(g_cutMemo.begin());
    }
    return out;
}

namespace {

std::unique_ptr<ON_Geometry> applyCutterBooleanNow(const ON_Geometry& input, const ON_Geometry& shape, const std::string& opText,
                                                   const ON_3dVector& move, double rim, CutSide side, const ON_3dVector& up, double tol,
                                                   std::string& why, bool chamfer, const ON_3dPoint* keepNear)
{
    const bool keepOne = keepNear && keepNear->IsValid();
    const std::string o = lower(trim(opText));
    BooleanOp op = BooleanOp::Difference;
    MeshBoolOp mop = MeshBoolOp::Difference;
    if (o == "union" || o == "join") op = BooleanOp::Union, mop = MeshBoolOp::Union;
    else if (o == "intersection" || o == "intersect") op = BooleanOp::Intersection, mop = MeshBoolOp::Intersection;
    else if (!(o == "difference" || o == "cut" || o.empty())) return why = "Op must be Difference, Union or Intersection", nullptr;
    auto cutter = brepForm(shape);
    const ON_Mesh* cutterMesh = ON_Mesh::Cast(&shape);
    const bool moved = move.Length() > 1e-12;
    if (const ON_Mesh* m = ON_Mesh::Cast(&input)) {  // a mesh: the cutter meshed and the mesh Boolean
        std::vector<std::unique_ptr<ON_Mesh>> held;
        std::vector<const ON_Mesh*> second;
        if (cutterMesh) {
            second.push_back(cutterMesh);
        } else if (cutter) {
            for (auto& p : pieces(*cutter)) {
                auto pm = meshOfBrep(*p, tol);
                if (pm) second.push_back(pm.get()), held.push_back(std::move(pm));
            }
        }
        if (second.empty()) return why = "the cutter could not be meshed", nullptr;
        std::vector<const ON_Mesh*> first{m};
        if (op == BooleanOp::Union) first.insert(first.end(), second.begin(), second.end()), second.clear();
        MeshBooleanResult r = meshBooleanSets(first, second, mop);
        if (!r.error.empty()) return why = r.error, nullptr;
        if (r.meshes.empty()) return why = op == BooleanOp::Intersection ? "the cutter does not meet it" : "the cutter takes all of it", nullptr;
        auto out = std::make_unique<ON_Mesh>(r.meshes.front());
        for (size_t i = 1; i < r.meshes.size(); ++i) out->Append(r.meshes[i]);
        if (keepOne) {  // card MTOOLS: a gap's panel, the piece nearest the point kept
            ON_SimpleArray<ON_Mesh*> parts;
            out->GetConnectedComponents(false, true, &parts);
            int best = -1;
            double bd = 1e300;
            for (int i = 0; i < parts.Count(); ++i) {
                const double d = parts[i]->BoundingBox().Center().DistanceTo(*keepNear);
                if (d < bd) bd = d, best = i;
            }
            if (best >= 0) out = std::make_unique<ON_Mesh>(*parts[best]);
            for (int i = 0; i < parts.Count(); ++i) delete parts[i];
        }
        if (moved) out->Translate(move);
        return out;
    }
    auto body = brepForm(input);
    if (!body) return why = "a Boolean layer works on closed polysurfaces and closed meshes", nullptr;
    if (!cutter) return why = "the cutter is no polysurface", nullptr;
    auto firstP = pieces(*body), secondP = pieces(*cutter);
    std::vector<const ON_Brep*> first, second;
    for (auto& p : firstP) first.push_back(p.get());
    for (auto& p : secondP) second.push_back(p.get());
    for (const ON_Brep* b : first)
        if (!b->IsSolid()) return why = "the object is not closed (a Boolean needs a closed solid)", nullptr;
    BooleanResult r;
    // DrawCut follow-up 2: a cutter of many copies (Array, Radial, Mirror) against one solid in one Boolean with every copy
    // as a tool at once (OCCT's general fuse), not united first and cut one after another (48 copies: 20 s and more).
    if (second.size() > 1 && first.size() == 1 && op != BooleanOp::Intersection && solidsCuttingInstalled()) {
        std::string w;
        auto many = cutSolidsAtOnce(*first.front(), second, op == BooleanOp::Union ? DirectBooleanOp::Union : DirectBooleanOp::Difference, tol, w);
        bool closed = !many.empty();
        for (const auto& b : many) closed = closed && b && b->IsSolid() && b->IsValid();
        if (closed) {
            r.meet = true;
            r.breps = std::move(many);
        }
    }
    if (r.breps.empty()) {
        if (op == BooleanOp::Union) first.insert(first.end(), second.begin(), second.end()), second.clear();
        r = booleanSets(first, second, op, tol);
    }
    if (!r.error.empty() && r.breps.empty()) return why = r.error, nullptr;
    if (r.breps.empty()) return why = op == BooleanOp::Intersection ? "the cutter does not meet it" : "the cutter takes all of it", nullptr;
    auto out = std::make_unique<ON_Brep>();
    for (auto& b : r.breps) {
        // A cutter's face lying in one of the object's (a strip cut flush along a side, a block joined on a face) leaves
        // the face in pieces: made one again, so no seam or sliver stays.
        // Only neighbours across an edge that lie in one plane are merged (one pass over the edges: a big body stays fast).
        std::vector<std::pair<int, int>> pairs;
        std::vector<int> planeOf(size_t(b->m_F.Count()), 0);  // 0 not looked at, 1 planar, -1 not
        std::vector<ON_Plane> planes(size_t(b->m_F.Count()));
        auto planar = [&](int f) {
            if (!planeOf[size_t(f)]) {
                ON_Plane p;
                const bool ok = b->m_F[f].IsPlanar(&p, tol);
                if (ok && b->m_F[f].m_bRev) p.Flip();
                planes[size_t(f)] = p;
                planeOf[size_t(f)] = ok ? 1 : -1;
            }
            return planeOf[size_t(f)] > 0;
        };
        for (int e = 0; e < b->m_E.Count(); ++e) {
            const ON_BrepEdge& ed = b->m_E[e];
            if (ed.m_ti.Count() != 2) continue;
            const int f0 = b->m_T[ed.m_ti[0]].FaceIndexOf(), f1 = b->m_T[ed.m_ti[1]].FaceIndexOf();
            if (f0 < 0 || f1 < 0 || f0 == f1 || !planar(f0) || !planar(f1)) continue;
            const ON_Plane &p0 = planes[size_t(f0)], &p1 = planes[size_t(f1)];
            if (p0.zaxis * p1.zaxis < 1 - 1e-9 || std::abs(p0.DistanceTo(p1.origin)) > tol) continue;
            pairs.emplace_back(f0, f1);
        }
        MergeFacesResult mf;
        if (!pairs.empty()) mf = mergeCoplanarFaces(*b, tol, pairs);
        out->Append(mf.brep && mf.brep->IsValid() ? *mf.brep : *b);
    }
    if (rim > tol && side != CutSide::None) {
        // The rims: edges between a face the cut made and one the object had (at the face: Top; at the far side: Bottom),
        // and the floor's edges (between two made faces, not running along the cut's depth: Bottom).
        const std::vector<int> made = newFacesNear(*body, *out, cutter->BoundingBox(), tol);
        const std::set<int> isNew(made.begin(), made.end());
        ON_3dVector u = unitOr(up, ON_3dVector::ZAxis);
        const ON_BoundingBox cb = cutter->BoundingBox();
        ON_3dPoint cc[8];
        cb.GetCorners(cc);
        double hmin = 1e300, hmax = -1e300;
        for (const ON_3dPoint& q : cc) hmin = std::min(hmin, q * u), hmax = std::max(hmax, q * u);
        const double mid = (hmin + hmax) / 2;
        std::vector<int> edges;
        for (int e = 0; e < out->m_E.Count(); ++e) {
            const ON_BrepEdge& ed = out->m_E[e];
            if (ed.m_ti.Count() != 2) continue;
            const int f0 = out->m_T[ed.m_ti[0]].FaceIndexOf(), f1 = out->m_T[ed.m_ti[1]].FaceIndexOf();
            const bool n0 = isNew.count(f0) > 0, n1 = isNew.count(f1) > 0;
            if (!n0 && !n1) continue;
            const ON_3dPoint p = ed.PointAt(ed.Domain().Mid());
            ON_3dVector t = ed.TangentAt(ed.Domain().Mid());
            bool top;
            if (n0 && n1) {
                if (std::abs(t * u) > 0.5) continue;  // a corner running down the cut
                // Two made faces meeting square across: the floor's edge (bottom), unless near the top (Join's top).
                top = p * u > mid;
                if (op != BooleanOp::Union && top) continue;
            } else {
                top = p * u > mid;
            }
            if ((top && (side == CutSide::Top || side == CutSide::Both)) || (!top && (side == CutSide::Bottom || side == CutSide::Both))) edges.push_back(e);
        }
        if (!edges.empty()) {
            EdgeRoundResult er = finishEdges(*out, edges, chamfer ? EdgeFinish::Chamfer : EdgeFinish::Fillet, rim, tol);
            // Card DCUT-3: a rounded rim as large as the outline's rounded corners meets itself there (the kernel gives up);
            // a little smaller it goes round them.
            if (!er.brep && !chamfer) er = finishEdges(*out, edges, EdgeFinish::Fillet, rim * 0.9, tol);
            if (er.brep) out = std::move(er.brep);
        }
    }
    if (keepOne) {  // card MTOOLS: a gap's panel, the piece nearest the point kept
        auto ps = pieces(*out);
        int best = -1;
        double bd = 1e300;
        for (size_t i = 0; i < ps.size(); ++i) {
            const double d = ps[i]->BoundingBox().Center().DistanceTo(*keepNear);
            if (d < bd) bd = d, best = int(i);
        }
        if (best >= 0) out = std::move(ps[size_t(best)]);
    }
    if (moved) out->Translate(move);
    return out;
}

}  // namespace

// ---- the coarse preview (card DCUT-3) ---------------------------------------------------------------------------------------

namespace {
struct CoarseTarget {
    std::shared_ptr<const ON_Geometry> key;  // held, so the pointer is not reused by another geometry
    std::shared_ptr<const ON_Mesh> mesh;
};
std::mutex g_coarseLock;
CoarseTarget g_coarse;
}  // namespace

CoarseCut coarseCutPreview(const std::shared_ptr<const ON_Geometry>& target, const ON_Brep& cutter, CutMode mode, double tol)
{
    CoarseCut out;
    const auto t0 = std::chrono::steady_clock::now();
    auto done = [&]() -> CoarseCut {
        out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return out;
    };
    if (!target) return out.why = "no target", done();
    std::shared_ptr<const ON_Mesh> tm;
    {
        std::lock_guard<std::mutex> lock(g_coarseLock);
        if (g_coarse.key != target) {
            g_coarse = {};
            if (const ON_Mesh* m = ON_Mesh::Cast(target.get())) {
                g_coarse.mesh = std::make_shared<ON_Mesh>(*m);
            } else if (auto b = brepForm(*target)) {
                if (auto m2 = meshOfBrep(*b, tol)) g_coarse.mesh = std::shared_ptr<const ON_Mesh>(m2.release());
            }
            g_coarse.key = target;
        }
        tm = g_coarse.mesh;
    }
    if (!tm) return out.why = "the target could not be meshed", done();
    out.triangles = tm->TriangleCount() + 2 * tm->QuadCount();
    std::vector<std::unique_ptr<ON_Mesh>> held;
    std::vector<const ON_Mesh*> cms;
    // Copies that overlap one already taken are left out: the mesh Boolean of many overlapping copies (a row drawn far
    // wider than its spacing) can take minutes; the exact cut when the mouse is let go has them all.
    std::vector<ON_BoundingBox> taken;
    for (auto& p : pieces(cutter)) {
        ON_BoundingBox bb = p->BoundingBox();
        bb.m_min += ON_3dVector(tol, tol, tol), bb.m_max -= ON_3dVector(tol, tol, tol);
        bool overlaps = false;
        for (const ON_BoundingBox& t : taken) overlaps = overlaps || t.IsDisjoint(bb) == false;
        if (overlaps) continue;
        taken.push_back(bb);
        if (auto pm = meshOfBrep(*p, tol)) cms.push_back(pm.get()), held.push_back(std::move(pm));
    }
    if (cms.empty()) return out.why = "the cutter could not be meshed", done();
    const MeshBoolOp op = mode == CutMode::Join ? MeshBoolOp::Union : mode == CutMode::Intersect ? MeshBoolOp::Intersection : MeshBoolOp::Difference;
    std::vector<const ON_Mesh*> first{tm.get()}, second = cms;
    if (op == MeshBoolOp::Union) first.insert(first.end(), second.begin(), second.end()), second.clear();
    MeshBooleanResult r = meshBooleanSets(first, second, op, false);  // the even meshing: too slow for every move
    if (!r.error.empty() || r.meshes.empty()) return out.why = r.error.empty() ? "nothing left" : r.error, done();
    // The sharp edges of the result where the cutter is.
    ON_BoundingBox near = cutter.BoundingBox();
    const double pad = std::max(10 * tol, 1e-3 * near.Diagonal().Length());
    near.m_min -= ON_3dVector(pad, pad, pad);
    near.m_max += ON_3dVector(pad, pad, pad);
    for (ON_Mesh& m : r.meshes) {
        m.ComputeFaceNormals();
        const ON_MeshTopology& top = m.Topology();
        for (int e = 0; e < top.m_tope.Count(); ++e) {
            const ON_MeshTopologyEdge& te = top.m_tope[e];
            const ON_3dPoint a = top.TopVertexPoint(te.m_topvi[0]), b = top.TopVertexPoint(te.m_topvi[1]);
            if (!near.IsPointIn(a) || !near.IsPointIn(b)) continue;
            bool sharp = te.m_topf_count != 2;
            if (!sharp) {
                const ON_3dVector n0(m.m_FN[te.m_topfi[0]]), n1(m.m_FN[te.m_topfi[1]]);
                sharp = n0 * n1 < 0.94;  // about 20 degrees
            }
            if (!sharp) continue;
            ON_Polyline pl;
            pl.Append(a);
            pl.Append(b);
            out.edges.push_back(pl);
        }
    }
    out.ok = true;
    return done();
}

RimFinish rimOf(const CutSpec& s)
{
    RimFinish r;
    // Card MTOOLS: a plane cut's and a gap's Fillet= / Chamfer= finish their lips (both sides) unless Side= says which.
    if ((s.shape == CutShape::Plane || s.mode == CutMode::Gap) && s.side == CutSide::None && !(s.edgeFillet > 0)) {
        r.side = CutSide::Both;
        if (s.chamfer > 0) r.size = s.chamfer, r.chamfer = true;
        else if (s.fillet > 0) r.size = s.fillet;
        if (!(r.size > 0)) r.side = CutSide::None;
        return r;
    }
    if (s.edgeFillet > 0) {
        r.size = s.edgeFillet;
        r.side = s.side == CutSide::None ? CutSide::Top : s.side;
        return r;
    }
    if (s.side == CutSide::None) return r;
    r.side = s.side;
    if (s.chamfer > 0) {
        r.size = s.chamfer, r.chamfer = true;
    } else if (s.fillet > 0) {
        r.size = s.fillet;
    }
    return r;
}

namespace {
// The Boolean layer's rim from the recipe (card DCUT-3: a chamfer too).
void setRim(Modifier& m, const CutSpec& spec)
{
    const RimFinish rf = rimOf(spec);
    m.param("Rim")->number = rf.size > 0 ? rf.size : 0;
    m.param("RimSide")->text = rf.size > 0 ? cutSideName(rf.side) : "None";
    if (ModParam* k = m.param("RimKind")) k->text = rf.chamfer ? "Chamfer" : "Fillet";
}
}  // namespace

// ---- on the document ----------------------------------------------------------------------------------------------------------

int cuttersLayer(Document& doc)
{
    const auto& ls = doc.layers();
    for (size_t i = 0; i < ls.size(); ++i)
        if (ls[i].parent < 0 && lower(ls[i].name) == "cutters") return int(i);
    Layer l;
    l.name = "Cutters";
    l.color = ON_Color(200, 60, 40);
    return doc.addLayer(l);
}

std::optional<CutSpec> cutSpecOf(const Object& o)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == kCutterKey) {
            CutSpec s;
            std::string why;
            if (cutSpecFromText(v, s, why)) return s;
        }
    return std::nullopt;
}

namespace {

bool usesCutter(const Modifier& m, const std::string& uuid)
{
    if (m.kind != ModKind::Boolean) return false;
    const ModParam* c = m.param("Cutter");
    return c && !uuid.empty() && lower(c->text) == lower(uuid);
}

bool setCutSpec(Document& doc, ObjectId id, const CutSpec& s)
{
    const Object* o = doc.find(id);
    if (!o) return false;
    auto strings = o->userStrings;
    bool found = false;
    for (auto& [k, v] : strings)
        if (k == kCutterKey) v = cutSpecText(s), found = true;
    if (!found) strings.emplace_back(kCutterKey, cutSpecText(s));
    doc.setObjectUserStrings(id, strings);
    return true;
}

std::unique_ptr<ON_Brep> bodyOf(const ON_Geometry* g)
{
    if (!g) return nullptr;
    return brepForm(*g);
}

// The Boolean layer's new shape after its cutter object changed: the cutter itself, or Inset's plate cutter from the recipe.
bool refreshLayer(Modifier& m, const Object& cutter, const std::optional<CutSpec>& spec, const ON_Geometry* body, double tol)
{
    const bool inner = lower(m.param("Part")->text) == "inner";
    if (inner && spec) {
        auto b = bodyOf(body);
        CutterBuild cb = buildCutter(*spec, b.get(), tol);
        if (!cb.inner) return false;
        m.param("Shape")->geometry = std::shared_ptr<const ON_Geometry>(cb.inner.release());
        m.param("Move")->vector = -spec->plane.zaxis * spec->thickness;
        return true;
    }
    if (inner) return false;  // no recipe: Inset's plate cannot be made again
    auto b = brepForm(*cutter.geometry);
    if (b) m.param("Shape")->geometry = std::shared_ptr<const ON_Geometry>(b.release());
    else if (ON_Mesh::Cast(cutter.geometry.get())) m.param("Shape")->geometry = cutter.geometry;
    else return false;
    if (spec) {
        m.param("Up")->vector = spec->plane.zaxis;
        setRim(m, *spec);  // card DCUT-3: EditCutters (and the panel) changing Fillet, Chamfer or Side reach the layer
    }
    return true;
}

}  // namespace

std::vector<std::pair<ObjectId, std::vector<int>>> cutterUsers(const Document& doc, ObjectId cutter)
{
    std::vector<std::pair<ObjectId, std::vector<int>>> out;
    const Object* c = doc.find(cutter);
    if (!c || ON_UuidIsNil(c->uuid)) return out;
    const std::string u = uuidText(c->uuid);
    for (const Object& o : doc.objects()) {
        if (!o.modifiers || o.id == cutter) continue;
        std::vector<int> idx;
        for (size_t i = 0; i < o.modifiers->layers.size(); ++i)
            if (usesCutter(o.modifiers->layers[i], u)) idx.push_back(int(i));
        if (!idx.empty()) out.emplace_back(o.id, idx);
    }
    return out;
}

std::vector<ObjectId> cuttersOf(const Document& doc, ObjectId target)
{
    std::vector<ObjectId> out;
    const Object* o = doc.find(target);
    if (!o || !o->modifiers) return out;
    for (const Modifier& m : o->modifiers->layers) {
        if (m.kind != ModKind::Boolean) continue;
        const ON_UUID u = ON_UuidFromString(m.param("Cutter")->text.c_str());
        if (ON_UuidIsNil(u)) continue;
        if (const Object* c = doc.findUuid(u); c && std::find(out.begin(), out.end(), c->id) == out.end()) out.push_back(c->id);
    }
    return out;
}

void cutterAfterReplace(Document& doc, ObjectId id, const ON_Xform* xf)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry || ON_UuidIsNil(o->uuid)) return;
    std::optional<CutSpec> spec = cutSpecOf(*o);
    const auto users = cutterUsers(doc, id);
    if (!spec && users.empty()) return;
    const double tol = doc.absoluteTolerance();
    if (spec && xf) {
        transformCutSpec(*spec, *xf);
        setCutSpec(doc, id, *spec);
        o = doc.find(id);
        // Card DCUT-3: the cutter made again from its moved recipe against what it cuts, so it stands its small lift out of
        // the surface where it is now (moved down into the body, its cut stays open). Replacing it comes back here without
        // a transform and the layers follow.
        if (!users.empty() && spec->mode != CutMode::Inset) {
            const Object* t = doc.find(users.front().first);
            std::unique_ptr<ON_Brep> body;
            if (t && t->modifiers) body = bodyOf(layerInput(*t->modifiers, size_t(users.front().second.front()), tol, false).get());
            if (body) {
                CutterBuild cb = buildCutter(*spec, body.get(), tol);
                if (cb.solid && doc.replace(id, *cb.solid)) return;
            }
        }
    }
    for (const auto& [target, idx] : users) {
        const Object* t = doc.find(target);
        if (!t || !t->modifiers || idx.empty()) continue;
        auto n = editedCopy(*t->modifiers, size_t(idx.front()));
        for (int i : idx) {
            // layerInput works the stack out (this layer too, with its old shape) and keeps it: cleared again below.
            const auto in = layerInput(*n, size_t(i), tol, false);
            refreshLayer(n->layers[size_t(i)], *o, spec, in.get(), tol);
            n = editedCopy(*n, size_t(i));
        }
        applyStack(doc, target, n);
    }
}

// ---- drawCut ----------------------------------------------------------------------------------------------------------------

namespace {

int nextCutNumber(const Object& o, double tol)
{
    // The highest number named so far, or the count of Boolean layers when more (a cut that left no face named): the
    // third cut is cut3 (card DCUT-2: the two were added, so the third cut was named cut6).
    int named = 0, layers = 0;
    auto names = partNamesOf(o, tol);
    if (names)
        for (const FaceName& f : names->faces)
            if (f.alias.rfind("cut", 0) == 0) named = std::max(named, std::atoi(f.alias.c_str() + 3));
    if (o.modifiers)
        for (const Modifier& m : o.modifiers->layers)
            if (m.kind == ModKind::Boolean) ++layers;
    return std::max(named, layers) + 1;
}

// DrawCut follow-up 2: a polysurface cut by 48 copies took seconds to measure; the last few volumes are kept by the
// geometry's data (the background cut measures its result first, drawCut then finds it).
std::mutex g_volumeLock;
std::vector<std::pair<std::string, double>> g_volumes;

std::string volumeKey(const ON_Geometry& g)
{
    const ON_BoundingBox bb = g.BoundingBox();
    char buf[200];
    std::snprintf(buf, sizeof buf, "%u|%d|%.12g,%.12g,%.12g|%.12g,%.12g,%.12g", g.DataCRC(0), int(g.ObjectType()), bb.m_min.x, bb.m_min.y, bb.m_min.z,
                  bb.m_max.x, bb.m_max.y, bb.m_max.z);
    return buf;
}

double volumeOf(const ON_Geometry* g)
{
    if (!g) return 0;
    if (const ON_Mesh* m = ON_Mesh::Cast(g)) return std::abs(meshVolume(*m));
    const std::string key = volumeKey(*g);
    {
        std::lock_guard<std::mutex> l(g_volumeLock);
        for (const auto& [k, v] : g_volumes)
            if (k == key) return v;
    }
    auto b = brepForm(*g);
    if (!b) return 0;
    double v = 0;
    for (auto& p : pieces(*b)) v += p->IsSolid() ? std::abs(brepVolume(*p, 1e-7).value) : 0;  // follow-up 2: enough for the report
    std::lock_guard<std::mutex> l(g_volumeLock);
    g_volumes.emplace_back(key, v);
    if (g_volumes.size() > 16) g_volumes.erase(g_volumes.begin());
    return v;
}

int facesOf(const ON_Geometry* g)
{
    if (!g) return 0;
    if (const ON_Mesh* m = ON_Mesh::Cast(g)) return m->FaceCount();
    auto b = brepForm(*g);
    return b ? b->m_F.Count() : 0;
}

// The faces the cut made named cut<N>.floor, cut<N>.top, cut<N>.wall.n/.s/.e/.w (curved: cut<N>.wall), the others keeping
// their names; a second face of a name gets .2 ...
// DrawCut follow-up 2: the cut's face names worked out (the object's names carried over, and which faces the cut made),
// kept by what went in so the background cut can do it first (400 faces: most of a second).
struct CutNaming {
    std::shared_ptr<const PartNames> names;
    std::vector<int> made;
};
std::mutex g_namingLock;
std::vector<std::pair<std::string, CutNaming>> g_namings;

CutNaming cutNaming(const ON_Brep& after, const ON_Brep& b0, const std::shared_ptr<const ON_Geometry>& before,
                    const std::shared_ptr<const PartNames>& beforeNames, ObjectId id, const std::string& madeBy, const ON_BoundingBox& region,
                    double tol)
{
    std::string key = std::to_string(after.DataCRC(0)) + "|" + std::to_string(b0.DataCRC(0)) + "|" + std::to_string(id) + "|" + madeBy + "|" +
                      std::to_string(region.m_min.x) + "," + std::to_string(region.m_min.y) + "," + std::to_string(region.m_min.z) + "," +
                      std::to_string(region.m_max.x) + "," + std::to_string(region.m_max.y) + "," + std::to_string(region.m_max.z) + "|";
    if (beforeNames)
        for (const FaceName& f : beforeNames->faces) key += f.full + ";";
    {
        std::lock_guard<std::mutex> l(g_namingLock);
        for (const auto& [k, v] : g_namings)
            if (k == key) return v;
    }
    NameSource src;
    src.id = id;
    src.geometry = before;
    src.names = beforeNames;
    src.madeBy = madeBy;
    src.sameObject = true;
    NameStep step;
    step.command = "DrawCut";
    CutNaming out;
    if (auto names = nameParts(after, step, {src}, tol)) out.names = std::make_shared<PartNames>(*names);
    out.made = newFacesNear(b0, after, region, tol);
    std::lock_guard<std::mutex> l(g_namingLock);
    g_namings.emplace_back(key, out);
    if (g_namings.size() > 8) g_namings.erase(g_namings.begin());
    return out;
}

std::vector<std::string> nameCutFaces(Document& doc, ObjectId id, const std::shared_ptr<const ON_Geometry>& before,
                                      const std::shared_ptr<const PartNames>& beforeNames, int n, const CutSpec& s,
                                      const ON_BoundingBox& region)
{
    std::vector<std::string> out;
    const Object* o = doc.find(id);
    if (!o) return out;
    auto after = brepForm(*o->geometry);
    auto b0 = brepForm(*before);
    if (!after || !b0) return out;
    const double tol = doc.absoluteTolerance();
    const CutNaming cn =
        cutNaming(*after, *b0, before, beforeNames, id, o->madeBy ? stepCommandWord(o->madeBy->command) : std::string(), region, tol);
    if (!cn.names) return out;
    auto nn = std::make_shared<PartNames>(*cn.names);
    const std::vector<int>& made = cn.made;
    std::map<std::string, int> used;
    for (const FaceName& f : nn->faces) used[f.alias]++;
    const std::string pre = "cut" + std::to_string(n) + ".";
    const ON_3dVector z = s.plane.zaxis, x = s.plane.xaxis, y = s.plane.yaxis;
    for (int f : made) {
        if (f < 0 || f >= int(nn->faces.size())) continue;
        const FacePoint fp = faceMiddleNormal(*after, f);
        const double dz = fp.normal * z;
        std::string base;
        if (dz > 0.9) base = s.mode == CutMode::Join ? "top" : "floor";
        else if (dz < -0.9) base = "bottom";
        else if (!after->m_F[f].IsPlanar(nullptr, 10 * tol)) base = "wall";
        else {
            // A wall is named by the side of the cut it stands on: a cut's wall faces into the hole, an added block's out.
            const ON_3dVector side = s.mode == CutMode::Join ? fp.normal : -fp.normal;
            const double dx = side * x, dy = side * y;
            base = std::abs(dx) >= std::abs(dy) ? (dx > 0 ? "wall.e" : "wall.w") : (dy > 0 ? "wall.n" : "wall.s");
        }
        std::string alias = pre + base;
        for (int k = 2; used.count(alias); ++k) alias = pre + base + "." + std::to_string(k);
        used[alias]++;
        nn->faces[size_t(f)].alias = alias;
        nn->faces[size_t(f)].full = "DrawCut/" + alias;
        out.push_back(alias);
    }
    doc.setObjectPartNames(id, nn);
    return out;
}

std::string opOf(CutMode m)
{
    switch (m) {
    case CutMode::Join: return "Union";
    case CutMode::Intersect: return "Intersection";
    default: return "Difference";
    }
}

Modifier booleanLayer(ModifierStack& s, const std::string& op, const std::string& cutterUuid, std::shared_ptr<const ON_Geometry> shape,
                      const CutSpec& spec, const ON_Geometry& input)
{
    Modifier m = defaultModifier(ModKind::Boolean, input, ON_Plane::World_xy);
    m.id = "m" + std::to_string(s.nextId++);
    m.param("Op")->text = op;
    m.param("Cutter")->text = cutterUuid;
    m.param("Shape")->geometry = std::move(shape);
    m.param("Up")->vector = spec.plane.zaxis;
    setRim(m, spec);
    return m;
}

// A new object holding `base` with one Boolean layer (Slice's piece, Inset's plate); 0 with `why`.
ObjectId addLivePiece(Document& doc, const Object& from, std::shared_ptr<const ON_Geometry> base, Modifier layer, const std::string& name,
                      std::string& why)
{
    const ObjectId id = doc.add(*base, from.layer);
    if (!id) return why = "the piece could not be added", 0;
    auto s = std::make_shared<ModifierStack>();
    s->base = base;
    layer.id = "m1";
    s->nextId = 2;
    s->layers.push_back(layer);
    s->cache.resize(1);
    std::vector<std::string> problems;
    if (!applyStack(doc, id, s, &why, &problems) || !problems.empty()) {
        if (why.empty() && !problems.empty()) why = problems.front();
        doc.remove(id);
        return 0;
    }
    doc.setObjectName(id, name);
    if (from.color != ON_Color::UnsetColor) doc.setObjectColor(id, from.color);
    return id;
}

}  // namespace

// ---- card MTOOLS: panels (Mode=Gap) and a SubD's plane cut and panels --------------------------------------------------------

namespace {

// The pieces of a result that do not touch each other (a brep's shells, a mesh's parts), the biggest first.
std::vector<std::unique_ptr<ON_Geometry>> piecesApart(const ON_Geometry& g)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) {
        ON_SimpleArray<ON_Mesh*> parts;
        m->GetConnectedComponents(false, true, &parts);
        for (int i = 0; i < parts.Count(); ++i) out.emplace_back(parts[i]);
    } else if (auto b = brepForm(g)) {
        for (auto& p : pieces(*b)) out.emplace_back(p.release());
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a->BoundingBox().Diagonal().Length() > b->BoundingBox().Diagonal().Length();
    });
    return out;
}

// After a live gap cut: when the object fell apart, the object keeps the first panel (its Boolean layer keeps only the
// piece nearest that panel's middle) and each other panel is an object of its own on the same base with the same layer
// keeping its piece; all follow the cutter.
void gapPanels(Document& doc, ObjectId id, const Object& from, const std::shared_ptr<const ON_Geometry>& base, const std::string& name,
               int cutN, DrawCutResult& r)
{
    const Object* o = doc.find(id);
    if (!o || !o->modifiers || o->modifiers->layers.empty()) return;
    const auto parts = piecesApart(*o->geometry);
    if (parts.size() < 2) {
        r.note += (r.note.empty() ? "" : " ") + std::string("The gap did not split the object (a groove only): draw the line right across it, "
                                                            "or Depth=Through.");
        return;
    }
    const size_t li = o->modifiers->layers.size() - 1;
    auto n = editedCopy(*o->modifiers, li);
    Modifier& m = n->layers[li];
    if (!m.param("Keep") || !m.param("KeepNear")) return;
    m.param("Keep")->flag = true;
    m.param("KeepNear")->point = parts[0]->BoundingBox().Center();
    const Modifier layer = m;
    std::string why;
    if (!applyStack(doc, id, n, &why)) return;
    doc.setObjectName(id, name + ".panel1");
    for (size_t i = 1; i < parts.size(); ++i) {
        Modifier pm = layer;
        pm.param("KeepNear")->point = parts[i]->BoundingBox().Center();
        const ObjectId p = addLivePiece(doc, from, base, pm, name + ".panel" + std::to_string(i + 1), why);
        if (p) r.panels.push_back(p);
    }
    (void)cutN;
}

// The line a gap follows, in the drawing plane's x,y: a polyline's points, a curve's or a custom curve's points along it.
std::vector<ON_2dPoint> gapLine(const CutSpec& s, double tol, bool& closed)
{
    closed = s.closed && s.points.size() >= 3;
    if (s.shape == CutShape::Polyline) return s.points;
    std::unique_ptr<ON_Curve> c;
    if (s.shape == CutShape::Curve && s.points.size() >= 2) {
        std::vector<ON_3dPoint> w;
        for (const ON_2dPoint& q : s.points) w.push_back(s.plane.PointAt(q.x, q.y));
        c = s.curveThrough ? curveThroughPoints(w, 3, closed) : curveFromControlPoints(w, 3, closed);
    } else if (s.shape == CutShape::Custom && s.custom) {
        c.reset(s.custom->DuplicateCurve());
        if (s.customLocal) {
            ON_Xform place;
            place.Rotation(ON_xy_plane, s.plane);
            c->Transform(place);
        }
        closed = c->IsClosed() != 0;
    }
    std::vector<ON_2dPoint> out;
    if (!c) return out;
    const ON_Interval d = c->Domain();
    const int n = 96;
    for (int i = 0; i <= n; ++i) {
        if (closed && i == n) break;
        double x = 0, y = 0;
        s.plane.ClosestPointTo(c->PointAt(d.ParameterAt(double(i) / n)), &x, &y);
        if (out.empty() || out.back().DistanceTo(ON_2dPoint(x, y)) > tol) out.emplace_back(x, y);
    }
    return out;
}

DrawCutResult subdCut(Document& doc, ObjectId id, const CutSpec& spec)
{
    DrawCutResult r;
    r.target = id;
    const double tol = doc.absoluteTolerance();
    const Object* t = doc.find(id);
    const ON_SubD* sd = t ? ON_SubD::Cast(t->geometry.get()) : nullptr;
    if (!sd) return r.why = "no SubD " + std::to_string(id), r;
    const SubDNet net = subdNet(*sd);
    r.facesBefore = int(net.faces.size());
    const std::string name = t->name.empty() ? "object" + std::to_string(id) : t->name;
    const Object from = *t;
    std::vector<SubDNet> first, second;
    std::string why;
    if (spec.shape == CutShape::Plane) {
        ON_Plane cp;
        if (!cutPlaneOf(spec, cp)) return r.why = "Shape=Plane needs a line: two points on the face (Points=x,y;x,y)", r;
        const SubDField f = planeField(cp);
        if (spec.mode == CutMode::Intersect) {
            first = subdSide(net, f, 0, +1, true, spec.lipSharp, &why);
        } else {
            first = subdSide(net, f, 0, -1, true, spec.lipSharp, &why);
            if (spec.mode == CutMode::Slice) second = subdSide(net, f, 0, +1, true, spec.lipSharp, &why);
        }
    } else {
        bool closed = false;
        const std::vector<ON_2dPoint> line = gapLine(spec, tol, closed);
        if (line.size() < 2) return r.why = "Mode=Gap on a SubD follows a line drawn on it: Shape=Polyline (Points=x,y;x,y;...), Curve or Custom", r;
        const double half = gapWidthOf(spec) / 2;
        const SubDField f = lineField(spec.plane, line, closed);
        first = subdSide(net, f, half, +1, true, spec.lipSharp, &why);
        second = subdSide(net, f, -half, -1, true, spec.lipSharp, &why);
    }
    std::vector<SubDNet> all = first;
    all.insert(all.end(), second.begin(), second.end());
    if (all.empty()) return r.why = "the cut leaves nothing of the SubD" + (why.empty() ? std::string() : ": " + why), r;
    if (spec.mode == CutMode::Gap && all.size() < 2)
        return r.why = "the line does not split the SubD (draw it right across, past both edges)", r;
    std::vector<std::unique_ptr<ON_SubD>> made;
    for (const SubDNet& piece : all) {
        std::string w;
        auto s = subdOfNet(piece, sd, &w);
        if (!s) return r.why = "a piece could not be made a SubD: " + w, r;
        made.push_back(std::move(s));
    }
    if (!doc.replace(id, *made[0])) return r.why = "the cut SubD is not valid", r;
    const bool panels = spec.mode == CutMode::Gap;
    if (panels) doc.setObjectName(id, name + ".panel1");
    int facesAfter = int(all[0].faces.size());
    for (size_t i = 1; i < made.size(); ++i) {
        const ObjectId p = doc.add(*made[i], from.layer);
        if (!p) continue;
        facesAfter += int(all[i].faces.size());
        std::string nm;
        if (panels) nm = name + ".panel" + std::to_string(i + 1);
        else nm = name + (i < first.size() ? ".part" + std::to_string(i + 1) : ".slice" + std::to_string(i - first.size() + 1));
        doc.setObjectName(p, nm);
        if (from.color != ON_Color::UnsetColor) doc.setObjectColor(p, from.color);
        r.panels.push_back(p);
        if (!r.piece && !panels && i >= first.size()) r.piece = p;
    }
    r.ok = true;
    r.facesAfter = facesAfter;
    char buf[160];
    std::snprintf(buf, sizeof buf, "SubD %s: %zu %s (control faces %d -> %d), the cut closed and its lips %s. Not live on a SubD (no cutter kept): "
                  "Undo and cut again to change it.",
                  panels ? "split into panels" : "cut", made.size(), made.size() == 1 ? "piece" : "pieces", r.facesBefore, facesAfter,
                  spec.lipSharp ? "creased" : "kept soft");
    r.note = buf;
    return r;
}

}  // namespace

std::string DrawCutResult::text() const
{
    if (!ok) return "DrawCut: nothing was changed: " + why;
    std::string s;
    if (!target) {
        s = "Cutter made as object " + std::to_string(cutter) + " (" + std::to_string(copies) + (copies == 1 ? " solid" : " solids") + ", volume " +
            short6(volumeAfter) + ").";
        return s + (note.empty() ? "" : " " + note);
    }
    s = "Object " + std::to_string(target) + ": volume " + short6(volumeBefore) + " -> " + short6(volumeAfter) + " (" +
        (volumeAfter >= volumeBefore ? "+" : "") + short6(volumeAfter - volumeBefore) + "), faces " + std::to_string(facesBefore) + " -> " +
        std::to_string(facesAfter) + ".";
    if (copies > 1) s += " " + std::to_string(copies) + " cuts at once.";
    if (!newFaces.empty()) {
        s += " New faces: ";
        for (size_t i = 0; i < newFaces.size() && i < 12; ++i) s += (i ? ", " : "") + newFaces[i];
        if (newFaces.size() > 12) s += " and " + std::to_string(newFaces.size() - 12) + " more";
        s += ".";
    }
    if (piece) s += " The piece is object " + std::to_string(piece) + " (volume " + short6(pieceVolume) + ").";
    if (!panels.empty()) {  // card MTOOLS
        s += " Panels: object " + std::to_string(target);
        for (ObjectId p : panels) s += ", " + std::to_string(p);
        s += " (" + std::to_string(panels.size() + 1) + " pieces).";
    }
    if (cutter) {
        s += " Cutter: object " + std::to_string(cutter) + " on the Cutters layer";
        s += layer.empty() ? "." : "; live as layer " + layer + " of the object's modifier stack (move or EditCutters the cutter and the cut follows; ApplyCutters bakes it).";
    }
    return s + (note.empty() ? "" : " " + note);
}

// DrawCut follow-up 2: the slow part of drawCut (the cutter and its Booleans, on a copy of the object's stack) as work that
// needs no document, for a thread; drawCut after it finds the results kept (applyCutterBoolean's memo) and only applies
// them. Empty when there is nothing slow to do first (no live cut, a SubD, a knife ...).
std::function<void()> drawCutWarmup(const Document& doc, ObjectId targetId, const CutSpec& spec)
{
    const Object* t = targetId ? doc.find(targetId) : nullptr;
    if (!t || !t->geometry || !spec.live || spec.mode == CutMode::Make || spec.mode == CutMode::Knife || spec.mode == CutMode::Gap) return {};
    if (ON_SubD::Cast(t->geometry.get())) return {};
    const double tol = doc.absoluteTolerance();
    std::shared_ptr<const ON_Brep> depthBody;
    if (const ON_Mesh* m = ON_Mesh::Cast(t->geometry.get())) {
        ON_3dPoint corners[8];
        m->BoundingBox().GetCorners(corners);
        depthBody.reset(ON_BrepBox(corners));
    } else {
        depthBody = brepForm(*t->geometry);
        if (!depthBody || !depthBody->IsSolid()) return {};
    }
    auto stack = std::make_shared<ModifierStack>(*stackOf(doc, *t));
    const std::shared_ptr<const ON_Geometry> geometry = t->geometry;
    const auto names = partNamesOf(*t, tol);
    const std::string madeBy = t->madeBy ? stepCommandWord(t->madeBy->command) : std::string();
    return [stack, depthBody, geometry, spec, tol, names, madeBy, targetId] {
        CutterBuild cb = buildCutter(spec, depthBody.get(), tol);
        if (!cb.solid) return;
        std::shared_ptr<const ON_Geometry> shape(cb.solid.release());
        std::shared_ptr<const ON_Geometry> innerShape(cb.inner ? cb.inner.release() : nullptr);
        const auto input = evaluateStack(*stack, tol, true).geometry;
        const ON_Geometry& in = input ? *input : *geometry;
        Modifier m = booleanLayer(*stack, opOf(spec.mode), "-", shape, spec, in);
        std::string why;
        if (auto res = applyModifier(m, in, *stack, tol, true, why)) {
            (void)volumeOf(res.get());
            auto after = brepForm(*res);
            auto b0 = brepForm(*geometry);
            if (after && b0) (void)cutNaming(*after, *b0, geometry, names, targetId, madeBy, shape->BoundingBox(), tol);
        }
        (void)volumeOf(geometry.get());
        if (spec.mode == CutMode::Slice || spec.mode == CutMode::Inset) {
            const bool inset = spec.mode == CutMode::Inset;
            if (inset && !innerShape) return;
            ModifierStack tmp;
            Modifier pm = booleanLayer(tmp, "Intersection", "-", inset ? innerShape : shape, spec, *geometry);
            pm.param("Rim")->number = 0;
            pm.param("RimSide")->text = "None";
            if (inset) {
                pm.param("Part")->text = "Inner";
                pm.param("Move")->vector = -spec.plane.zaxis * spec.thickness;
            }
            if (auto pc = applyModifier(pm, in, tmp, tol, true, why)) (void)volumeOf(pc.get());
        }
    };
}

DrawCutResult drawCut(Document& doc, ObjectId targetId, const CutSpec& specIn)
{
    // DrawCut follow-up 2: each step's time in the result (r.steps), for the timings and the "this will take a while" guess.
    auto clock0 = std::chrono::steady_clock::now();
    DrawCutResult r;
    auto lap = [&](const char* what) {
        const auto now = std::chrono::steady_clock::now();
        r.steps.emplace_back(what, std::chrono::duration<double, std::milli>(now - clock0).count());
        clock0 = now;
    };
    const double tol = doc.absoluteTolerance();
    CutSpec spec = specIn;
    const Object* t = targetId ? doc.find(targetId) : nullptr;
    if (targetId && !t) return r.why = "no object " + std::to_string(targetId), r;
    if (t && ON_SubD::Cast(t->geometry.get())) {
        // Card MTOOLS: a SubD is cut by a plane (Shape=Plane) or split into panels (Mode=Gap) on its control net.
        if (spec.shape == CutShape::Plane || spec.mode == CutMode::Gap) return subdCut(doc, targetId, spec);
        return r.why = "the object is a SubD: DrawCut cuts a SubD only with Shape=Plane (Cut or Slice) or Mode=Gap (panels). Turn it into a "
                       "polysurface (ToNURBS) or a mesh (ToMesh) for the other cuts",
               r;
    }
    if (spec.shape == CutShape::Plane && spec.mode != CutMode::Cut && spec.mode != CutMode::Slice && spec.mode != CutMode::Intersect &&
        spec.mode != CutMode::Make)
        return r.why = "Shape=Plane works with Mode=Cut (one side taken away), Slice (both kept) or Intersect (only the side taken)", r;
    const bool isMesh = t && ON_Mesh::Cast(t->geometry.get());
    if (spec.mode == CutMode::Make || !t) {
        CutterBuild cb = buildCutter(spec, nullptr, tol);
        if (!cb.solid) return r.why = cb.why, r;
        r.cutter = doc.add(*cb.solid, -1);
        if (!r.cutter) return r.why = "the cutter could not be added", r;
        setCutSpec(doc, r.cutter, spec);
        r.ok = true;
        r.copies = cb.copies;
        r.volumeAfter = volumeOf(cb.solid.get());
        if (!t && specIn.mode != CutMode::Make) r.note = "No object was picked, so the cutter was only made (Mode=Make).";
        return r;
    }
    std::unique_ptr<ON_Brep> body = isMesh ? nullptr : brepForm(*t->geometry);
    if (!isMesh && (!body || !body->IsSolid())) return r.why = "the object is not a closed solid (DrawCut cuts closed polysurfaces and closed meshes)", r;
    if (isMesh && !ON_Mesh::Cast(t->geometry.get())->IsClosed()) return r.why = "the mesh is not closed", r;
    char ubuf[64];
    ON_UuidToString(t->uuid, ubuf);
    spec.targetUuid = ubuf;
    // A mesh has no faces to ray: its box stands in for the depth.
    std::unique_ptr<ON_Brep> meshBox;
    if (isMesh) {
        ON_BoundingBox bb = t->geometry->BoundingBox();
        ON_3dPoint corners[8];
        bb.GetCorners(corners);
        meshBox.reset(ON_BrepBox(corners));
    }
    const ON_Brep* depthBody = body ? body.get() : meshBox.get();
    r.target = targetId;
    r.volumeBefore = volumeOf(t->geometry.get());
    r.facesBefore = facesOf(t->geometry.get());
    if (spec.mode == CutMode::Knife) {
        if (isMesh) return r.why = "Knife works on polysurfaces here (a mesh: use KnifeProject)", r;
        std::string why;
        auto outline = cutOutline(spec, tol, why);
        if (!outline) return r.why = why, r;
        std::vector<std::unique_ptr<ON_Curve>> held;
        std::vector<const ON_Geometry*> cutters;
        // Card DCUT-4: a ring scores both its circles.
        std::unique_ptr<ON_Curve> innerRing;
        if (spec.shape == CutShape::Ring) innerRing = std::make_unique<ON_ArcCurve>(ON_Circle(spec.plane, spec.radius - ringWidthOf(spec)));
        for (const ON_Xform& x : cutCopyTransforms(spec, body.get(), tol)) {
            for (const ON_Curve* o : {outline.get(), innerRing.get()}) {
                if (!o) continue;
                std::unique_ptr<ON_Curve> c(o->DuplicateCurve());
                c->Transform(x);
                cutters.push_back(c.get());
                held.push_back(std::move(c));
            }
        }
        BrepPieces bp = cutBrep(*body, cutters, -spec.plane.zaxis, tol);
        if (!bp.whole || !bp.cut) return r.why = "the outline does not cross the object's faces" + (bp.warning.empty() ? std::string() : ": " + bp.warning), r;
        if (!doc.replace(targetId, *bp.whole)) return r.why = "the scored object is not valid", r;
        r.ok = true;
        r.copies = int(cutters.size());
        r.volumeAfter = volumeOf(doc.find(targetId)->geometry.get());
        r.facesAfter = facesOf(doc.find(targetId)->geometry.get());
        r.note = "Knife only scored the faces (the volume is the same); the new edges can be filleted or pushed.";
        return r;
    }
    lap("prepare");
    CutterBuild cb = buildCutter(spec, depthBody, tol);
    if (!cb.solid) return r.why = cb.why, r;
    r.copies = cb.copies;
    lap("cutter");
    const int cutN = nextCutNumber(*t, tol);
    const auto beforeGeo = t->geometry;
    const auto beforeNames = partNamesOf(*t, tol);
    const std::string targetName = t->name.empty() ? "object" + std::to_string(targetId) : t->name;
    const Object targetCopy = *t;
    // The cutter object on the Cutters layer, drawn as wires.
    r.cutter = doc.add(*cb.solid, cuttersLayer(doc));
    if (!r.cutter) return r.why = "the cutter could not be added", r;
    setCutSpec(doc, r.cutter, spec);
    doc.setObjectName(r.cutter, targetName + ".cutter" + std::to_string(cutN));
    doc.setObjectDisplayMode(r.cutter, "Wireframe");
    const Object* co = doc.find(r.cutter);
    const std::string cutterUuid = uuidText(co->uuid);
    std::shared_ptr<const ON_Geometry> shape(cb.solid.release());
    std::shared_ptr<const ON_Geometry> innerShape(cb.inner ? cb.inner.release() : nullptr);
    const std::string op = opOf(spec.mode);
    std::string why;
    auto undoCutter = [&] { doc.remove(r.cutter); r.cutter = 0; };
    if (spec.live) {
        t = doc.find(targetId);
        auto s = stackOf(doc, *t);
        const auto input = evaluateStack(*s, tol, true).geometry;
        Modifier m = booleanLayer(*s, op, cutterUuid, shape, spec, input ? *input : *t->geometry);
        r.layer = m.id;
        s->layers.push_back(m);
        s->cache.resize(s->layers.size());
        lap("stack before");
        StackResult sr = evaluateStack(*s, tol, true);
        lap("boolean");
        if (!sr.problems.empty()) {
            undoCutter();
            r.layer.clear();
            std::string p = sr.problems.back();
            return r.why = "the cut could not be made (" + p + ")", r;
        }
        if (!applyStack(doc, targetId, s, &why)) {
            undoCutter();
            return r.why = why, r;
        }
        lap("apply");
        if (spec.mode == CutMode::Gap) gapPanels(doc, targetId, targetCopy, input ? input : beforeGeo, targetName, cutN, r);
        if (spec.mode == CutMode::Slice || spec.mode == CutMode::Inset) {
            const bool inset = spec.mode == CutMode::Inset;
            ModifierStack tmp;
            Modifier pm = booleanLayer(tmp, "Intersection", cutterUuid, inset ? innerShape : shape, spec, *beforeGeo);
            pm.param("Rim")->number = 0;
            pm.param("RimSide")->text = "None";
            if (inset) {
                pm.param("Part")->text = "Inner";
                pm.param("Move")->vector = -spec.plane.zaxis * spec.thickness;
            }
            const std::shared_ptr<const ON_Geometry> pieceBase = input ? input : beforeGeo;
            r.piece = addLivePiece(doc, targetCopy, pieceBase, pm, targetName + (inset ? ".inset" : ".slice") + std::to_string(cutN), why);
            if (!r.piece) r.note = "The piece could not be made: " + why + ".";
        }
    } else {
        t = doc.find(targetId);  // the document has changed since (layers, objects added): found again
        std::unique_ptr<ON_Geometry> res = applyCutterBoolean(*t->geometry, *shape, op, ON_3dVector::ZeroVector, 0, CutSide::None, spec.plane.zaxis, tol, why);
        if (!res) {
            undoCutter();
            return r.why = "the cut could not be made (" + why + ")", r;
        }
        if (const RimFinish rf = rimOf(spec); rf.size > 0) {
            if (auto rr = applyCutterBoolean(*t->geometry, *shape, op, ON_3dVector::ZeroVector, rf.size, rf.side, spec.plane.zaxis, tol, why, rf.chamfer))
                res = std::move(rr);
        }
        if (spec.mode == CutMode::Slice || spec.mode == CutMode::Inset) {
            const bool inset = spec.mode == CutMode::Inset;
            auto pc = applyCutterBoolean(*beforeGeo, inset ? *innerShape : *shape, "Intersection",
                                         inset ? ON_3dVector(-spec.plane.zaxis * spec.thickness) : ON_3dVector::ZeroVector, 0, CutSide::None,
                                         spec.plane.zaxis, tol, why);
            if (pc) {
                r.piece = doc.add(*pc, targetCopy.layer);
                if (r.piece) doc.setObjectName(r.piece, targetName + (inset ? ".inset" : ".slice") + std::to_string(cutN));
            } else {
                r.note = "The piece could not be made: " + why + ".";
            }
        }
        if (!doc.replace(targetId, *res)) {
            undoCutter();
            return r.why = "the result is not valid", r;
        }
        if (spec.mode == CutMode::Gap) {  // card MTOOLS: not live: each piece an object of its own
            const auto parts = piecesApart(*doc.find(targetId)->geometry);
            if (parts.size() >= 2) {
                doc.replace(targetId, *parts[0]);
                doc.setObjectName(targetId, targetName + ".panel1");
                for (size_t i = 1; i < parts.size(); ++i) {
                    const ObjectId p = doc.add(*parts[i], targetCopy.layer);
                    if (!p) continue;
                    doc.setObjectName(p, targetName + ".panel" + std::to_string(i + 1));
                    if (targetCopy.color != ON_Color::UnsetColor) doc.setObjectColor(p, targetCopy.color);
                    r.panels.push_back(p);
                }
            }
        }
    }
    r.ok = true;
    r.cutNumber = cutN;
    const Object* after = doc.find(targetId);
    r.volumeAfter = volumeOf(after->geometry.get());
    r.facesAfter = facesOf(after->geometry.get());
    if (r.piece) r.pieceVolume = volumeOf(doc.find(r.piece)->geometry.get());
    lap("pieces");
    if (!isMesh) r.newFaces = nameCutFaces(doc, targetId, beforeGeo, beforeNames, cutN, spec, shape->BoundingBox());
    lap("face names");
    if (std::getenv("DNURBS_CUT_TIMING")) {
        std::string t;
        for (const auto& [what, ms] : r.steps) t += " " + what + " " + std::to_string(int(ms));
        std::fprintf(stderr, "    drawCut steps (ms):%s\n", t.c_str());
    }
    if (std::abs(r.volumeAfter - r.volumeBefore) <= std::max(1e-9, 1e-9 * r.volumeBefore) && spec.mode != CutMode::Join)
        r.note += (r.note.empty() ? "" : " ") + std::string("The volume did not change: the cutter may miss the object (check Face=, Center= and Depth=).");
    return r;
}

bool rebuildCutter(Document& doc, ObjectId cutter, const CutSpec& s, std::string* why)
{
    const Object* c = doc.find(cutter);
    if (!c) return failed(why, "no object " + std::to_string(cutter), false);
    const double tol = doc.absoluteTolerance();
    const auto users = cutterUsers(doc, cutter);
    std::unique_ptr<ON_Brep> body;
    if (!users.empty()) {
        const Object* t = doc.find(users.front().first);
        if (t && t->modifiers) body = bodyOf(layerInput(*t->modifiers, size_t(users.front().second.front()), tol, false).get());
    }
    CutterBuild cb = buildCutter(s, body.get(), tol);
    if (!cb.solid) return failed(why, cb.why, false);
    const std::optional<CutSpec> old = cutSpecOf(*c);
    setCutSpec(doc, cutter, s);
    // A change of mode between Cut, Join and Intersect changes the layers' operation.
    if (old && old->mode != s.mode) {
        for (const auto& [target, idx] : users) {
            const Object* t = doc.find(target);
            if (!t || !t->modifiers) continue;
            auto n = editedCopy(*t->modifiers, size_t(idx.front()));
            for (int i : idx)
                if (lower(n->layers[size_t(i)].param("Part")->text) != "inner" && lower(n->layers[size_t(i)].param("Op")->text) != "intersection")
                    n->layers[size_t(i)].param("Op")->text = opOf(s.mode);
            applyStack(doc, target, n);
        }
    }
    if (!doc.replace(cutter, *cb.solid)) return failed(why, "the new cutter is not valid", false);
    return true;
}

int applyCutters(Document& doc, ObjectId target, bool deleteCutters, std::string* why)
{
    const Object* o = doc.find(target);
    if (!o) return failed(why, "no object " + std::to_string(target), -1);
    if (!o->modifiers) return failed(why, "object " + std::to_string(target) + " has no live cuts", -1);
    int last = -1, count = 0;
    for (size_t i = 0; i < o->modifiers->layers.size(); ++i)
        if (o->modifiers->layers[i].kind == ModKind::Boolean) last = int(i), ++count;
    if (last < 0) return failed(why, "object " + std::to_string(target) + " has no live cuts (no Boolean layers)", -1);
    const std::vector<ObjectId> cutters = cuttersOf(doc, target);
    if (!collapseStack(doc, target, last, why)) return -1;
    if (deleteCutters)
        for (ObjectId c : cutters)
            if (cutterUsers(doc, c).empty()) doc.remove(c);
    return count;
}

ObjectId extractCutter(Document& doc, ObjectId target, const std::string& layer, std::string* why)
{
    const Object* o = doc.find(target);
    if (!o || !o->modifiers) return failed(why, "object " + std::to_string(target) + " has no live cuts", 0);
    int i = -1;
    if (trim(layer).empty()) {
        for (size_t k = 0; k < o->modifiers->layers.size(); ++k)
            if (o->modifiers->layers[k].kind == ModKind::Boolean) i = int(k);
    } else {
        i = layerIndex(*o->modifiers, layer);
    }
    if (i < 0 || o->modifiers->layers[size_t(i)].kind != ModKind::Boolean)
        return failed(why, "no Boolean layer '" + layer + "' on object " + std::to_string(target), 0);
    const Modifier& m = o->modifiers->layers[size_t(i)];
    const ModParam* sh = m.param("Shape");
    if (!sh || !sh->geometry) return failed(why, "the layer has no cutter shape", 0);
    std::optional<CutSpec> spec;
    if (const Object* c = doc.findUuid(ON_UuidFromString(m.param("Cutter")->text.c_str()))) spec = cutSpecOf(*c);
    const ObjectId id = doc.add(*sh->geometry, cuttersLayer(doc));
    if (!id) return failed(why, "the cutter could not be added", 0);
    if (spec) {
        spec->targetUuid.clear();
        setCutSpec(doc, id, *spec);
    }
    doc.setObjectDisplayMode(id, "Wireframe");
    doc.setObjectName(id, "cutter." + m.id);
    return id;
}

ObjectId extractFacesOutline(Document& doc, ObjectId target, const std::vector<int>& faces, std::string* why)
{
    const Object* o = doc.find(target);
    if (!o) return failed(why, "no object " + std::to_string(target), 0);
    auto b = brepForm(*o->geometry);
    if (!b) return failed(why, "the object is no polysurface", 0);
    ON_SimpleArray<int> fi;
    for (int f : faces)
        if (f >= 0 && f < b->m_F.Count()) fi.Append(f);
    if (fi.Count() == 0) return failed(why, "no such faces", 0);
    std::unique_ptr<ON_Brep> sub(b->SubBrep(fi.Count(), fi.Array()));
    if (!sub) return failed(why, "the faces could not be taken", 0);
    ON_SimpleArray<const ON_Curve*> naked;
    std::vector<std::unique_ptr<ON_Curve>> held;
    for (int e = 0; e < sub->m_E.Count(); ++e)
        if (sub->m_E[e].m_ti.Count() == 1) {
            held.emplace_back(sub->m_E[e].DuplicateCurve());
            naked.Append(held.back().get());
        }
    ON_SimpleArray<ON_Curve*> joined;
    ON_JoinCurves(naked, joined, 10 * doc.absoluteTolerance());
    ON_Curve* best = nullptr;
    double bestLen = -1;
    for (int i = 0; i < joined.Count(); ++i) {
        const double len = joined[i] ? joined[i]->BoundingBox().Diagonal().Length() : 0;
        if (joined[i] && joined[i]->IsClosed() && len > bestLen) bestLen = len, best = joined[i];
    }
    ObjectId id = 0;
    if (best) id = doc.add(*best, cuttersLayer(doc));
    for (int i = 0; i < joined.Count(); ++i) delete joined[i];
    if (!id) return failed(why, "the faces' border does not close", 0);
    doc.setObjectName(id, "cutter.outline");
    return id;
}

Info cutsInfo(const Document& doc, const Object& o)
{
    Info list = Info::listOf({});
    if (!o.modifiers) return list;
    for (const Modifier& m : o.modifiers->layers) {
        if (m.kind != ModKind::Boolean) continue;
        Info e = Info::mapOf();
        e.set("layer", Info::of(m.id));
        e.set("op", Info::of(m.param("Op")->text));
        e.set("on", Info::of(m.enabled));
        e.set("part", Info::of(m.param("Part")->text));
        const Object* c = doc.findUuid(ON_UuidFromString(m.param("Cutter")->text.c_str()));
        e.set("cutter", c ? Info::of(int(c->id)) : Info::of("gone (the layer keeps its last shape)"));
        if (c)
            if (auto s = cutSpecOf(*c)) {
                e.set("mode", Info::of(cutModeName(s->mode)));
                e.set("shape", Info::of(cutShapeName(s->shape)));
                e.set("depth", s->depthKind == CutDepth::Through ? Info::of("Through") : s->depthKind == CutDepth::ToFace ? Info::of("ToFace") : Info::of(s->depth));
                e.set("at", Info::of(s->plane.origin));
                e.set("normal", Info::of(s->plane.zaxis));
            }
        list.list.push_back(e);
    }
    return list;
}

// ---- card DCUT-LIST: the cutters as a list -------------------------------------------------------------------------------

namespace {

// The cutter object a Boolean layer uses (0: none, or gone); `byUuid` keeps those found.
ObjectId cutterOfLayer(const Document& doc, const Modifier& m, std::map<std::string, ObjectId>& byUuid)
{
    if (m.kind != ModKind::Boolean) return 0;
    const ModParam* c = m.param("Cutter");
    if (!c || c->text.empty()) return 0;
    const std::string u = lower(c->text);
    auto it = byUuid.find(u);
    if (it != byUuid.end()) return it->second;
    const Object* o = doc.findUuid(ON_UuidFromString(c->text.c_str()));
    return byUuid[u] = o ? o->id : 0;
}

// A Slice's or Inset's piece among a cutter's users: not the first (the target), its layer an Intersection made with it.
bool isPiece(const Document& doc, ObjectId user, ObjectId firstUser, const std::optional<CutSpec>& spec, ObjectId cutter)
{
    if (user == firstUser || !spec || (spec->mode != CutMode::Slice && spec->mode != CutMode::Inset && spec->mode != CutMode::Gap)) return false;
    const Object* o = doc.find(user);
    const Object* c = doc.find(cutter);
    if (!o || !o->modifiers || !c) return false;
    const std::string u = uuidText(c->uuid);
    for (const Modifier& m : o->modifiers->layers) {
        if (!usesCutter(m, u)) continue;
        if (spec->mode == CutMode::Gap) {  // card MTOOLS: a gap's other panels
            if (const ModParam* k = m.param("Keep"); k && k->flag) return true;
            continue;
        }
        if (lower(m.param("Op")->text) == "intersection") return true;
    }
    return false;
}

std::string shownName(const Object& o) { return o.name.empty() ? "object" + std::to_string(o.id) : o.name; }

}  // namespace

std::vector<CutterRow> cutterRows(const Document& doc, const std::vector<ObjectId>& objects)
{
    // One pass: every object's Boolean layers give the cutters it uses (the first object using one is its target); the
    // objects with a recipe that nothing uses are cutters of their own.
    std::map<std::string, ObjectId> byUuid;
    std::map<ObjectId, ObjectId> targetOf;  // cutter -> its target
    std::map<ObjectId, bool> onOf;          // cutter -> its layers on the target all on
    std::vector<std::pair<ObjectId, std::vector<ObjectId>>> groups;  // target -> its cutters in layer order
    for (const Object& o : doc.objects()) {
        if (!o.modifiers) continue;
        std::vector<ObjectId> mine;
        for (const Modifier& m : o.modifiers->layers) {
            const ObjectId c = cutterOfLayer(doc, m, byUuid);
            if (!c || c == o.id) continue;
            auto t = targetOf.find(c);
            if (t == targetOf.end()) {
                targetOf[c] = o.id;
                onOf[c] = m.enabled;
                mine.push_back(c);
            } else if (t->second == o.id) {
                onOf[c] = onOf[c] && m.enabled;
            }
        }
        if (!mine.empty()) groups.emplace_back(o.id, std::move(mine));
    }
    std::vector<ObjectId> loose;  // recipes that cut nothing
    for (const Object& o : doc.objects())
        if (!targetOf.count(o.id))
            for (const auto& kv : o.userStrings)
                if (kv.first == kCutterKey) {
                    loose.push_back(o.id);
                    break;
                }
    // By id (the document's order moves an object changed to its end): the rows keep their places as the cuts change.
    std::sort(groups.begin(), groups.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    std::sort(loose.begin(), loose.end());
    std::set<ObjectId> wantTargets, wantLoose;
    const bool all = objects.empty();
    for (ObjectId id : objects) {
        if (auto t = targetOf.find(id); t != targetOf.end()) wantTargets.insert(t->second);  // a cutter: its target's cutters
        else if (std::find(loose.begin(), loose.end(), id) != loose.end()) wantLoose.insert(id);
        else wantTargets.insert(id);
    }
    const auto& selected = doc.selected();
    const std::set<ObjectId> sel(selected.begin(), selected.end());
    std::vector<CutterRow> out;
    auto row = [&](ObjectId c, ObjectId target) {
        const Object* co = doc.find(c);
        if (!co) return;
        CutterRow r;
        r.cutter = c;
        r.target = target;
        r.name = shownName(*co);
        if (const Object* t = target ? doc.find(target) : nullptr) r.targetName = shownName(*t);
        if (const auto spec = cutSpecOf(*co)) {
            r.mode = cutModeName(spec->mode);
            r.shape = cutShapeName(spec->shape);
        }
        r.shown = !co->hidden;
        r.cutOn = target ? onOf[c] : true;
        r.selected = sel.count(c) != 0;
        out.push_back(std::move(r));
    };
    for (const auto& [t, cs] : groups)
        if (all || wantTargets.count(t))
            for (ObjectId c : cs) row(c, t);
    for (ObjectId c : loose)
        if (all || wantLoose.count(c)) row(c, 0);
    return out;
}

Info cutterRowsInfo(const Document& doc, const std::vector<ObjectId>& objects)
{
    Info list = Info::listOf({});
    for (const CutterRow& r : cutterRows(doc, objects)) {
        Info e = Info::mapOf();
        e.set("cutter", Info::of(int(r.cutter)));
        e.set("name", Info::of(r.name));
        e.set("target", r.target ? Info::of(int(r.target)) : Info::of("none (it cuts nothing)"));
        if (!r.targetName.empty()) e.set("target_name", Info::of(r.targetName));
        if (!r.mode.empty()) e.set("mode", Info::of(r.mode));
        if (!r.shape.empty()) e.set("shape", Info::of(r.shape));
        e.set("shown", Info::of(r.shown));
        e.set("cut", Info::of(r.cutOn));
        list.list.push_back(e);
    }
    return list;
}

bool setCutterCut(Document& doc, ObjectId cutter, bool on, std::string* why)
{
    const Object* c = doc.find(cutter);
    if (!c) return failed(why, "no object " + std::to_string(cutter), false);
    const auto users = cutterUsers(doc, cutter);
    if (users.empty()) return failed(why, "cutter " + std::to_string(cutter) + " cuts nothing", false);
    const std::optional<CutSpec> spec = cutSpecOf(*c);
    for (const auto& [target, idx] : users) {
        if (isPiece(doc, target, users.front().first, spec, cutter)) {
            if (const Object* p = doc.find(target)) doc.setState(target, !on, p->locked);  // the piece hidden while the cut is off
            continue;
        }
        const Object* t = doc.find(target);
        if (!t || !t->modifiers) continue;
        bool change = false;
        for (int i : idx) change = change || t->modifiers->layers[size_t(i)].enabled != on;
        if (!change) continue;
        auto n = editedCopy(*t->modifiers, size_t(idx.front()));
        for (int i : idx) n->layers[size_t(i)].enabled = on;
        std::string w;
        if (!applyStack(doc, target, n, &w)) return failed(why, "object " + std::to_string(target) + ": " + w, false);
    }
    return true;
}

ObjectId duplicateCutter(Document& doc, ObjectId cutter, std::string* why)
{
    const Object* c = doc.find(cutter);
    if (!c || !c->geometry) return failed(why, "no object " + std::to_string(cutter), ObjectId(0));
    const Object orig = *c;
    const auto users = cutterUsers(doc, cutter);
    const std::optional<CutSpec> spec = cutSpecOf(orig);
    if (users.empty() && !spec) return failed(why, "object " + std::to_string(cutter) + " is no cutter", ObjectId(0));
    const ObjectId id = doc.add(*orig.geometry, orig.layer);
    if (!id) return failed(why, "the copy could not be added", ObjectId(0));
    doc.setObjectUserStrings(id, orig.userStrings);
    doc.setObjectDisplayMode(id, "Wireframe");
    // A name of its own: the original's with -2, -3 ... (the first not taken).
    std::set<std::string> names;
    for (const Object& o : doc.objects()) names.insert(o.name);
    std::string base = shownName(orig);
    if (const size_t dash = base.rfind('-');
        dash != std::string::npos && dash + 1 < base.size() && base.find_first_not_of("0123456789", dash + 1) == std::string::npos)
        base = base.substr(0, dash);
    for (int k = 2;; ++k)
        if (!names.count(base + "-" + std::to_string(k))) {
            doc.setObjectName(id, base + "-" + std::to_string(k));
            break;
        }
    const std::string nu = uuidText(doc.find(id)->uuid);
    for (const auto& [target, idx] : users) {
        if (isPiece(doc, target, users.front().first, spec, cutter)) continue;
        const Object* t = doc.find(target);
        if (!t || !t->modifiers) continue;
        auto n = editedCopy(*t->modifiers, size_t(idx.front()) + 1);
        // Each layer the original has gets a twin right after it (from the last, so the places stay right).
        for (auto it = idx.rbegin(); it != idx.rend(); ++it) {
            Modifier m = n->layers[size_t(*it)];
            m.id = "m" + std::to_string(n->nextId++);
            m.param("Cutter")->text = nu;
            n->layers.insert(n->layers.begin() + *it + 1, m);
        }
        n->cache.assign(n->layers.size(), ModifierStack::Cached{});
        for (size_t k = 0; k <= size_t(idx.front()) && k < t->modifiers->cache.size(); ++k) n->cache[k] = t->modifiers->cache[k];
        std::string w;
        if (!applyStack(doc, target, n, &w)) {
            doc.remove(id);
            return failed(why, "object " + std::to_string(target) + ": " + w, ObjectId(0));
        }
    }
    return id;
}

bool deleteCutter(Document& doc, ObjectId cutter, bool* removedPieces, std::string* why)
{
    const Object* c = doc.find(cutter);
    if (!c) return failed(why, "no object " + std::to_string(cutter), false);
    const auto users = cutterUsers(doc, cutter);
    const std::optional<CutSpec> spec = cutSpecOf(*c);
    if (users.empty() && !spec) return failed(why, "object " + std::to_string(cutter) + " is no cutter", false);
    if (removedPieces) *removedPieces = false;
    for (const auto& [target, idx] : users) {
        if (isPiece(doc, target, users.front().first, spec, cutter)) {
            doc.remove(target);
            if (removedPieces) *removedPieces = true;
            continue;
        }
        const Object* t = doc.find(target);
        if (!t || !t->modifiers) continue;
        auto n = editedCopy(*t->modifiers, size_t(idx.front()));
        for (auto it = idx.rbegin(); it != idx.rend(); ++it) {
            n->layers.erase(n->layers.begin() + *it);
            n->cache.erase(n->cache.begin() + *it);
        }
        std::string w;
        if (!applyStack(doc, target, n, &w)) return failed(why, "object " + std::to_string(target) + ": " + w, false);
        if (n->layers.empty()) collapseStack(doc, target, -1, &w);  // its last layer gone: an ordinary object again
    }
    doc.remove(cutter);
    return true;
}

bool applyCutter(Document& doc, ObjectId cutter, bool deleteIt, std::string* why)
{
    const Object* c = doc.find(cutter);
    if (!c) return failed(why, "no object " + std::to_string(cutter), false);
    const auto users = cutterUsers(doc, cutter);
    if (users.empty()) return failed(why, "cutter " + std::to_string(cutter) + " cuts nothing (no live cut to bake)", false);
    const std::string u = uuidText(c->uuid);
    // Every user checked first, so nothing is baked when one is refused: the layers before this one must give the same
    // shape with it first (Booleans of the same kind: a cut taken away before or after another is the same).
    for (const auto& [target, idx] : users) {
        const ModifierStack& s = *doc.find(target)->modifiers;
        for (int i : idx) {
            const std::string op = lower(s.layers[size_t(i)].param("Op")->text);
            for (int k = 0; k < i; ++k) {
                const Modifier& m = s.layers[size_t(k)];
                if (usesCutter(m, u)) continue;
                if (m.kind != ModKind::Boolean || lower(m.param("Op")->text) != op)
                    return failed(why,
                                  "object " + std::to_string(target) + "'s layer " + m.id + " (" + modifierKindName(m.kind) +
                                      (m.kind == ModKind::Boolean ? " " + m.param("Op")->text : std::string()) +
                                      ") comes before this cut and would give another shape in the other order; ApplyCutters bakes them all",
                                  false);
            }
        }
    }
    for (const auto& user : users) {
        const ObjectId target = user.first;
        // Each layer using it moved to the front and baked, one at a time.
        for (int guard = 0; guard < 64; ++guard) {
            const Object* t = doc.find(target);
            if (!t || !t->modifiers) break;
            int i = -1;
            for (size_t k = 0; k < t->modifiers->layers.size(); ++k)
                if (usesCutter(t->modifiers->layers[k], u)) {
                    i = int(k);
                    break;
                }
            if (i < 0) break;
            std::string w;
            if (i > 0) {
                auto n = editedCopy(*t->modifiers, 0);
                Modifier m = n->layers[size_t(i)];
                n->layers.erase(n->layers.begin() + i);
                n->layers.insert(n->layers.begin(), m);
                n->cache.assign(n->layers.size(), ModifierStack::Cached{});
                if (!applyStack(doc, target, n, &w)) return failed(why, "object " + std::to_string(target) + ": " + w, false);
            }
            if (!collapseStack(doc, target, 0, &w)) return failed(why, "object " + std::to_string(target) + ": " + w, false);
        }
    }
    if (deleteIt && cutterUsers(doc, cutter).empty()) doc.remove(cutter);
    return true;
}

}  // namespace dn
