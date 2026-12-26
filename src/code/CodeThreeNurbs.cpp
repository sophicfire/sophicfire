// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-JS2 (docs/commands/three_js_scripts_2.md): three.js geometry made as NURBS from its own parameters. The
// specs come from code/CodeThreeLib.cpp (JavaScript) in three.js's local coordinates; curves arrive as NURBS numbers
// (degree, control points with weights, knots as openNURBS counts them) or as polycurves of them. Every shape is made
// where three.js puts it (BoxGeometry centred, SphereGeometry and CylinderGeometry round +Y, TorusGeometry round +Z,
// CircleGeometry / RingGeometry / PlaneGeometry / ShapeGeometry in the XY plane, ExtrudeGeometry from z 0 to depth),
// then turned by the whole transform at once.
#include "code/CodeThreeNurbs.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>

#include "core/ControlPoints.h"  // bakeToNurbs: a non-uniform scale
#include "core/FilletEdge.h"
#include "core/MergeFaces.h"
#include "core/MeshReduce.h"  // meshToNurb
#include "core/Offset.h"
#include "core/PatchDrape.h"  // surfaceThroughGrid
#include "core/PointDeviation.h"
#include "core/SubD.h"
#include "core/Pipe.h"
#include "core/SurfaceTools.h"
#include "core/Sweep.h"
#include "core/ThroughPoints.h"

namespace dn::code {

namespace {

constexpr double kTwoPi = 2 * ON_PI;

double num(const QJsonObject& o, const char* key, double fallback = 0)
{
    const QJsonValue v = o.value(QLatin1String(key));
    return v.isDouble() ? v.toDouble() : fallback;
}

// A curve spec: {k: 'nurbs', d, cv: [x, y, z, w, ...], kn: [...], trim: [t0, t1]}, {k: 'poly', s: [spec ...], close},
// or {k: 'fit', p: [x, y, z, ...], closed} (a curve three.js gives only as points: through them, not exact).
std::unique_ptr<ON_Curve> curveOf(const QJsonValue& v, bool& exact, QString& why)
{
    const QJsonObject o = v.toObject();
    const QString k = o.value(QStringLiteral("k")).toString();
    if (k == u"nurbs") {
        const int d = o.value(QStringLiteral("d")).toInt();
        const QJsonArray cv = o.value(QStringLiteral("cv")).toArray(), kn = o.value(QStringLiteral("kn")).toArray();
        const int n = int(cv.size() / 4);
        if (d < 1 || d > 11 || n < d + 1 || kn.size() != n + d - 1) {
            why = QStringLiteral("a NURBS curve of degree %1 with %2 control points and %3 knots (it needs points + degree - 1)").arg(d).arg(n).arg(kn.size());
            return nullptr;
        }
        bool rational = false;
        for (int i = 0; i < n; ++i)
            if (cv[4 * i + 3].toDouble(1) != 1.0) rational = true;
        auto c = std::make_unique<ON_NurbsCurve>(3, rational, d + 1, n);
        for (int i = 0; i < n; ++i) {
            const double x = cv[4 * i].toDouble(), y = cv[4 * i + 1].toDouble(), z = cv[4 * i + 2].toDouble(), w = cv[4 * i + 3].toDouble(1);
            if (!(w > 0) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
                why = QStringLiteral("a control point that is not a number, or a weight not above 0");
                return nullptr;
            }
            if (rational) c->SetCV(i, ON_4dPoint(x * w, y * w, z * w, w));
            else c->SetCV(i, ON_3dPoint(x, y, z));
        }
        for (int i = 0; i < kn.size(); ++i) {
            c->m_knot[i] = kn[i].toDouble();
            if (i && c->m_knot[i] < c->m_knot[i - 1]) {
                why = QStringLiteral("knots that go down");
                return nullptr;
            }
        }
        if (o.contains(QStringLiteral("trim"))) {
            const QJsonArray t = o.value(QStringLiteral("trim")).toArray();
            const ON_Interval dom(t.at(0).toDouble(), t.at(1).toDouble());
            if (dom.IsIncreasing() && dom != c->Domain() && !c->Trim(dom)) {
                why = QStringLiteral("the curve's startKnot / endKnot part could not be cut out");
                return nullptr;
            }
        }
        if (!c->IsValid()) {
            why = QStringLiteral("these numbers do not make a valid NURBS curve");
            return nullptr;
        }
        return c;
    }
    if (k == u"poly") {
        auto tiny = [](const ON_3dPoint& a, const ON_3dPoint& b) {
            return a.DistanceTo(b) <= 1e-10 * std::max(1.0, std::max(ON_3dVector(a).MaximumCoordinate(), ON_3dVector(b).MaximumCoordinate()));
        };
        std::vector<std::unique_ptr<ON_Curve>> segs;
        for (const auto& s : o.value(QStringLiteral("s")).toArray()) {
            auto c = curveOf(s, exact, why);
            if (!c) return nullptr;
            // A piece with no length (a moveTo twice, a line to where it is; absarc's line to an arc that starts a rounding
            // error away, 1e-16): left out, or an offset sees a corner there.
            const ON_BoundingBox bb = c->BoundingBox();
            if (tiny(c->PointAtStart(), c->PointAtEnd()) && tiny(bb.m_min, bb.m_max)) continue;
            segs.push_back(std::move(c));
        }
        if (segs.empty()) {
            why = QStringLiteral("a path with no curves in it");
            return nullptr;
        }
        auto pc = std::make_unique<ON_PolyCurve>();
        for (auto& s : segs) {
            if (pc->Count()) {
                const ON_3dPoint end = pc->PointAtEnd(), start = s->PointAtStart();
                // three.js joins the pieces of a path in order whatever is between them (a moveTo in the middle): a line.
                if (!tiny(end, start)) pc->Append(new ON_LineCurve(end, start));
                else if (end != start) s->SetStartPoint(end);
            }
            pc->Append(s.release());
        }
        if (o.value(QStringLiteral("close")).toBool() && !tiny(pc->PointAtStart(), pc->PointAtEnd()))
            pc->Append(new ON_LineCurve(pc->PointAtEnd(), pc->PointAtStart()));
        else if (o.value(QStringLiteral("close")).toBool() && pc->PointAtStart() != pc->PointAtEnd())
            pc->SetEndPoint(pc->PointAtStart());
        if (pc->Count() == 1) {
            std::unique_ptr<ON_Curve> one(pc->HarvestSegment(0));
            return one;
        }
        if (!pc->IsValid()) {
            why = QStringLiteral("the path's pieces do not join into a valid curve");
            return nullptr;
        }
        return pc;
    }
    if (k == u"fit") {
        std::vector<ON_3dPoint> pts;
        const QJsonArray p = o.value(QStringLiteral("p")).toArray();
        for (int i = 0; i + 2 < p.size(); i += 3) {
            const ON_3dPoint q(p[i].toDouble(), p[i + 1].toDouble(), p[i + 2].toDouble());
            if (pts.empty() || q.DistanceTo(pts.back()) > 0) pts.push_back(q);
        }
        const bool closed = o.value(QStringLiteral("closed")).toBool();
        if (closed && pts.size() > 1 && pts.front().DistanceTo(pts.back()) < 1e-12) pts.pop_back();
        auto c = curveFromPoints(pts, 3, true, closed);
        if (!c) {
            why = QStringLiteral("too few points to fit a curve through");
            return nullptr;
        }
        exact = false;
        return c;
    }
    why = QStringLiteral("no curve");
    return nullptr;
}

QString kindOf(const ON_Geometry& g)
{
    if (const auto* b = ON_Brep::Cast(&g)) return b->IsSolid() ? QStringLiteral("solid") : b->m_F.Count() > 1 ? QStringLiteral("polysurface") : QStringLiteral("surface");
    if (ON_Curve::Cast(&g)) return QStringLiteral("curve");
    return QStringLiteral("other");
}

// Whether a curve is made of lines and circular arcs only (a pipe or an offset round it is then exact).
bool linesAndArcs(const ON_Curve& c)
{
    if (const auto* pc = ON_PolyCurve::Cast(&c)) {
        for (int i = 0; i < pc->Count(); ++i)
            if (!linesAndArcs(*pc->SegmentCurve(i))) return false;
        return true;
    }
    if (ON_PolylineCurve::Cast(&c) || c.IsLinear(1e-12)) return true;
    if (const auto* n = ON_NurbsCurve::Cast(&c); n && n->m_order == 2) return true;  // a polyline as a degree-1 NURBS
    return c.IsArc(nullptr, nullptr, 1e-10 * std::max(1.0, c.BoundingBox().Diagonal().Length()));
}

// The area a closed planar curve in the XY plane encloses, signed (positive counter-clockwise), from points along it.
double signedArea(const ON_Curve& c)
{
    const int n = 400;
    const ON_Interval d = c.Domain();
    double a = 0;
    ON_3dPoint prev = c.PointAt(d.ParameterAt(0));
    for (int i = 1; i <= n; ++i) {
        const ON_3dPoint p = c.PointAt(d.ParameterAt(double(i) / n));
        a += prev.x * p.y - p.x * prev.y;
        prev = p;
    }
    return a / 2;
}

std::unique_ptr<ON_Brep> revolveOrSay(const ON_Curve& profile, const ON_Line& axis, double angle, double tol, ThreeNurbsMade& out)
{
    std::string w;
    auto b = revolveCurve(profile, axis, std::min(angle, kTwoPi), tol, w);
    if (!w.empty()) out.notes << QString::fromStdString(w);
    if (!b) out.why = QStringLiteral("the revolve failed") + (w.empty() ? QString() : QStringLiteral(": ") + QString::fromStdString(w));
    return b;
}

// Planar faces from closed loops in the XY plane (holes inside the outline).
std::vector<std::unique_ptr<ON_Brep>> planar(const std::vector<const ON_Curve*>& loops, double tol, ThreeNurbsMade& out)
{
    PlanarSurfaces p = planarSurfaces(loops, ON_3dVector::ZAxis, tol);
    if (p.open) out.notes << QStringLiteral("%1 open loop(s) left out").arg(p.open);
    if (p.selfCrossing) out.notes << QStringLiteral("%1 loop(s) crossing themselves").arg(p.selfCrossing);
    if (p.breps.empty()) out.why = QStringLiteral("no flat surface could be made from the outline");
    return std::move(p.breps);
}

// A shape's loops: [outer, hole, hole ...] as curves (closed).
bool shapeLoops(const QJsonObject& shape, std::vector<std::unique_ptr<ON_Curve>>& loops, bool& exact, QString& why)
{
    auto outer = curveOf(shape.value(QStringLiteral("outer")), exact, why);
    if (!outer) return false;
    loops.push_back(std::move(outer));
    for (const auto& h : shape.value(QStringLiteral("holes")).toArray()) {
        auto c = curveOf(h, exact, why);
        if (!c) return false;
        loops.push_back(std::move(c));
    }
    for (auto& l : loops)
        if (!l->IsClosed()) {
            why = QStringLiteral("a shape's outline or hole does not close");
            return false;
        }
    return true;
}

std::vector<const ON_Curve*> raw(const std::vector<std::unique_ptr<ON_Curve>>& v)
{
    std::vector<const ON_Curve*> out;
    for (const auto& c : v) out.push_back(c.get());
    return out;
}

void addBreps(std::vector<std::unique_ptr<ON_Brep>>& from, ThreeNurbsMade& out)
{
    for (auto& b : from)
        if (b) out.geometry.push_back(std::move(b));
}

// ExtrudeGeometry's bevel: the outline offset out by bevelSize + bevelOffset (holes into the hole), caps bevelThickness
// beyond z 0 and depth, the cap edges rounded (bevelSegments > 1) or cut flat (1). Exact when size = thickness (a
// round or a 45-degree cut) and the outline is lines and arcs.
// A curve with its arcs and other segments as NURBS segments of their own (each on its own parameters, joints kept): its
// extrusion's faces then have NURBS forms on the same parameters, so the solid stays exact under a scale along one axis.
std::unique_ptr<ON_Curve> nurbsSegments(const ON_Curve& c)
{
    // One NURBS piece between kinks (a polyline's sides, each its own face when extruded, as the fillet wants).
    auto pieces = [](const ON_Curve& seg) {
        auto out = std::make_unique<ON_PolyCurve>();
        ON_NurbsCurve n;
        if (!seg.GetNurbForm(n)) {
            out->Append(seg.DuplicateCurve());
            return out;
        }
        const ON_Interval dom = n.Domain();
        std::vector<double> at{dom.Min()};
        double t0 = dom.Min(), t = 0;
        while (n.GetNextDiscontinuity(ON::continuity::G1_locus_continuous, t0, dom.Max(), &t) && t > t0 && t < dom.Max()) {
            at.push_back(t);
            t0 = t;
        }
        at.push_back(dom.Max());
        for (size_t i = 0; i + 1 < at.size(); ++i) {
            auto* piece = new ON_NurbsCurve(n);
            if (!piece->Trim(ON_Interval(at[i], at[i + 1]))) {
                delete piece;
                continue;
            }
            out->Append(piece);
        }
        return out;
    };
    auto one = [&](const ON_Curve& seg) -> ON_Curve* {
        auto p = pieces(seg);
        if (p->Count() == 1) return p->HarvestSegment(0);
        return p.release();
    };
    if (const auto* pc = ON_PolyCurve::Cast(&c)) {
        auto out = std::make_unique<ON_PolyCurve>();
        for (int i = 0; i < pc->Count(); ++i)
            if (const ON_Curve* seg = pc->SegmentCurve(i)) {
                std::unique_ptr<ON_Curve> inner = nurbsSegments(*seg);
                if (const auto* ip = ON_PolyCurve::Cast(inner.get())) {
                    for (int j = 0; j < ip->Count(); ++j) out->Append(ip->SegmentCurve(j)->DuplicateCurve());
                } else {
                    out->Append(inner.release());
                }
            }
        return out;
    }
    return std::unique_ptr<ON_Curve>(one(c));
}

// The sharpest corner of a closed outline: the smallest angle between its sides at a corner, in degrees (180: none).
double sharpestCorner(const ON_Curve& c)
{
    std::unique_ptr<ON_Curve> pieces = nurbsSegments(c);
    std::vector<const ON_Curve*> list;
    if (const auto* pc = ON_PolyCurve::Cast(pieces.get())) {
        for (int i = 0; i < pc->Count(); ++i) list.push_back(pc->SegmentCurve(i));
    } else {
        list.push_back(pieces.get());
    }
    double worst = 180;
    for (size_t i = 0; i < list.size(); ++i) {
        if (!c.IsClosed() && i + 1 == list.size()) break;
        const ON_Curve* a = list[i];
        const ON_Curve* b = list[(i + 1) % list.size()];
        ON_3dVector ta = a->TangentAt(a->Domain().Max()), tb = b->TangentAt(b->Domain().Min());
        if (!ta.Unitize() || !tb.Unitize()) continue;
        // The angle inside the corner: 180 for a straight run, 90 for a square corner.
        const double inside = 180 - std::acos(std::clamp(ta * tb, -1.0, 1.0)) * 180 / ON_PI;
        worst = std::min(worst, inside);
    }
    return worst;
}

// The core of a bevelled extrusion: the outline grown by d (holes shrunk), from z0 up by height.
std::unique_ptr<ON_Brep> grownBlock(const std::vector<std::unique_ptr<ON_Curve>>& loops, double d, double z0, double height, bool asNurbs,
                                    double tol, ThreeNurbsMade& out)
{
    std::vector<std::unique_ptr<ON_Curve>> grown;
    for (size_t i = 0; i < loops.size(); ++i) {
        std::unique_ptr<ON_Curve> c(loops[i]->DuplicateCurve());
        if (std::abs(d) > 0) {
            if (!linesAndArcs(*c)) out.notes << QStringLiteral("bevel: the outline's curves grown by %1 within the model's tolerance").arg(d);
            const double a0 = std::abs(signedArea(*c));
            std::unique_ptr<ON_Curve> best;
            double bestArea = 0;
            for (double sign : {1.0, -1.0}) {
                OffsetResult r = offsetCurve(*c, ON_xy_plane, sign * d, OffsetCorner::Sharp, tol);
                if (r.curves.size() != 1 || !r.curves[0]->IsClosed()) continue;
                const double a = std::abs(signedArea(*r.curves[0]));
                // The outline grows (the material grows outward), a hole shrinks.
                const bool want = i == 0 ? (d > 0 ? a > a0 : a < a0) : (d > 0 ? a < a0 : a > a0);
                if (want && (!best || (i == 0 ? a > bestArea : a < bestArea))) best = std::move(r.curves[0]), bestArea = a;
            }
            if (!best) {
                out.why = QStringLiteral("the bevel's offset of the outline (%1) could not be made").arg(d);
                return nullptr;
            }
            c = std::move(best);
        }
        if (asNurbs) c = nurbsSegments(*c);
        c->Translate(ON_3dVector(0, 0, z0));
        grown.push_back(std::move(c));
    }
    auto base = planar(raw(grown), tol, out);
    if (base.size() != 1) {
        if (out.why.isEmpty()) out.why = QStringLiteral("the bevelled outline made %1 flat faces, not one").arg(base.size());
        return nullptr;
    }
    auto solid = extrudeBrep(*base[0], ON_3dVector(0, 0, height), tol);
    if (!solid) out.why = QStringLiteral("the bevelled extrusion failed");
    return solid;
}

// The cap edges of a block from z0 to z1 (their whole length at one of those heights).
std::vector<int> capEdges(const ON_Brep& b, double z0, double z1)
{
    std::vector<int> edges;
    const double eps = 1e-7 * std::max(1.0, std::abs(z1 - z0));
    for (int e = 0; e < b.m_E.Count(); ++e) {
        const ON_BrepEdge& ed = b.m_E[e];
        const ON_3dPoint a = ed.PointAtStart(), c = ed.PointAtEnd(), m = ed.PointAt(ed.Domain().Mid());
        for (double z : {z0, z1})
            if (std::abs(a.z - z) < eps && std::abs(c.z - z) < eps && std::abs(m.z - z) < eps) edges.push_back(e);
    }
    return edges;
}

// three.js's bevel (ExtrudeGeometry): at t from 0 to 1 the outline is grown by size sin(t pi/2) + offset at the height
// thickness cos(t pi/2) beyond the cap: a quarter ellipse, size across and thickness along the depth (bevelSegments
// samples it; 1 segment: the straight line between its ends, a chamfer). Corners are mitred (each level is the outline
// offset with sharp corners), as here: only the cap edges are rounded, the walls' edges stay sharp.
// An elliptical round is a circular one stretched along the depth: the block is made with its depth scaled by
// size / thickness, its cap edges rounded with radius size, and the whole scaled back (its surfaces as NURBS, which follow
// any affine map exactly).
std::unique_ptr<ON_Brep> bevelled(const std::vector<std::unique_ptr<ON_Curve>>& loops, double depth, const QJsonObject& bevel, double tol,
                                  ThreeNurbsMade& out)
{
    const double t = num(bevel, "t"), s = num(bevel, "s"), o = num(bevel, "o");
    const int segments = bevel.value(QStringLiteral("n")).toInt(3);
    const double d = s + o;
    if (!(s > 0) || !(t > 0)) {
        auto solid = grownBlock(loops, d, -t, depth + 2 * t, false, tol, out);
        if (solid && (s > 0 || t > 0)) out.notes << QStringLiteral("bevel: size %1, thickness %2: no round, only the grown outline and caps").arg(s).arg(t);
        return solid;
    }
    // three.js moves each corner of the outline along its bisector by at most sqrt(2) times the bevel (getBevelVec):
    // at a corner sharper than 90 degrees its walls and bevel are cut short of the true offset made here.
    if (d > 0) {
        double sharpest = 180;
        for (const auto& l : loops) sharpest = std::min(sharpest, sharpestCorner(*l));
        if (sharpest < 90 - 1e-6) {
            out.exact = false;
            out.notes << QStringLiteral("bevel: a corner of %1 degrees: three.js shortens its offset at corners sharper than 90 degrees (to "
                                        "sqrt(2) times the bevel), here the whole offset (the tip reaches %2 times farther; approximated)")
                             .arg(sharpest, 0, 'f', 1)
                             .arg(1 / std::sin(sharpest * ON_PI / 360) / std::sqrt(2.0), 0, 'f', 2);
        }
    }
    const bool elliptical = segments > 1 && std::abs(s - t) > 1e-9 * std::max(s, t);
    if (elliptical) {
        // Made in a space whose z is stretched by k (thickness there = size), then squeezed back.
        const double k = s / t, stol = tol * std::min(1.0, k);
        ThreeNurbsMade trial;
        auto solid = grownBlock(loops, d, -t * k, (depth + 2 * t) * k, true, stol, trial);
        if (solid) {
            const std::vector<int> edges = capEdges(*solid, -t * k, (depth + t) * k);
            FilletResult f = filletEdges(*solid, edges, s, stol);
            if (f.brep && f.failed.empty() && bakeToNurbs(*f.brep)) {
                ON_Xform squeeze(1);
                squeeze.m_xform[2][2] = 1 / k;
                if (f.brep->Transform(squeeze) && f.brep->IsValid() && f.brep->IsSolid()) {
                    out.notes << trial.notes;
                    out.notes << QStringLiteral("bevel: three.js's elliptical round (size %1 across, thickness %2 along the depth), exact").arg(s).arg(t);
                    return std::move(f.brep);
                }
            }
        }
        // Not made so: a circular round of the smaller radius, said approximated.
    }
    auto solid = grownBlock(loops, d, -t, depth + 2 * t, false, tol, out);
    if (!solid) return nullptr;
    const double r = std::min(s, t);
    if (elliptical || (segments == 1 && std::abs(s - t) > 1e-9 * std::max(s, t))) {
        if (segments == 1) {
            // A chamfer from (o, -t) to (s + o, 0) is not at 45 degrees: the same stretch makes it exact.
            const double k = s / t, stol = tol * std::min(1.0, k);
            ThreeNurbsMade trial;
            auto block = grownBlock(loops, d, -t * k, (depth + 2 * t) * k, true, stol, trial);
            if (block) {
                FilletResult f = chamferEdges(*block, capEdges(*block, -t * k, (depth + t) * k), s, stol);
                if (f.brep && f.failed.empty() && bakeToNurbs(*f.brep)) {
                    ON_Xform squeeze(1);
                    squeeze.m_xform[2][2] = 1 / k;
                    if (f.brep->Transform(squeeze) && f.brep->IsValid() && f.brep->IsSolid()) {
                        out.notes << trial.notes;
                        return std::move(f.brep);
                    }
                }
            }
        }
        out.exact = false;
        out.notes << QStringLiteral("bevel: three.js's is elliptical (size %1 across, thickness %2 along the depth); made as a %3 of %4 (approximated)")
                         .arg(s).arg(t).arg(segments > 1 ? QStringLiteral("round of radius") : QStringLiteral("flat cut of")).arg(r);
    }
    const std::vector<int> edges = capEdges(*solid, -t, depth + t);
    FilletResult f = segments > 1 ? filletEdges(*solid, edges, r, tol) : chamferEdges(*solid, edges, r, tol);
    if (!f.brep || !f.failed.empty()) {
        out.exact = false;
        const QString first = f.why.empty() ? QString() : QStringLiteral(" (%1)").arg(QString::fromStdString(f.why.front()));
        if (!f.brep) {
            out.notes << QStringLiteral("bevel: the cap edges could not be %1%2; left sharp").arg(segments > 1 ? QStringLiteral("rounded") : QStringLiteral("cut")).arg(first);
            return solid;
        }
        out.notes << QStringLiteral("bevel: %1 of %2 cap edges left sharp%3").arg(f.failed.size()).arg(edges.size()).arg(first);
    }
    return std::move(f.brep);
}

void makeExtrude(const QJsonObject& spec, double tol, ThreeNurbsMade& out)
{
    const double depth = num(spec, "depth", 1);
    const QJsonObject bevel = spec.value(QStringLiteral("bevel")).toObject();
    const bool hasPath = spec.contains(QStringLiteral("path"));
    std::unique_ptr<ON_Curve> rail;
    ON_Xform toFrame(1);
    bool railClosed = false;
    if (hasPath) {
        QString why;
        rail = curveOf(spec.value(QStringLiteral("path")), out.exact, why);
        if (!rail) {
            out.why = QStringLiteral("extrudePath: ") + why;
            return;
        }
        railClosed = rail->IsClosed();
        const QJsonObject fr = spec.value(QStringLiteral("frame")).toObject();
        auto v3 = [&](const char* k) {
            const QJsonArray a = fr.value(QLatin1String(k)).toArray();
            return ON_3dVector(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble());
        };
        const ON_3dVector p = v3("p"), n = v3("n"), b = v3("b"), t = ON_CrossProduct(n, b);
        // A shape's (x, y) at the path's start: start + normal * x + binormal * y (three.js's ExtrudeGeometry).
        toFrame = ON_Xform(ON_3dPoint(p), n, b, t);
        out.exact = false;
        out.notes << QStringLiteral("extrudePath: swept with Sophicfire's Sweep1 (the profile keeps its turn along the path as little as it can); three.js's "
                                    "Frenet frames can twist it differently, and its steps are not used (approximated)");
    }
    for (const auto& sv : spec.value(QStringLiteral("shapes")).toArray()) {
        std::vector<std::unique_ptr<ON_Curve>> loops;
        QString why;
        if (!shapeLoops(sv.toObject(), loops, out.exact, why)) {
            out.why = why;
            return;
        }
        if (hasPath) {
            ON_Brep all;
            for (auto& l : loops) {
                l->Transform(toFrame);
                SweepResult r = sweep1(*rail, {l.get()}, SweepFrame::Freeform, railClosed, ON_3dVector::ZAxis, tol);
                if (!r.brep) {
                    out.why = QStringLiteral("the sweep along extrudePath failed: ") + QString::fromStdString(r.error);
                    return;
                }
                all.Append(*r.brep);
            }
            if (!railClosed) {
                CapResult c = capPlanarHoles(all, tol);
                if (c.brep) {
                    out.geometry.push_back(std::move(c.brep));
                    continue;
                }
                out.notes << QStringLiteral("extrudePath: the ends could not be capped (left open)");
            }
            out.geometry.push_back(std::make_unique<ON_Brep>(all));
            continue;
        }
        if (!bevel.isEmpty()) {
            auto b = bevelled(loops, depth, bevel, tol, out);
            if (!b) return;
            out.geometry.push_back(std::move(b));
            continue;
        }
        auto base = planar(raw(loops), tol, out);
        if (base.empty()) return;
        for (auto& f : base) {
            auto s = extrudeBrep(*f, ON_3dVector(0, 0, depth), tol);
            if (!s) {
                out.why = QStringLiteral("the extrusion failed");
                return;
            }
            out.geometry.push_back(std::move(s));
        }
    }
    if (out.geometry.empty() && out.why.isEmpty()) out.why = QStringLiteral("no shapes");
}

// Roadmap item 10: how far points lie from surfaces at most (`counted`: the points measured). Each surface is sampled
// as close as its spans and cut into 6 x 6 parts; a point starts Newton from the nearest sample of every part that
// comes about as near as the nearest of all. The general search's 10 x 10 starts lose a long winding surface (a torus
// knot's tube: 30 units off where the truth was 0.0005), and the nearest sample alone can sit on the wrong sheet where
// a surface passes through itself (a Klein bottle).
double farthestOff(const std::vector<const ON_Surface*>& surfaces, const std::vector<ON_3dPoint>& points, int& counted)
{
    constexpr int kParts = 6;
    struct Sample {
        ON_3dPoint at;
        double u, v;
        int part;  // which part of which surface
    };
    struct Sampled {
        const ON_Surface* s;
        double spacing;  // about how far neighbouring samples lie apart
    };
    std::vector<Sample> samples;
    std::vector<Sampled> sampled;
    const int budget = std::max(64, 30000 / std::max<int>(1, int(surfaces.size())));
    for (const ON_Surface* s : surfaces) {
        if (!s) continue;
        int nu = std::clamp(2 * s->SpanCount(0), 8, 300), nv = std::clamp(2 * s->SpanCount(1), 8, 300);
        while (nu * nv > budget && (nu > 8 || nv > 8)) nu > nv ? nu = std::max(8, nu * 3 / 4) : nv = std::max(8, nv * 3 / 4);
        const ON_Interval du = s->Domain(0), dv = s->Domain(1);
        const int base = int(sampled.size()) * kParts * kParts;
        const size_t first = samples.size();
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j) {
                const double u = du.ParameterAt((i + 0.5) / nu), v = dv.ParameterAt((j + 0.5) / nv);
                samples.push_back({s->PointAt(u, v), u, v, base + (i * kParts / nu) * kParts + j * kParts / nv});
            }
        double along = 0, across = 0;
        for (int i = 0; i + 1 < nu; ++i) along += samples[first + size_t(i) * nv].at.DistanceTo(samples[first + size_t(i + 1) * nv].at);
        for (int j = 0; j + 1 < nv; ++j) across += samples[first + size_t(j)].at.DistanceTo(samples[first + size_t(j + 1)].at);
        sampled.push_back({s, std::max(along / std::max(1, nu - 1), across / std::max(1, nv - 1))});
    }
    counted = 0;
    double worst = 0;
    if (samples.empty()) return 0;
    const size_t parts = sampled.size() * kParts * kParts;
    std::vector<double> nearD(parts);
    std::vector<size_t> nearAt(parts);
    for (const ON_3dPoint& p : points) {
        std::fill(nearD.begin(), nearD.end(), 1e300);
        double best = 1e300;
        for (size_t k = 0; k < samples.size(); ++k) {
            const double d = (samples[k].at - p).LengthSquared();
            if (d < nearD[size_t(samples[k].part)]) nearD[size_t(samples[k].part)] = d, nearAt[size_t(samples[k].part)] = k;
            best = std::min(best, d);
        }
        double nearest = 1e300;
        for (size_t part = 0; part < parts; ++part) {
            if (nearD[part] >= 1e300) continue;
            const Sampled& of = sampled[part / (kParts * kParts)];
            if (std::sqrt(nearD[part]) > std::sqrt(best) + 3 * of.spacing) continue;
            double u = samples[nearAt[part]].u, v = samples[nearAt[part]].v;
            nearest = std::min(nearest, nearestOnSurfaceNear(*of.s, p, u, v));
        }
        if (nearest < 1e300) worst = std::max(worst, nearest), ++counted;
    }
    return worst;
}

void make(const QJsonObject& spec, double tol, ThreeNurbsMade& out)
{
    const QString type = spec.value(QStringLiteral("type")).toString();
    const ON_Line yAxis(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 1, 0)), zAxis(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 1));
    if (type == u"curve") {
        QString why;
        auto c = curveOf(spec.value(QStringLiteral("c")), out.exact, why);
        if (!c) {
            out.why = why;
            return;
        }
        out.geometry.push_back(std::move(c));
    } else if (type == u"box" || type == u"roundedBox") {
        const double w = num(spec, "w", 1) / 2, h = num(spec, "h", 1) / 2, d = num(spec, "d", 1) / 2;
        if (!(w > 0 && h > 0 && d > 0)) {
            out.why = QStringLiteral("a box with no size in some direction");
            return;
        }
        const ON_3dPoint c[8] = {ON_3dPoint(-w, -h, -d), ON_3dPoint(w, -h, -d), ON_3dPoint(w, h, -d), ON_3dPoint(-w, h, -d),
                                  ON_3dPoint(-w, -h, d),  ON_3dPoint(w, -h, d),  ON_3dPoint(w, h, d),  ON_3dPoint(-w, h, d)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        if (!b) {
            out.why = QStringLiteral("the box could not be made");
            return;
        }
        const double r = num(spec, "r");
        if (type == u"roundedBox" && r > 0) {
            if (r >= std::min({w, h, d}) * (1 - 1e-9)) {
                out.why = QStringLiteral("the radius is half the box's smallest side: a round with no flat faces (left as a mesh)");
                return;
            }
            std::vector<int> all;
            for (int e = 0; e < b->m_E.Count(); ++e) all.push_back(e);
            FilletResult f = filletEdges(*b, all, r, tol);
            if (!f.brep || !f.failed.empty()) {
                out.why = QStringLiteral("the box's edges could not all be rounded") + (f.why.empty() ? QString() : QStringLiteral(": ") + QString::fromStdString(f.why.front()));
                return;
            }
            b = std::move(f.brep);
        }
        out.geometry.push_back(std::move(b));
    } else if (type == u"sphere") {
        const double r = num(spec, "r", 1), ps = num(spec, "ps"), pl = num(spec, "pl", kTwoPi), ts = num(spec, "ts"), tl = num(spec, "tl", ON_PI);
        if (!(r > 0) || !(pl > 0) || !(tl > 0)) {
            out.why = QStringLiteral("a sphere with no size or no angle");
            return;
        }
        if (ts < -1e-12 || ts + tl > ON_PI + 1e-9) {
            out.why = QStringLiteral("thetaStart + thetaLength beyond the poles (the surface would fold over itself)");
            return;
        }
        // The meridian at phiStart: three.js's (-cos phi sin theta, cos theta, sin phi sin theta) times the radius.
        const ON_Plane pl0(ON_3dPoint::Origin, ON_3dVector(0, 1, 0), ON_3dVector(-std::cos(ps), 0, std::sin(ps)));
        ON_Arc arc(ON_Circle(pl0, r), ON_Interval(ts, std::min(ts + tl, ON_PI)));
        ON_ArcCurve profile(arc);
        auto b = revolveOrSay(profile, yAxis, pl, tol, out);
        if (b) out.geometry.push_back(std::move(b));
    } else if (type == u"cylinder") {
        const double rt = num(spec, "rt", 1), rb = num(spec, "rb", 1), h = num(spec, "h", 1), ts = num(spec, "ts"), tl = num(spec, "tl", kTwoPi);
        const bool open = spec.value(QStringLiteral("open")).toBool();
        if (!(h > 0) || rt < 0 || rb < 0 || !(rt > 0 || rb > 0) || !(tl > 0)) {
            out.why = QStringLiteral("a cylinder with no height, no radius or no angle");
            return;
        }
        // Round +Y; three.js's angle theta from +Z towards +X: (sin theta, 0, cos theta).
        const ON_3dVector dir(std::sin(ts), 0, std::cos(ts));
        const ON_3dPoint top(0, h / 2, 0), bottom(0, -h / 2, 0);
        ON_Polyline pts;
        auto add = [&](const ON_3dPoint& p) {
            if (!pts.Count() || pts[pts.Count() - 1].DistanceTo(p) > 0) pts.Append(p);
        };
        if (!open && rt > 0) add(top);
        add(top + rt * dir);
        add(bottom + rb * dir);
        if (!open && rb > 0) add(bottom);
        ON_PolylineCurve profile(pts);
        auto b = revolveOrSay(profile, yAxis, tl, tol, out);
        if (b) out.geometry.push_back(std::move(b));
    } else if (type == u"torus") {
        const double R = num(spec, "R", 1), r = num(spec, "r", 0.4), arc = num(spec, "arc", kTwoPi), ts = num(spec, "ts"), tl = num(spec, "tl", kTwoPi);
        if (!(R > 0) || !(r > 0) || !(arc > 0) || !(tl > 0)) {
            out.why = QStringLiteral("a torus with no size or no angle");
            return;
        }
        if (r > R) out.notes << QStringLiteral("tube radius above the radius: the surface passes through the axis");
        const ON_Circle c(ON_Plane(ON_3dPoint(R, 0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)), r);
        std::unique_ptr<ON_Curve> profile;
        if (tl >= kTwoPi - 1e-12) profile = std::make_unique<ON_ArcCurve>(c);
        else profile = std::make_unique<ON_ArcCurve>(ON_Arc(c, ON_Interval(ts, ts + tl)));
        auto b = revolveOrSay(*profile, zAxis, arc, tol, out);
        if (b) out.geometry.push_back(std::move(b));
    } else if (type == u"circle" || type == u"ring") {
        const bool ring = type == u"ring";
        const double ro = ring ? num(spec, "ro", 1) : num(spec, "r", 1), ri = ring ? num(spec, "ri", 0.5) : 0, ts = num(spec, "ts"), tl = num(spec, "tl", kTwoPi);
        if (!(ro > 0) || ri < 0 || ri >= ro || !(tl > 0)) {
            out.why = QStringLiteral("a circle or ring with no size, or its inner radius not below its outer");
            return;
        }
        const ON_Circle outer(ON_xy_plane, ro), inner(ON_xy_plane, ri > 0 ? ri : 1);
        std::vector<std::unique_ptr<ON_Curve>> loops;
        if (tl >= kTwoPi - 1e-12) {
            loops.push_back(std::make_unique<ON_ArcCurve>(outer));
            if (ri > 0) loops.push_back(std::make_unique<ON_ArcCurve>(inner));
        } else {
            const ON_Interval a(ts, ts + std::min(tl, kTwoPi));
            auto pc = std::make_unique<ON_PolyCurve>();
            ON_ArcCurve* o = new ON_ArcCurve(ON_Arc(outer, a));
            if (ri > 0) {
                ON_ArcCurve* in = new ON_ArcCurve(ON_Arc(inner, a));
                in->Reverse();
                pc->Append(o);
                pc->Append(new ON_LineCurve(o->PointAtEnd(), in->PointAtStart()));
                pc->Append(in);
                pc->Append(new ON_LineCurve(in->PointAtEnd(), o->PointAtStart()));
            } else {
                pc->Append(new ON_LineCurve(ON_3dPoint::Origin, o->PointAtStart()));
                pc->Append(o);
                pc->Append(new ON_LineCurve(o->PointAtEnd(), ON_3dPoint::Origin));
            }
            loops.push_back(std::move(pc));
        }
        auto f = planar(raw(loops), tol, out);
        addBreps(f, out);
    } else if (type == u"plane") {
        const double w = num(spec, "w", 1) / 2, h = num(spec, "h", 1) / 2;
        if (!(w > 0 && h > 0)) {
            out.why = QStringLiteral("a plane with no size");
            return;
        }
        auto s = std::make_unique<ON_PlaneSurface>(ON_xy_plane);
        s->SetExtents(0, ON_Interval(-w, w), true);
        s->SetExtents(1, ON_Interval(-h, h), true);
        std::unique_ptr<ON_Brep> b(ON_Brep::New());
        ON_Surface* srf = s.release();
        if (!b->Create(srf)) {
            delete srf;
            out.why = QStringLiteral("the plane could not be made");
            return;
        }
        out.geometry.push_back(std::move(b));
    } else if (type == u"lathe") {
        const double ps = num(spec, "ps"), pl = std::clamp(num(spec, "pl", kTwoPi), 0.0, kTwoPi);
        if (!(pl > 0)) {
            out.why = QStringLiteral("phiLength 0");
            return;
        }
        std::unique_ptr<ON_Curve> profile;
        if (spec.contains(QStringLiteral("profile"))) {
            QString why;
            profile = curveOf(spec.value(QStringLiteral("profile")), out.exact, why);
            if (!profile) {
                out.why = QStringLiteral("profile: ") + why;
                return;
            }
        } else {
            ON_Polyline pts;
            const QJsonArray p = spec.value(QStringLiteral("pts")).toArray();
            for (int i = 0; i + 1 < p.size(); i += 2) {
                const ON_3dPoint q(p[i].toDouble(), p[i + 1].toDouble(), 0);
                if (!pts.Count() || pts[pts.Count() - 1].DistanceTo(q) > 0) pts.Append(q);
            }
            if (pts.Count() < 2) {
                out.why = QStringLiteral("a lathe needs two different points");
                return;
            }
            profile = std::make_unique<ON_PolylineCurve>(pts);
        }
        // The profile's (x, y) is three.js's (radius, height); at phi it sits at (x sin phi, y, x cos phi).
        ON_Xform turn;
        turn.Rotation(ps - ON_PI / 2, ON_3dVector::YAxis, ON_3dPoint::Origin);
        profile->Transform(turn);
        auto b = revolveOrSay(*profile, yAxis, pl, tol, out);
        if (b) out.geometry.push_back(std::move(b));
    } else if (type == u"shape") {
        for (const auto& sv : spec.value(QStringLiteral("shapes")).toArray()) {
            std::vector<std::unique_ptr<ON_Curve>> loops;
            QString why;
            if (!shapeLoops(sv.toObject(), loops, out.exact, why)) {
                out.why = why;
                return;
            }
            auto f = planar(raw(loops), tol, out);
            if (f.empty()) return;
            addBreps(f, out);
        }
    } else if (type == u"extrude") {
        makeExtrude(spec, tol, out);
    } else if (type == u"tube") {
        QString why;
        auto rail = curveOf(spec.value(QStringLiteral("path")), out.exact, why);
        const double r = num(spec, "r", 1);
        if (!rail || !(r > 0)) {
            out.why = rail ? QStringLiteral("a tube with no radius") : QStringLiteral("path: ") + why;
            return;
        }
        const bool closed = rail->IsClosed();
        PipeResult p = makePipe(*rail, {{rail->PointAtStart(), r}, {rail->PointAtEnd(), r}}, closed ? PipeCap::None : PipeCap::Flat, tol);
        if (!p.brep) {
            out.why = QStringLiteral("the pipe failed: ") + QString::fromStdString(p.error);
            return;
        }
        if (!p.warning.empty()) out.notes << QString::fromStdString(p.warning);
        if (!linesAndArcs(*rail)) {
            out.exact = false;
            out.notes << QStringLiteral("a pipe round a free-form path is fitted within the model's tolerance");
        }
        if (!closed) out.notes << QStringLiteral("the tube's ends capped flat (three.js leaves them open)");
        if (spec.value(QStringLiteral("closedFlag")).toBool() && !closed)
            out.notes << QStringLiteral("closed: true on an open path (three.js joins its last ring to its first): left open along the path");
        out.geometry.push_back(std::move(p.brep));
    } else if (type == u"nurbsSurface") {
        const int du = spec.value(QStringLiteral("du")).toInt(), dv = spec.value(QStringLiteral("dv")).toInt();
        const QJsonArray rows = spec.value(QStringLiteral("cv")).toArray(), ku = spec.value(QStringLiteral("ku")).toArray(), kv = spec.value(QStringLiteral("kv")).toArray();
        const int nu = int(rows.size()), nv = nu ? int(rows[0].toArray().size() / 4) : 0;
        if (du < 1 || dv < 1 || nu < du + 1 || nv < dv + 1 || ku.size() != nu + du - 1 || kv.size() != nv + dv - 1) {
            out.why = QStringLiteral("a NURBS surface of degree %1 x %2 with %3 x %4 control points and %5 + %6 knots (each points + degree - 1)")
                          .arg(du).arg(dv).arg(nu).arg(nv).arg(ku.size()).arg(kv.size());
            return;
        }
        bool rational = false;
        for (const auto& row : rows)
            for (int j = 0; j < nv; ++j)
                if (row.toArray().at(4 * j + 3).toDouble(1) != 1.0) rational = true;
        auto s = std::make_unique<ON_NurbsSurface>(3, rational, du + 1, dv + 1, nu, nv);
        for (int i = 0; i < nu; ++i) {
            const QJsonArray row = rows[i].toArray();
            if (row.size() != 4 * nv) {
                out.why = QStringLiteral("the surface's rows of control points differ in length");
                return;
            }
            for (int j = 0; j < nv; ++j) {
                const double x = row[4 * j].toDouble(), y = row[4 * j + 1].toDouble(), z = row[4 * j + 2].toDouble(), w = row[4 * j + 3].toDouble(1);
                if (!(w > 0)) {
                    out.why = QStringLiteral("a weight not above 0");
                    return;
                }
                if (rational) s->SetCV(i, j, ON_4dPoint(x * w, y * w, z * w, w));
                else s->SetCV(i, j, ON_3dPoint(x, y, z));
            }
        }
        for (int i = 0; i < ku.size(); ++i) s->m_knot[0][i] = ku[i].toDouble();
        for (int i = 0; i < kv.size(); ++i) s->m_knot[1][i] = kv[i].toDouble();
        if (!s->IsValid()) {
            out.why = QStringLiteral("these numbers do not make a valid NURBS surface");
            return;
        }
        std::unique_ptr<ON_Brep> b(ON_Brep::New());
        ON_Surface* raw = s.release();
        if (!b->Create(raw)) {
            delete raw;
            out.why = QStringLiteral("the surface could not be made a face");
            return;
        }
        out.geometry.push_back(std::move(b));
    } else if (type == u"grid") {
        // Roadmap item 10: a ParametricGeometry rebuilt: a surface through its function's points. The points come
        // dense (nu x nv); the coarsest part of them (every 8th, 4th, 2nd, each) whose surface lies within half the
        // tolerance of the function's other points (`check`) is taken, so a calm form is not made heavy.
        const int nu = spec.value(QStringLiteral("nu")).toInt(), nv = spec.value(QStringLiteral("nv")).toInt();
        const QJsonArray p = spec.value(QStringLiteral("p")).toArray();
        if (nu < 2 || nv < 2 || p.size() != nu * nv * 3) {
            out.why = QStringLiteral("a grid of %1 x %2 points with %3 numbers").arg(nu).arg(nv).arg(p.size());
            return;
        }
        std::vector<std::vector<ON_3dPoint>> dense(static_cast<size_t>(nv), std::vector<ON_3dPoint>(static_cast<size_t>(nu)));
        ON_BoundingBox box;
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) {
                const int at = (j * nu + i) * 3;
                const ON_3dPoint q(p[at].toDouble(), p[at + 1].toDouble(), p[at + 2].toDouble());
                if (!q.IsValid()) {
                    out.why = QStringLiteral("the function gives a point that is not a number");
                    return;
                }
                dense[size_t(j)][size_t(i)] = q;
                box.Set(q, true);
            }
        const double same = std::max(box.Diagonal().Length(), 1e-12) * 1e-9;
        bool closedU = true, closedV = true, poleV0 = true, poleV1 = true, poleU0 = true, poleU1 = true;
        for (int j = 0; j < nv; ++j) {
            if (dense[size_t(j)][0].DistanceTo(dense[size_t(j)][size_t(nu - 1)]) > same) closedU = false;
            if (dense[size_t(j)][0].DistanceTo(dense[0][0]) > same) poleU0 = false;
            if (dense[size_t(j)][size_t(nu - 1)].DistanceTo(dense[0][size_t(nu - 1)]) > same) poleU1 = false;
        }
        for (int i = 0; i < nu; ++i) {
            if (dense[0][size_t(i)].DistanceTo(dense[size_t(nv - 1)][size_t(i)]) > same) closedV = false;
            if (dense[0][size_t(i)].DistanceTo(dense[0][0]) > same) poleV0 = false;
            if (dense[size_t(nv - 1)][size_t(i)].DistanceTo(dense[size_t(nv - 1)][0]) > same) poleV1 = false;
        }
        if ((poleU0 && poleU1 && poleV0) || (poleV0 && poleV1 && poleU0)) {
            out.why = QStringLiteral("the function gives one point everywhere");
            return;
        }
        // A side the function draws together into one point is not a seam.
        if (poleU0 && poleU1) closedU = false;
        if (poleV0 && poleV1) closedV = false;
        // The function's points to measure against, each with the dense cell it lies in the middle of (checkAt).
        std::vector<ON_3dPoint> check;
        std::vector<std::pair<int, int>> cell;
        const QJsonArray c = spec.value(QStringLiteral("check")).toArray(), at = spec.value(QStringLiteral("checkAt")).toArray();
        for (int i = 0; i + 2 < c.size() && 2 * (i / 3) + 1 < at.size(); i += 3) {
            check.emplace_back(c[i].toDouble(), c[i + 1].toDouble(), c[i + 2].toDouble());
            cell.emplace_back(at[2 * (i / 3)].toInt(), at[2 * (i / 3) + 1].toInt());
        }
        struct Level {
            std::unique_ptr<ON_NurbsSurface> s;
            std::vector<ON_2dPoint> starts;
            double off = 0;
            int su = 0, sv = 0;
        };
        std::vector<Level> levels;
        for (const int step : {8, 4, 2, 1}) {
            if ((nu - 1) % step || (nv - 1) % step) continue;
            const int su = (nu - 1) / step + 1, sv = (nv - 1) / step + 1;
            if (step > 1 && (su < 9 || sv < 9)) continue;
            std::vector<std::vector<ON_3dPoint>> grid(static_cast<size_t>(sv), std::vector<ON_3dPoint>(static_cast<size_t>(su)));
            for (int j = 0; j < sv; ++j)
                for (int i = 0; i < su; ++i) grid[size_t(j)][size_t(i)] = dense[size_t(j * step)][size_t(i * step)];
            std::vector<double> us, vs;
            Level l;
            l.s = surfaceThroughGrid(grid, closedU, closedV, &us, &vs);
            if (!l.s || int(us.size()) != su || int(vs.size()) != sv) continue;
            // A side drawn together into a point: its control points the same numbers, so the side is a pole.
            const auto pole = [&](int dir, bool atEnd) {
                const int n = l.s->CVCount(dir), m = l.s->CVCount(1 - dir), k = atEnd ? m - 1 : 0;
                ON_3dPoint q;
                dir == 0 ? l.s->GetCV(0, k, q) : l.s->GetCV(k, 0, q);
                for (int i = 0; i < n; ++i) dir == 0 ? l.s->SetCV(i, k, q) : l.s->SetCV(k, i, q);
            };
            if (poleV0) pole(0, false);
            if (poleV1) pole(0, true);
            if (poleU0) pole(1, false);
            if (poleU1) pole(1, true);
            // Each check point's place on this surface: between the parameters of the grid points round its cell.
            const auto between = [&](const std::vector<double>& t, double denseIndex) {
                const double x = std::clamp(denseIndex / step, 0.0, double(t.size() - 1));
                const size_t k = std::min(size_t(x), t.size() - 2);
                return t[k] + (t[k + 1] - t[k]) * (x - double(k));
            };
            l.su = su, l.sv = sv;
            l.starts.reserve(check.size());
            for (size_t k = 0; k < check.size(); ++k) {
                double u = between(us, cell[k].first + 0.5), v = between(vs, cell[k].second + 0.5);
                l.off = std::max(l.off, nearestOnSurfaceNear(*l.s, check[k], u, v));
                l.starts.emplace_back(between(us, cell[k].first + 0.5), between(vs, cell[k].second + 0.5));
            }
            const bool enough = l.off <= tol * 0.5;
            levels.push_back(std::move(l));
            if (enough) break;
        }
        // The first within half the tolerance (the last made). None (a function with a crease: no smooth surface
        // follows it, and each finer grid only halves the miss): the coarsest within twice the nearest any got, so
        // the surface is not made four times as heavy for the last halving.
        Level* taken = nullptr;
        if (!levels.empty() && levels.back().off <= tol * 0.5) {
            taken = &levels.back();
        } else {
            double nearestOff = 1e300;
            for (const Level& l : levels) nearestOff = std::min(nearestOff, l.off);
            for (Level& l : levels)
                if (!taken && l.off <= nearestOff * 2) taken = &l;
        }
        std::unique_ptr<ON_NurbsSurface> best;
        int bestU = 0, bestV = 0;
        if (taken) best = std::move(taken->s), bestU = taken->su, bestV = taken->sv, out.checkStarts = std::move(taken->starts);
        if (!best) {
            out.why = QStringLiteral("no surface could be put through the function's points (two of them at the same place along a row?)");
            return;
        }
        std::unique_ptr<ON_Brep> b(ON_Brep::New());
        ON_Surface* raw = best.release();
        if (!b->Create(raw)) {
            delete raw;
            out.why = QStringLiteral("the surface through the function's points could not be made a face");
            return;
        }
        out.exact = false;
        out.notes << QStringLiteral("rebuilt as a surface through %1 x %2 points of its function%3").arg(bestU).arg(bestV).arg(
            closedU && closedV ? QStringLiteral(" (closed both ways)") : closedU ? QStringLiteral(" (closed along u)")
                                                                     : closedV ? QStringLiteral(" (closed along v)") : QString());
        out.geometry.push_back(std::move(b));
    } else if (type == u"flat") {
        // Roadmap item 10: a polyhedron (flat faces already): each face a plane, faces in one plane made one, joined.
        const QJsonArray v = spec.value(QStringLiteral("v")).toArray(), f = spec.value(QStringLiteral("f")).toArray();
        if (v.size() < 9 || f.size() < 3) {
            out.why = QStringLiteral("no triangles");
            return;
        }
        ON_BoundingBox box;
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i + 2 < v.size(); i += 3) {
            pts.emplace_back(v[i].toDouble(), v[i + 1].toDouble(), v[i + 2].toDouble());
            box.Set(pts.back(), true);
        }
        // Corners at the same place are one vertex (three.js writes a polyhedron's corners once a face).
        const double weld = std::max(box.Diagonal().Length(), 1e-12) * 1e-9;
        std::vector<int> index(pts.size(), -1);
        ON_Mesh mesh;
        std::vector<ON_3dPoint> kept;
        for (size_t i = 0; i < pts.size(); ++i) {
            for (size_t k = 0; k < kept.size(); ++k)
                if (kept[k].DistanceTo(pts[i]) <= weld) {
                    index[i] = int(k);
                    break;
                }
            if (index[i] < 0) {
                index[i] = int(kept.size());
                kept.push_back(pts[i]);
                mesh.SetVertex(index[i], pts[i]);
            }
        }
        int faces = 0;
        for (int i = 0; i + 2 < f.size(); i += 3) {
            const int a = f[i].toInt(-1), b = f[i + 1].toInt(-1), c = f[i + 2].toInt(-1);
            if (a < 0 || b < 0 || c < 0 || a >= int(pts.size()) || b >= int(pts.size()) || c >= int(pts.size())) continue;
            const int ia = index[size_t(a)], ib = index[size_t(b)], ic = index[size_t(c)];
            if (ia == ib || ib == ic || ia == ic) continue;
            mesh.SetTriangle(faces++, ia, ib, ic);
        }
        if (!faces) {
            out.why = QStringLiteral("no triangle with an area");
            return;
        }
        mesh.ComputeVertexNormals();
        auto b = meshToNurb(mesh);
        if (!b) {
            out.why = QStringLiteral("the flat faces could not be joined into a polysurface");
            return;
        }
        MergeFacesResult merged = mergeCoplanarFaces(*b, tol);
        if (merged.brep) b = std::move(merged.brep);
        if (b->IsSolid()) finishSolid(*b);
        out.notes << QStringLiteral("%1 flat faces%2").arg(b->m_F.Count()).arg(merged.merged ? QStringLiteral(" (triangles in one plane made one face)") : QString());
        out.geometry.push_back(std::move(b));
    } else {
        out.why = QStringLiteral("no NURBS form for %1").arg(type);
    }
}

}  // namespace

ON_Xform threeModelXform(const QJsonArray& matrix, bool yUp, double scale)
{
    ON_Xform m(1);
    if (matrix.size() == 16)
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) m.m_xform[r][c] = matrix[c * 4 + r].toDouble();
    ON_Xform up(1);
    if (yUp) {
        up.m_xform[1][1] = 0, up.m_xform[1][2] = -1;
        up.m_xform[2][1] = 1, up.m_xform[2][2] = 0;
    }
    ON_Xform s(1);
    s.m_xform[0][0] = s.m_xform[1][1] = s.m_xform[2][2] = scale;
    return s * up * m;
}

ThreeNurbsMade threeNurbs(const QJsonObject& spec, const ON_Xform& xf, double tol)
{
    ThreeNurbsMade out;
    // Made in three.js's units, so the tolerance there is the model's divided by the scale the transform brings.
    const double scale = std::cbrt(std::abs(xf.Determinant()));
    const double localTol = scale > 0 ? tol / scale : tol;
    make(spec, localTol, out);
    if (!out.why.isEmpty()) {
        out.geometry.clear();
        return out;
    }
    if (out.geometry.empty()) {
        out.why = QStringLiteral("nothing was made");
        return out;
    }
    const bool similar = xf.IsSimilarity() != 0;
    for (auto& g : out.geometry) {
        if (auto* b = ON_Brep::Cast(g.get())) {
            if (!similar && !bakeToNurbs(*b)) {
                out.why = QStringLiteral("the object's matrix scales unevenly and a trimmed face lies on a round surface (left as a mesh)");
                out.geometry.clear();
                return out;
            }
            if (!b->Transform(xf)) {
                out.why = QStringLiteral("the object's matrix could not be applied");
                out.geometry.clear();
                return out;
            }
            if (b->IsSolid()) finishSolid(*b);  // normals out (a mirroring matrix turns them in)
        } else if (auto* c = ON_Curve::Cast(g.get())) {
            if (!similar) {
                // Arcs inside stay arcs only under a similarity: as NURBS first.
                ON_NurbsCurve n;
                if (!ON_NurbsCurve::Cast(c) && c->GetNurbForm(n)) g.reset(new ON_NurbsCurve(n));
            }
            if (!g->Transform(xf)) {
                out.why = QStringLiteral("the object's matrix could not be applied");
                out.geometry.clear();
                return out;
            }
        }
        ON_TextLog log;
        if (!g->IsValid(&log)) {
            out.why = QStringLiteral("the NURBS geometry made is not valid");
            out.geometry.clear();
            return out;
        }
    }
    out.kind = kindOf(*out.geometry.front());
    // Roadmap item 10: how far the three.js form's own points lie from what was made, in the model's units.
    const QJsonArray check = spec.value(QStringLiteral("check")).toArray();
    out.rebuilt = spec.contains(QStringLiteral("rebuilt"));
    if (out.rebuilt) {
        const QString how = spec.value(QStringLiteral("rebuilt")).toString();
        if (!how.isEmpty()) out.notes.prepend(how);
        out.exact = false;
    }
    if (check.size() >= 3) {
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i + 2 < check.size(); i += 3)
            pts.push_back(xf * ON_3dPoint(check[i].toDouble(), check[i + 1].toDouble(), check[i + 2].toDouble()));
        // Whole surfaces (a pipe, a surface through points): measured against the surfaces. A face cut by trims is
        // left to the general search, which keeps to what is left of the face.
        std::vector<const ON_Surface*> whole;
        bool trimmed = false;
        for (const auto& g : out.geometry) {
            const ON_Brep* b = ON_Brep::Cast(g.get());
            if (!b) {
                trimmed = true;
                continue;
            }
            for (int f = 0; f < b->m_F.Count(); ++f) {
                if (!b->FaceIsSurface(f)) trimmed = true;
                whole.push_back(b->m_F[f].SurfaceOf());
            }
        }
        double worst = 0;
        if (!trimmed && whole.size() == 1 && whole[0] && out.checkStarts.size() == pts.size()) {
            // The maker knows where each point belongs on the surface: Newton from there.
            for (size_t k = 0; k < pts.size(); ++k) {
                double u = out.checkStarts[k].x, v = out.checkStarts[k].y;
                worst = std::max(worst, nearestOnSurfaceNear(*whole[0], pts[k], u, v));
                ++out.checked;
            }
        } else if (!trimmed) {
            worst = farthestOff(whole, pts, out.checked);
        } else {
            for (const ON_3dPoint& q : pts) {
                double nearest = 1e300;
                for (const auto& g : out.geometry) {
                    ON_3dPoint on;
                    if (nearestPointOn(*g, q, on)) nearest = std::min(nearest, q.DistanceTo(on));
                }
                if (nearest < 1e300) worst = std::max(worst, nearest), ++out.checked;
            }
        }
        if (out.checked) {
            out.deviation = worst;
            out.notes << QStringLiteral("%1 points of %2 lie within %3 of it")
                             .arg(out.checked)
                             .arg(spec.value(QStringLiteral("checkOf")).toString(QStringLiteral("the three.js form")))
                             .arg(worst, 0, 'g', 3);
        }
    }
    return out;
}

double farthestFromMade(const std::vector<const ON_Geometry*>& made, const std::vector<ON_3dPoint>& points, double tol, int& counted)
{
    counted = 0;
    std::vector<std::unique_ptr<ON_Brep>> own;
    std::vector<const ON_Brep*> breps;
    for (const ON_Geometry* g : made) {
        if (const ON_Brep* b = ON_Brep::Cast(g)) {
            breps.push_back(b);
        } else if (const ON_SubD* s = ON_SubD::Cast(g)) {
            if (auto b = subdToBrep(*s, tol)) breps.push_back(b.get()), own.push_back(std::move(b));
        }
    }
    std::vector<const ON_Surface*> whole;
    bool trimmed = false;
    for (const ON_Brep* b : breps)
        for (int f = 0; f < b->m_F.Count(); ++f) {
            if (!b->FaceIsSurface(f)) trimmed = true;
            whole.push_back(b->m_F[f].SurfaceOf());
        }
    if (breps.empty()) return -1;
    if (!trimmed) return farthestOff(whole, points, counted);
    double worst = 0;
    for (const ON_3dPoint& q : points) {
        double nearest = 1e300;
        for (const ON_Brep* b : breps) {
            ON_3dPoint on;
            if (nearestPointOn(*b, q, on)) nearest = std::min(nearest, q.DistanceTo(on));
        }
        if (nearest < 1e300) worst = std::max(worst, nearest), ++counted;
    }
    return worst;
}

}  // namespace dn::code
