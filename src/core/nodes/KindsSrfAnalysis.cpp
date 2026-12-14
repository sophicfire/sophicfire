// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Surface analysis nodes (docs/commands/surface_intersect_nodes.md; batch 24 card J): area and volume moments,
// curvature at a point (Gaussian and mean, principal, osculating circles), the lines where a surface's curvature
// changes sign, control points, planarity, points inside a solid or a face's trims, a shape against a solid, a
// polysurface's edges, wireframe and topology, boxes taken apart, and points coloured by a value (curvature colours).
// The geometry is the core's (Measure.h, PointCurvature.h, Boolean.h, MoreIntersect.h); this file gives it ports.
#include <algorithm>
#include <cmath>
#include <map>

#include "core/Boolean.h"
#include "core/CurvatureAnalysis.h"
#include "core/Measure.h"
#include "core/MoreIntersect.h"
#include "core/PointCurvature.h"
#include "core/PointsFromObjects.h"
#include "core/SurfaceSolidMore.h"
#include "core/Tr.h"
#include "core/nodes/DataTree.h"
#include "core/nodes/KindsSrfShared.h"
#include "core/nodes/PanelShapes.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib::srfx {

namespace {

ON_3dVector vec(const double v[3]) { return ON_3dVector(v[0], v[1], v[2]); }

// Area or volume properties of a surface, polysurface, mesh or closed planar curve (area) or closed solid (volume).
bool massOf(RunArgs& a, bool volume, MassProperties& m, std::string& error)
{
    std::shared_ptr<const ON_Brep> keep;
    if (const ON_Brep* b = brepOf(a.in[0], keep)) {
        if (volume && !b->IsSolid()) {
            error = tr("Only a closed polysurface or mesh has a volume.");
            return false;
        }
        m = volume ? brepVolumeProperties(*b) : brepAreaProperties(*b);
        return true;
    }
    if (const auto* mesh = ON_Mesh::Cast(geometryOf(a.in[0]))) {
        if (volume && !mesh->IsClosed()) {
            error = tr("Only a closed polysurface or mesh has a volume.");
            return false;
        }
        m = volume ? meshVolumeProperties(*mesh) : meshAreaProperties(*mesh);
        return true;
    }
    if (const auto* c = curveOf(a.in[0]); c && !volume) {
        if (curveAreaProperties(*c, tolerance(a.ctx), m)) return true;
        error = tr("The curve must be closed and planar.");
        return false;
    }
    error = volume ? tr("Volume takes a closed polysurface or mesh.") : tr("Area takes a surface, polysurface, mesh or closed planar curve.");
    return false;
}

NodeKind momentsKind(const char* key, const char* name, bool volume)
{
    NodeKind k = kind(key, name, "Surface");
    k.inputs = {in("Geometry", Type::Geometry)};
    k.outputs = {out(volume ? "Volume" : "Area", Type::Number), out("Centroid", Type::Point), out("Inertia", Type::Vector),
                 out("Secondary", Type::Vector), out("Centroid Inertia", Type::Vector), out("Gyration", Type::Vector),
                 out("Principal", Type::Vector), out("Error", Type::Number)};
    k.run = [volume](RunArgs& a, std::string& error) {
        MassProperties m;
        if (!massOf(a, volume, m, error)) return false;
        if (volume && m.size < 0) {
            // A solid facing in: the same figures with the sign put right.
            m.size = -m.size;
            m.first = -m.first;
            for (auto& r : m.second)
                for (double& x : r) x = -x;
        }
        const Inertia i = inertiaOf(m);
        a.out[0].push_back(Value::number(m.size));
        a.out[1].push_back(Value::point(m.centroid()));
        a.out[2].push_back(Value::vector(vec(i.world)));
        a.out[3].push_back(Value::vector(vec(i.product)));
        a.out[4].push_back(Value::vector(vec(i.centroid)));
        a.out[5].push_back(Value::vector(vec(i.radii)));
        a.out[6].push_back(Value::vector(vec(i.principal)));
        a.out[7].push_back(Value::number(m.sizeError));
        return true;
    };
    return k;
}

// The bend of the first face at normalized (U, V).
// `poleAsZero`: at a pole or pinched point (no curvature) give zeros and a warning instead of an error, so lists stay
// aligned with the points asked about.
bool bendAt(RunArgs& a, SurfaceBend& bend, ON_Plane& frame, std::string& error, bool poleAsZero = true)
{
    std::shared_ptr<const ON_Brep> keep;
    const ON_BrepFace* f = faceIn(a, 0, keep, error);
    if (!f) return false;
    double u, v;
    ownUV(*f, number(a.in[1]), number(a.in[2]), u, v);
    const double size = f->Brep()->BoundingBox().Diagonal().Length();
    bend = surfaceBendAt(*f, u, v, f->m_bRev, size > 0 ? size : 1);
    frame = faceFrame(*f, u, v);
    if (!bend.ok) {
        if (!poleAsZero) {
            error = tr("The surface has no curvature there.");
            return false;
        }
        bend = SurfaceBend();
        bend.point = frame.origin;
        bend.normal = frame.zaxis;
        bend.most = frame.xaxis;
        bend.least = frame.yaxis;
        const std::string w = tr("No curvature at a pole or pinched point: 0 is given there.");
        if (std::find(a.warnings.begin(), a.warnings.end(), w) == a.warnings.end()) a.warnings.push_back(w);
    }
    return true;
}

// Where the Gaussian curvature changes sign, on a grid of res x res cells (marching squares), as polylines.
std::vector<std::unique_ptr<ON_Curve>> inflectionCurves(const ON_BrepFace& f, int res)
{
    const ON_Interval du = f.Domain(0), dv = f.Domain(1);
    const double size = std::max(f.Brep()->BoundingBox().Diagonal().Length(), 1e-9);
    std::vector<double> g(size_t((res + 1) * (res + 1)));
    auto at = [&](int i, int j) -> double& { return g[size_t(j * (res + 1) + i)]; };
    for (int j = 0; j <= res; ++j)
        for (int i = 0; i <= res; ++i) {
            const SurfaceBend b = surfaceBendAt(f, du.ParameterAt(double(i) / res), dv.ParameterAt(double(j) / res), f.m_bRev, size);
            at(i, j) = b.ok ? b.gauss : 0;
        }
    // A crossing on a grid edge, keyed by the edge: horizontal edges (i, j)-(i+1, j) get 2*(j*(res+1)+i), vertical ones +1.
    auto key = [&](int i, int j, bool vertical) { return 2 * (j * (res + 1) + i) + (vertical ? 1 : 0); };
    std::map<int, ON_2dPoint> where;
    auto cross = [&](int i, int j, bool vertical) {
        const int k = key(i, j, vertical);
        if (!where.count(k)) {
            const double a0 = at(i, j), a1 = vertical ? at(i, j + 1) : at(i + 1, j);
            const double t = std::abs(a1 - a0) > 0 ? a0 / (a0 - a1) : 0.5;
            const double s = (i + (vertical ? 0 : t)) / res, r = (j + (vertical ? t : 0)) / res;
            where[k] = ON_2dPoint(du.ParameterAt(s), dv.ParameterAt(r));
        }
        return k;
    };
    std::vector<std::pair<int, int>> segs;
    for (int j = 0; j < res; ++j)
        for (int i = 0; i < res; ++i) {
            const bool s0 = at(i, j) > 0, s1 = at(i + 1, j) > 0, s2 = at(i + 1, j + 1) > 0, s3 = at(i, j + 1) > 0;
            std::vector<int> e;  // crossed edges round the cell: bottom, right, top, left
            if (s0 != s1) e.push_back(cross(i, j, false));
            if (s1 != s2) e.push_back(cross(i + 1, j, true));
            if (s2 != s3) e.push_back(cross(i, j + 1, false));
            if (s3 != s0) e.push_back(cross(i, j, true));
            if (e.size() == 2) segs.emplace_back(e[0], e[1]);
            else if (e.size() == 4) segs.emplace_back(e[0], e[1]), segs.emplace_back(e[2], e[3]);
        }
    // Chain the segments through their shared crossings.
    std::multimap<int, size_t> ends;
    for (size_t s = 0; s < segs.size(); ++s) ends.emplace(segs[s].first, s), ends.emplace(segs[s].second, s);
    std::vector<char> used(segs.size(), 0);
    std::vector<std::unique_ptr<ON_Curve>> out;
    auto nextFrom = [&](int k) -> long {
        auto [lo, hi] = ends.equal_range(k);
        for (auto it = lo; it != hi; ++it)
            if (!used[it->second]) return long(it->second);
        return -1;
    };
    for (size_t s0 = 0; s0 < segs.size(); ++s0) {
        if (used[s0]) continue;
        used[s0] = 1;
        std::vector<int> chain = {segs[s0].first, segs[s0].second};
        for (int side = 0; side < 2; ++side) {
            for (;;) {
                const int endKey = chain.back();
                const long n = nextFrom(endKey);
                if (n < 0) break;
                used[size_t(n)] = 1;
                chain.push_back(segs[size_t(n)].first == endKey ? segs[size_t(n)].second : segs[size_t(n)].first);
            }
            std::reverse(chain.begin(), chain.end());
        }
        ON_Polyline pl;
        for (int k : chain) {
            const ON_2dPoint uv = where[k];
            pl.Append(f.PointAt(uv.x, uv.y));
        }
        if (pl.Count() >= 2 && pl.Length() > ON_ZERO_TOLERANCE) out.push_back(std::make_unique<ON_PolylineCurve>(pl));
    }
    return out;
}

// The pieces of the iso curve of `f` (along u at v = c when dir 0, along v at u = c when dir 1) inside its trims.
void clippedIso(const ON_BrepFace& f, int dir, double c, const std::vector<std::vector<ON_2dPoint>>& loops,
                std::vector<std::unique_ptr<ON_Curve>>& out)
{
    std::unique_ptr<ON_Curve> iso(f.IsoCurve(dir, c));
    if (!iso) return;
    std::vector<double> xs;
    for (const auto& poly : loops)
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
            const ON_2dPoint& p = poly[i];
            const ON_2dPoint& q = poly[j];
            const double pa = dir == 0 ? p.y : p.x, qa = dir == 0 ? q.y : q.x;
            if ((pa > c) != (qa > c)) {
                const double t = (c - pa) / (qa - pa);
                xs.push_back(dir == 0 ? p.x + t * (q.x - p.x) : p.y + t * (q.y - p.y));
            }
        }
    std::sort(xs.begin(), xs.end());
    const ON_Interval dom = iso->Domain();
    for (size_t i = 0; i + 1 < xs.size(); i += 2) {
        ON_Interval piece(std::max(xs[i], dom.Min()), std::min(xs[i + 1], dom.Max()));
        if (piece.Length() <= 1e-9 * std::max(1.0, dom.Length())) continue;
        std::unique_ptr<ON_Curve> part(iso->DuplicateCurve());
        if (part && part->Trim(piece)) out.push_back(std::move(part));
    }
}

ON_Color shadeColour(double t)
{
    float rgb[3];
    curvatureColour(std::clamp(t, 0.0, 1.0), rgb);
    return ON_Color(int(std::lround(rgb[0] * 255)), int(std::lround(rgb[1] * 255)), int(std::lround(rgb[2] * 255)));
}

std::string hexOf(const ON_Color& c)
{
    char s[8];
    std::snprintf(s, sizeof s, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return s;
}

std::vector<NodeKind> analysisKinds()
{
    std::vector<NodeKind> ks;
    ks.push_back(described(momentsKind("sf.area_moments", "Area Moments", false),
                           QT_TRANSLATE_NOOP("DNURBS", "Area, centroid and the second moments of a surface, polysurface, mesh or closed planar curve")));
    ks.push_back(described(momentsKind("sf.volume_moments", "Volume Moments", true),
                           QT_TRANSLATE_NOOP("DNURBS", "Volume, centroid and the second moments of a closed polysurface or mesh")));
    {
        NodeKind k = kind("sf.curvature", "Surface Curvature", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("U", Type::Number, num(0.5)), in("V", Type::Number, num(0.5))};
        k.outputs = {out("Frame", Type::Plane), out("Gaussian", Type::Number), out("Mean", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            SurfaceBend b;
            ON_Plane frame;
            if (!bendAt(a, b, frame, error)) return false;
            a.out[0].push_back(Value::plane(frame));
            a.out[1].push_back(Value::number(b.gauss));
            a.out[2].push_back(Value::number(b.mean));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Gaussian and mean curvature of a surface at U, V (0 to 1)")));
    }
    {
        NodeKind k = kind("sf.principal", "Principal Curvature", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("U", Type::Number, num(0.5)), in("V", Type::Number, num(0.5))};
        k.outputs = {out("Frame", Type::Plane), out("Maximum", Type::Number), out("Minimum", Type::Number),
                     out("Max Direction", Type::Vector), out("Min Direction", Type::Vector)};
        k.run = [](RunArgs& a, std::string& error) {
            SurfaceBend b;
            ON_Plane frame;
            if (!bendAt(a, b, frame, error)) return false;
            // Signed against the face's normal; the larger one first.
            a.out[0].push_back(Value::plane(frame));
            a.out[1].push_back(Value::number(b.kMost));
            a.out[2].push_back(Value::number(b.kLeast));
            a.out[3].push_back(Value::vector(b.most));
            a.out[4].push_back(Value::vector(b.least));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The two principal curvatures of a surface at U, V and their directions")));
    }
    {
        NodeKind k = kind("sf.osculating", "Osculating Circles", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("U", Type::Number, num(0.5)), in("V", Type::Number, num(0.5))};
        k.outputs = {out("Point", Type::Point), out("First Circle", Type::Geometry), out("Second Circle", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            SurfaceBend b;
            ON_Plane frame;
            if (!bendAt(a, b, frame, error, false)) return false;
            a.out[0].push_back(Value::point(b.point));
            auto circle = [&](size_t o, bool flat, const ON_3dPoint& centre, const ON_3dVector& dir) {
                if (flat) {
                    a.warnings.push_back(tr("The surface is flat one way there: no circle that way."));
                    return;
                }
                // In the plane of the normal and the direction, through the point.
                ON_Plane p(centre, dir, b.normal);
                const double r = centre.DistanceTo(b.point);
                if (r > ON_ZERO_TOLERANCE) a.out[o].push_back(geometry(std::make_unique<ON_ArcCurve>(ON_Circle(p, r))));
            };
            circle(1, b.flatMost, b.centerMost, b.most);
            circle(2, b.flatLeast, b.centerLeast, b.least);
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The circles that bend as a surface does at U, V along its two principal directions")));
    }
    {
        NodeKind k = kind("sf.inflection", "Surface Inflection", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("Resolution", Type::Integer, integer(40))};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceIn(a, 0, keep, error);
            if (!f) return false;
            const long long res = integerOf(a.in[1]);
            if (res < 4 || res > 400) {
                error = tr("Resolution must be 4 to 400.");
                return false;
            }
            for (auto& c : inflectionCurves(*f, int(res))) a.out[0].push_back(geometry(std::move(c)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The lines on a surface where it turns from dome-like to saddle-like (Gaussian curvature zero)")));
    }
    {
        NodeKind k = kind("sf.control_points", "Surface Control Points", "Surface");
        k.inputs = {in("Surface", Type::Geometry)};
        k.outputs = {out("Points", Type::Point), out("Weights", Type::Number), out("Greville", Type::Point),
                     out("U Count", Type::Integer), out("V Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceIn(a, 0, keep, error);
            if (!f) return false;
            ON_NurbsSurface n;
            if (!f->GetNurbForm(n)) {
                error = tr("The surface has no NURBS form.");
                return false;
            }
            // u-major: all points of the first u column (v running), then the next.
            for (int i = 0; i < n.CVCount(0); ++i)
                for (int j = 0; j < n.CVCount(1); ++j) {
                    ON_3dPoint p;
                    n.GetCV(i, j, p);
                    a.out[0].push_back(Value::point(p));
                    a.out[1].push_back(Value::number(n.Weight(i, j)));
                    a.out[2].push_back(Value::point(n.PointAt(n.GrevilleAbcissa(0, i), n.GrevilleAbcissa(1, j))));
                }
            a.out[3].push_back(Value::integer(n.CVCount(0)));
            a.out[4].push_back(Value::integer(n.CVCount(1)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The control points of a surface with their weights, and the surface points under them")));
    }
    {
        NodeKind k = kind("sf.is_planar", "Is Planar", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("Interior", Type::Boolean, boolean(true))};
        k.outputs = {out("Planar", Type::Boolean), out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Surface takes a surface."));
            if (!b) return false;
            // Interior: each face on its own; otherwise every face of a polysurface in one plane.
            const double tol = tolerance(a.ctx);
            ON_Plane plane;
            bool flat = b->m_F[0].IsPlanar(&plane, tol);
            if (!yes(a.in[1]))
                for (int i = 1; i < b->m_F.Count() && flat; ++i) {
                    ON_Plane p;
                    flat = b->m_F[i].IsPlanar(&p, tol);
                    for (int vi = 0; vi < b->m_V.Count() && flat; ++vi) flat = std::abs(plane.DistanceTo(b->m_V[vi].point)) <= tol;
                }
            if (flat && b->m_F[0].m_bRev) plane.Flip();
            a.out[0].push_back(Value::boolean(flat));
            if (flat) a.out[1].push_back(Value::plane(plane));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Whether a surface is flat, and its plane")));
    }
    {
        NodeKind k = kind("sf.dimensions", "Surface Dimensions", "Surface");
        k.inputs = {in("Surface", Type::Geometry)};
        k.outputs = {out("U Length", Type::Number), out("V Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceIn(a, 0, keep, error);
            if (!f) return false;
            double lu = 0, lv = 0;
            averageIsoLengths(*f, lu, lv);
            a.out[0].push_back(Value::number(lu));
            a.out[1].push_back(Value::number(lv));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface's size along U and along V (the average length of its iso curves)")));
    }
    {
        NodeKind k = kind("sf.point_in_brep", "Point in Solid", "Surface");
        k.inputs = {whole("Solids", Type::Geometry), in("Point", Type::Point, point(0, 0, 0)), in("Strict", Type::Boolean, boolean(false))};
        k.outputs = {out("Inside", Type::Boolean), out("Index", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::shared_ptr<const ON_Brep>> keep;
            const auto solids = brepsIn(a.in[0], keep);
            if (solids.empty()) {
                error = tr("Solids takes closed polysurfaces.");
                return false;
            }
            const ON_3dPoint p = pointOf(a.in[1]);
            const double tol = tolerance(a.ctx);
            int found = -1;
            for (size_t i = 0; i < solids.size() && found < 0; ++i) {
                if (!solids[i]->IsSolid()) {
                    if (a.item == 0) a.warnings.push_back(tr("An open polysurface has no inside: it is skipped."));
                    continue;
                }
                ON_3dPoint q;
                const bool onSkin = closestPointOn(*solids[i], p, q) && q.DistanceTo(p) <= tol;
                // Strict: a point on the skin is not inside.
                if (onSkin ? !yes(a.in[2]) : insideSolid(*solids[i], p)) found = int(i);
            }
            a.out[0].push_back(Value::boolean(found >= 0));
            a.out[1].push_back(Value::integer(found));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Whether a point is inside any of some closed polysurfaces, and which")));
    }
    {
        NodeKind k = kind("sf.point_in_trim", "Point in Trim", "Surface");
        k.inputs = {in("Surface", Type::Geometry), in("U", Type::Number, num(0.5)), in("V", Type::Number, num(0.5))};
        k.outputs = {out("Inside", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceIn(a, 0, keep, error);
            if (!f) return false;
            double u, v;
            ownUV(*f, number(a.in[1]), number(a.in[2]), u, v);
            a.out[0].push_back(Value::boolean(insideTrims(trimPolygons(*f), ON_2dPoint(u, v))));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Whether U, V (0 to 1 over the whole surface) lies in the trimmed part of a face")));
    }
    {
        NodeKind k = kind("sf.shape_in_brep", "Shape in Solid", "Surface");
        k.inputs = {in("Solid", Type::Geometry), in("Shape", Type::Any)};
        k.outputs = {out("Relation", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Solid takes a closed polysurface."));
            if (!b) return false;
            if (!b->IsSolid()) {
                error = tr("Solid takes a closed polysurface.");
                return false;
            }
            const double tol = tolerance(a.ctx);
            // 0 inside, 1 crossing the skin, 2 outside.
            ON_3dPoint probe;
            if (const ON_3dPoint* p = a.in[1][0].asPoint()) probe = *p;
            else if (const ON_Geometry* g = geometryOf(a.in[1])) {
                if (const auto* po = ON_Point::Cast(g)) probe = po->point;
                else {
                    const ObjectHits h = intersectObjects(*b, *g, tol);
                    if (!h.curves.empty() || !h.points.empty()) {
                        a.out[0].push_back(Value::integer(1));
                        return true;
                    }
                    if (const auto* c = ON_Curve::Cast(g)) probe = c->PointAt(c->Domain().Mid());
                    else if (const auto* m = ON_Mesh::Cast(g); m && m->VertexCount()) probe = m->Vertex(0);
                    else {
                        std::shared_ptr<const ON_Brep> k2;
                        const ON_Brep* s = brepOf(a.in[1], k2);
                        if (!s || !s->m_V.Count()) {
                            error = tr("Shape takes a point, curve, surface, polysurface or mesh.");
                            return false;
                        }
                        probe = s->m_V[0].point;
                    }
                }
            } else {
                error = tr("Shape takes a point, curve, surface, polysurface or mesh.");
                return false;
            }
            ON_3dPoint q;
            if (closestPointOn(*b, probe, q) && q.DistanceTo(probe) <= tol) a.out[0].push_back(Value::integer(1));
            else a.out[0].push_back(Value::integer(insideSolid(*b, probe) ? 0 : 2));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Where a shape lies against a solid: 0 inside, 1 crossing its skin, 2 outside")));
    }
    {
        NodeKind k = kind("sf.edges", "Polysurface Edges", "Surface");
        k.inputs = {in("Polysurface", Type::Geometry)};
        k.outputs = {out("Naked", Type::Geometry), out("Interior", Type::Geometry), out("Non-Manifold", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Polysurface takes a surface or polysurface."));
            if (!b) return false;
            for (int i = 0; i < b->m_E.Count(); ++i) {
                const int n = b->m_E[i].m_ti.Count();
                if (ON_Curve* c = b->m_E[i].DuplicateCurve()) a.out[size_t(n <= 1 ? 0 : n == 2 ? 1 : 2)].push_back(geometry(c));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A polysurface's edges sorted by how many faces meet there: one, two, more")));
    }
    {
        NodeKind k = kind("sf.wireframe", "Wireframe", "Surface");
        k.inputs = {in("Polysurface", Type::Geometry), in("Density", Type::Integer, integer(3))};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Polysurface takes a surface or polysurface."));
            if (!b) return false;
            const long long n = integerOf(a.in[1]);
            if (n < 0 || n > 200) {
                error = tr("Density must be 0 to 200.");
                return false;
            }
            for (int i = 0; i < b->m_E.Count(); ++i)
                if (ON_Curve* c = b->m_E[i].DuplicateCurve()) a.out[0].push_back(geometry(c));
            // Density iso curves each way across every face, cut to its trims.
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                const ON_BrepFace& f = b->m_F[fi];
                const auto loops = trimPolygons(f);
                std::vector<std::unique_ptr<ON_Curve>> isos;
                for (long long i = 1; i <= n; ++i) {
                    const double t = double(i) / double(n + 1);
                    clippedIso(f, 0, f.Domain(1).ParameterAt(t), loops, isos);
                    clippedIso(f, 1, f.Domain(0).ParameterAt(t), loops, isos);
                }
                for (auto& c : isos) a.out[0].push_back(geometry(std::move(c)));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A polysurface's edges with Density iso curves each way across every face, cut to its trims")));
    }
    {
        // A tree out: one branch per face (or edge) of each polysurface.
        NodeKind k = kind("sf.topology", "Polysurface Topology", "Surface");
        k.inputs = {in("Polysurface", Type::Geometry)};
        k.outputs = {out("Face Faces", Type::Integer), out("Face Edges", Type::Integer), out("Edge Faces", Type::Integer)};
        k.wholeTree = true;
        k.run = [](RunArgs& a, std::string& error) {
            const Tree& t = (*a.inTrees)[0];
            for (const Branch& br : t.branches)
                for (size_t item = 0; item < br.items.size(); ++item) {
                    std::shared_ptr<const ON_Brep> keep;
                    const ON_Brep* b = brepOf(Data{br.items[item]}, keep);
                    if (!b) {
                        error = tr("Polysurface takes a surface or polysurface.");
                        return false;
                    }
                    auto path = [&](int i) {
                        Path p = br.path;
                        if (br.items.size() > 1) p.push_back(int(item));
                        p.push_back(i);
                        return p;
                    };
                    for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                        std::vector<int> faces, edges;
                        const ON_BrepFace& f = b->m_F[fi];
                        for (int li = 0; li < f.m_li.Count(); ++li) {
                            const ON_BrepLoop& L = b->m_L[f.m_li[li]];
                            for (int ti = 0; ti < L.m_ti.Count(); ++ti) {
                                const int ei = b->m_T[L.m_ti[ti]].m_ei;
                                if (ei < 0) continue;
                                if (std::find(edges.begin(), edges.end(), ei) == edges.end()) edges.push_back(ei);
                                for (int q = 0; q < b->m_E[ei].m_ti.Count(); ++q) {
                                    const int tj = b->m_E[ei].m_ti[q];
                                    const int other = b->m_T[tj].FaceIndexOf();
                                    if (other != fi && other >= 0 && std::find(faces.begin(), faces.end(), other) == faces.end()) faces.push_back(other);
                                }
                            }
                        }
                        (*a.outTrees)[0].at(path(fi)) = indexData(faces);
                        (*a.outTrees)[1].at(path(fi)) = indexData(edges);
                    }
                    for (int ei = 0; ei < b->m_E.Count(); ++ei) {
                        std::vector<int> faces;
                        for (int q = 0; q < b->m_E[ei].m_ti.Count(); ++q) {
                                    const int tj = b->m_E[ei].m_ti[q];
                            const int fi = b->m_T[tj].FaceIndexOf();
                            if (fi >= 0 && std::find(faces.begin(), faces.end(), fi) == faces.end()) faces.push_back(fi);
                        }
                        (*a.outTrees)[2].at(path(ei)) = indexData(faces);
                    }
                }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Which faces touch each face, the edges round each face and the faces along each edge, one branch each")));
    }
    {
        NodeKind k = kind("sf.box_deconstruct", "Deconstruct Box", "Surface");
        k.inputs = {in("Box", Type::Geometry)};
        k.outputs = {out("Plane", Type::Plane), out("X", Type::Number), out("Y", Type::Number), out("Z", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            BoxShape b;
            bool exact = false;
            const ON_Geometry* g = geometryOf(a.in[0]);
            if (!g || !boxOf(*g, b, exact)) {
                error = tr("Box takes a box or other geometry.");
                return false;
            }
            if (!exact && a.item == 0) a.warnings.push_back(tr("Not a box: its world-aligned bounding box is used."));
            // The plane at the box's centre, its axes along the box's sides.
            ON_Plane p = b.plane;
            p.origin = b.at(0.5, 0.5, 0.5);
            p.UpdateEquation();
            a.out[0].push_back(Value::plane(p));
            a.out[1].push_back(Value::number(b.x));
            a.out[2].push_back(Value::number(b.y));
            a.out[3].push_back(Value::number(b.z));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A box's centre plane and its three sizes (whole edge lengths, not halves)")));
    }
    {
        NodeKind k = kind("sf.box_corners", "Box Corners", "Surface");
        k.inputs = {in("Box", Type::Geometry)};
        k.outputs = {out("Corners", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            BoxShape b;
            bool exact = false;
            const ON_Geometry* g = geometryOf(a.in[0]);
            if (!g || !boxOf(*g, b, exact)) {
                error = tr("Box takes a box or other geometry.");
                return false;
            }
            if (!exact && a.item == 0) a.warnings.push_back(tr("Not a box: its world-aligned bounding box is used."));
            for (const ON_3dPoint& p : b.corners()) a.out[0].push_back(Value::point(p));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A box's eight corners: the bottom four round, then the top four")));
    }
    {
        NodeKind k = kind("sf.box_props", "Box Properties", "Surface");
        k.inputs = {in("Box", Type::Geometry)};
        k.outputs = {out("Center", Type::Point), out("Diagonal", Type::Vector), out("Area", Type::Number), out("Volume", Type::Number),
                     out("Degeneracy", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            BoxShape b;
            bool exact = false;
            const ON_Geometry* g = geometryOf(a.in[0]);
            if (!g || !boxOf(*g, b, exact)) {
                error = tr("Box takes a box or other geometry.");
                return false;
            }
            if (!exact && a.item == 0) a.warnings.push_back(tr("Not a box: its world-aligned bounding box is used."));
            const double tol = tolerance(a.ctx);
            a.out[0].push_back(Value::point(b.at(0.5, 0.5, 0.5)));
            a.out[1].push_back(Value::vector(b.at(1, 1, 1) - b.at(0, 0, 0)));
            a.out[2].push_back(Value::number(2 * (b.x * b.y + b.y * b.z + b.z * b.x)));
            a.out[3].push_back(Value::number(b.x * b.y * b.z));
            // How many sizes are (near) zero: 0 a box, 1 flat, 2 a line, 3 a point.
            a.out[4].push_back(Value::integer((b.x <= tol) + (b.y <= tol) + (b.z <= tol)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A box's centre, diagonal, area, volume and how many of its sizes are zero")));
    }
    {
        NodeKind k = kind("sf.box_eval", "Evaluate Box", "Surface");
        k.inputs = {in("Box", Type::Geometry), in("U", Type::Number, num(0.5)), in("V", Type::Number, num(0.5)), in("W", Type::Number, num(0.5))};
        k.outputs = {out("Plane", Type::Plane), out("Point", Type::Point), out("Inside", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            BoxShape b;
            bool exact = false;
            const ON_Geometry* g = geometryOf(a.in[0]);
            if (!g || !boxOf(*g, b, exact)) {
                error = tr("Box takes a box or other geometry.");
                return false;
            }
            const double u = number(a.in[1]), v = number(a.in[2]), w = number(a.in[3]);
            ON_Plane p = b.plane;
            p.origin = b.at(u, v, w);
            p.UpdateEquation();
            a.out[0].push_back(Value::plane(p));
            a.out[1].push_back(Value::point(p.origin));
            a.out[2].push_back(Value::boolean(u >= 0 && u <= 1 && v >= 0 && v <= 1 && w >= 0 && w <= 1));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The point and plane at U, V, W (0 to 1 along each side) of a box")));
    }
    {
        NodeKind k = kind("sf.curvature_colours", "Curvature Colours", "Surface");
        k.inputs = {whole("Points", Type::Point), whole("Values", Type::Number), maybe(in("Min", Type::Number)), maybe(in("Max", Type::Number))};
        k.outputs = {out("Points", Type::Geometry), out("Colours", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<ON_3dPoint> pts = pointsIn(a.in[0]);
            std::vector<double> vals;
            for (const Value& v : a.in[1])
                if (const double* d = v.asNumber()) vals.push_back(*d);
            if (pts.empty() || vals.empty()) {
                error = tr("Points and Values must both have items.");
                return false;
            }
            // The range: Min and Max when given, else the values' own.
            double lo = *std::min_element(vals.begin(), vals.end()), hi = *std::max_element(vals.begin(), vals.end());
            if (!a.in[2].empty()) lo = number(a.in[2]);
            if (!a.in[3].empty()) hi = number(a.in[3]);
            for (size_t i = 0; i < pts.size(); ++i) {
                const double v = vals[std::min(i, vals.size() - 1)];
                const double t = hi - lo > 1e-300 ? (v - lo) / (hi - lo) : 0.5;
                const ON_Color c = shadeColour(t);
                auto p = std::make_unique<ON_Point>(pts[i]);
                psl::setDisplayColour(*p, c);
                a.out[0].push_back(geometry(std::move(p)));
                a.out[1].push_back(Value::text(hexOf(c)));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Points coloured blue to green to red by their values (curvature colours), drawn in those colours")));
    }
    return ks;
}

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Area Moments"), QT_TRANSLATE_NOOP("DNURBS", "Volume Moments"), QT_TRANSLATE_NOOP("DNURBS", "Surface Curvature"),
    QT_TRANSLATE_NOOP("DNURBS", "Principal Curvature"), QT_TRANSLATE_NOOP("DNURBS", "Osculating Circles"),
    QT_TRANSLATE_NOOP("DNURBS", "Surface Inflection"), QT_TRANSLATE_NOOP("DNURBS", "Surface Control Points"),
    QT_TRANSLATE_NOOP("DNURBS", "Is Planar"), QT_TRANSLATE_NOOP("DNURBS", "Surface Dimensions"), QT_TRANSLATE_NOOP("DNURBS", "Point in Solid"),
    QT_TRANSLATE_NOOP("DNURBS", "Point in Trim"), QT_TRANSLATE_NOOP("DNURBS", "Shape in Solid"), QT_TRANSLATE_NOOP("DNURBS", "Polysurface Edges"),
    QT_TRANSLATE_NOOP("DNURBS", "Wireframe"), QT_TRANSLATE_NOOP("DNURBS", "Polysurface Topology"), QT_TRANSLATE_NOOP("DNURBS", "Deconstruct Box"),
    QT_TRANSLATE_NOOP("DNURBS", "Box Corners"), QT_TRANSLATE_NOOP("DNURBS", "Box Properties"), QT_TRANSLATE_NOOP("DNURBS", "Evaluate Box"),
    QT_TRANSLATE_NOOP("DNURBS", "Curvature Colours"),
    // Ports.
    QT_TRANSLATE_NOOP("DNURBS", "Geometry"), QT_TRANSLATE_NOOP("DNURBS", "Area"), QT_TRANSLATE_NOOP("DNURBS", "Volume"),
    QT_TRANSLATE_NOOP("DNURBS", "Centroid"), QT_TRANSLATE_NOOP("DNURBS", "Inertia"), QT_TRANSLATE_NOOP("DNURBS", "Secondary"),
    QT_TRANSLATE_NOOP("DNURBS", "Centroid Inertia"), QT_TRANSLATE_NOOP("DNURBS", "Gyration"), QT_TRANSLATE_NOOP("DNURBS", "Principal"),
    QT_TRANSLATE_NOOP("DNURBS", "Error"), QT_TRANSLATE_NOOP("DNURBS", "Surface"), QT_TRANSLATE_NOOP("DNURBS", "U"), QT_TRANSLATE_NOOP("DNURBS", "V"),
    QT_TRANSLATE_NOOP("DNURBS", "W"), QT_TRANSLATE_NOOP("DNURBS", "Frame"), QT_TRANSLATE_NOOP("DNURBS", "Gaussian"), QT_TRANSLATE_NOOP("DNURBS", "Mean"),
    QT_TRANSLATE_NOOP("DNURBS", "Maximum"), QT_TRANSLATE_NOOP("DNURBS", "Minimum"), QT_TRANSLATE_NOOP("DNURBS", "Max Direction"),
    QT_TRANSLATE_NOOP("DNURBS", "Min Direction"), QT_TRANSLATE_NOOP("DNURBS", "Point"), QT_TRANSLATE_NOOP("DNURBS", "First Circle"),
    QT_TRANSLATE_NOOP("DNURBS", "Second Circle"), QT_TRANSLATE_NOOP("DNURBS", "Resolution"), QT_TRANSLATE_NOOP("DNURBS", "Curves"),
    QT_TRANSLATE_NOOP("DNURBS", "Points"), QT_TRANSLATE_NOOP("DNURBS", "Weights"), QT_TRANSLATE_NOOP("DNURBS", "Greville"),
    QT_TRANSLATE_NOOP("DNURBS", "U Count"), QT_TRANSLATE_NOOP("DNURBS", "V Count"), QT_TRANSLATE_NOOP("DNURBS", "Interior"),
    QT_TRANSLATE_NOOP("DNURBS", "Planar"), QT_TRANSLATE_NOOP("DNURBS", "Plane"), QT_TRANSLATE_NOOP("DNURBS", "U Length"),
    QT_TRANSLATE_NOOP("DNURBS", "V Length"), QT_TRANSLATE_NOOP("DNURBS", "Solids"), QT_TRANSLATE_NOOP("DNURBS", "Strict"),
    QT_TRANSLATE_NOOP("DNURBS", "Inside"), QT_TRANSLATE_NOOP("DNURBS", "Index"), QT_TRANSLATE_NOOP("DNURBS", "Solid"),
    QT_TRANSLATE_NOOP("DNURBS", "Shape"), QT_TRANSLATE_NOOP("DNURBS", "Relation"), QT_TRANSLATE_NOOP("DNURBS", "Polysurface"),
    QT_TRANSLATE_NOOP("DNURBS", "Naked"), QT_TRANSLATE_NOOP("DNURBS", "Non-Manifold"), QT_TRANSLATE_NOOP("DNURBS", "Density"),
    QT_TRANSLATE_NOOP("DNURBS", "Face Faces"), QT_TRANSLATE_NOOP("DNURBS", "Face Edges"), QT_TRANSLATE_NOOP("DNURBS", "Edge Faces"),
    QT_TRANSLATE_NOOP("DNURBS", "Box"), QT_TRANSLATE_NOOP("DNURBS", "X"), QT_TRANSLATE_NOOP("DNURBS", "Y"), QT_TRANSLATE_NOOP("DNURBS", "Z"),
    QT_TRANSLATE_NOOP("DNURBS", "Corners"), QT_TRANSLATE_NOOP("DNURBS", "Center"), QT_TRANSLATE_NOOP("DNURBS", "Diagonal"),
    QT_TRANSLATE_NOOP("DNURBS", "Degeneracy"), QT_TRANSLATE_NOOP("DNURBS", "Values"), QT_TRANSLATE_NOOP("DNURBS", "Min"),
    QT_TRANSLATE_NOOP("DNURBS", "Max"), QT_TRANSLATE_NOOP("DNURBS", "Colours"),
};

}  // namespace


// Made when the list of kinds is first used (NodeKinds.h, addKindSource).
[[maybe_unused]] const bool srfAnalysisAdded = addKindSource([] { return analysisKinds(); });

}  // namespace dn::nodes::kindlib::srfx
