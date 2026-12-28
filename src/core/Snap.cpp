// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Snap.h"
#include "core/CurveGuidesUV.h"
#include "core/Blocks.h"
#include "core/Cage.h"
#include "core/ClippingPlane.h"
#include "core/Dimension.h"

#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Intersect.h"

#include <functional>

#include <algorithm>
#include <memory>
#include <tuple>
#include <mutex>
#include <map>
#include <cmath>
#include <vector>

namespace dn {

namespace {

struct Candidate {
    SnapKind kind;
    ON_3dPoint point;
    double distance;  // pixels from the cursor
};

double screenDistance(const Projector& project, const ON_2dPoint& cursor, const ON_3dPoint& p)
{
    const ON_2dPoint s = project(p);
    return std::isfinite(s.x) && std::isfinite(s.y) ? cursor.DistanceTo(s) : ON_DBL_MAX;
}

// The parameter of `curve` whose projection is closest to the cursor, refined by ternary search
// around the best of a fixed sampling (a projected segment is not linear in parameter under perspective).
double nearestParameter(const ON_Curve& curve, const Projector& project, const ON_2dPoint& cursor)
{
    const ON_Interval d = curve.Domain();
    const int n = ON_LineCurve::Cast(&curve) ? 1 : 64;
    auto dist = [&](double t) { return screenDistance(project, cursor, curve.PointAt(t)); };
    double bestT = d.Min(), best = ON_DBL_MAX;
    for (int i = 0; i <= n * 8; ++i) {
        const double t = d.ParameterAt(double(i) / (n * 8));
        if (const double dd = dist(t); dd < best) {
            best = dd;
            bestT = t;
        }
    }
    const double step = d.Length() / (n * 8);
    double lo = std::max(d.Min(), bestT - step), hi = std::min(d.Max(), bestT + step);
    for (int i = 0; i < 80; ++i) {
        const double m1 = lo + (hi - lo) / 3, m2 = hi - (hi - lo) / 3;
        if (dist(m1) < dist(m2)) hi = m2;
        else lo = m1;
    }
    return 0.5 * (lo + hi);
}

// Whether an object can be snapped to: shown, not skipped, and not locked (nor on a locked layer) unless SnapToLocked is on
// (docs/commands/osnap_more.md).
bool snappable(const Document& doc, const Object& o, const SnapSettings& settings, const std::vector<ObjectId>& skip)
{
    if (!doc.isVisible(o) || std::find(skip.begin(), skip.end(), o.id) != skip.end()) return false;
    return settings.lockedObjects || !(o.locked || doc.layerLocked(o.layer));
}

std::vector<const ON_Curve*> visibleCurves(const Document& doc, const SnapSettings& settings, const std::vector<ObjectId>& skip)
{
    std::vector<const ON_Curve*> out;
    for (const Object& o : doc.objects())
        if (snappable(doc, o, settings, skip))
            if (const auto* c = ON_Curve::Cast(o.geometry.get())) out.push_back(c);
    return out;
}

// Whether a box is near the cursor on screen (within `reach` pixels of its outline as drawn); true when it cannot be seen
// whole (behind the viewer).
// The few spans of a long free-form curve round parameter t (null: a short curve, used whole).
std::unique_ptr<ON_Curve> pieceNear(const ON_Curve& c, double t)
{
    const int spans = c.SpanCount();
    if (spans <= 4 || t == ON_UNSET_VALUE) return nullptr;
    std::vector<double> knots(size_t(spans) + 1);
    if (!c.GetSpanVector(knots.data())) return nullptr;
    const int k = int(std::upper_bound(knots.begin(), knots.end(), t) - knots.begin()) - 1;
    const int a = std::clamp(k - 2, 0, spans - 1), b = std::clamp(k + 3, 1, spans);
    std::unique_ptr<ON_Curve> piece(c.DuplicateCurve());
    if (!piece || !piece->Trim(ON_Interval(knots[size_t(a)], knots[size_t(b)]))) return nullptr;
    return piece;
}

bool boxNearCursor(const ON_BoundingBox& box, const Projector& project, const ON_2dPoint& cursor, double reach)
{
    if (!box.IsValid()) return false;
    ON_3dPoint corners[8];
    box.GetCorners(corners);
    double x0 = ON_DBL_MAX, y0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y1 = -ON_DBL_MAX;
    for (const ON_3dPoint& c : corners) {
        const ON_2dPoint q = project(c);
        if (!std::isfinite(q.x) || !std::isfinite(q.y)) return true;
        x0 = std::min(x0, q.x), y0 = std::min(y0, q.y), x1 = std::max(x1, q.x), y1 = std::max(y1, q.y);
    }
    return !(cursor.x < x0 - reach || cursor.x > x1 + reach || cursor.y < y0 - reach || cursor.y > y1 + reach);
}

bool segmentsCross2d(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d, double& s,
                     double& t)
{
    const ON_2dVector r = b - a, q = d - c;
    const double den = r.x * q.y - r.y * q.x;
    if (std::abs(den) < 1e-12) return false;
    const ON_2dVector ac = c - a;
    s = (ac.x * q.y - ac.y * q.x) / den;
    t = (ac.x * r.y - ac.y * r.x) / den;
    return s >= 0 && s <= 1 && t >= 0 && t <= 1;
}

void addIntersections(const ON_Curve& c1, const ON_Curve& c2, const Projector& project, const ON_2dPoint& cursor,
                      std::vector<Candidate>& out)
{
    const auto* l1 = ON_LineCurve::Cast(&c1);
    const auto* l2 = ON_LineCurve::Cast(&c2);
    if (l1 && l2) {
        // Two lines: their exact 3D intersection when they meet; otherwise where they appear to cross
        // in this view, taken on the first line.
        double a = 0, b = 0;
        if (ON_Intersect(l1->m_line, l2->m_line, &a, &b) && a >= -1e-12 && a <= 1 + 1e-12 && b >= -1e-12 &&
            b <= 1 + 1e-12) {
            const ON_3dPoint p = l1->m_line.PointAt(a), q = l2->m_line.PointAt(b);
            if (p.DistanceTo(q) <= ON_ZERO_TOLERANCE * (1 + p.MaximumCoordinate())) {
                out.push_back({SnapKind::Int, p, screenDistance(project, cursor, p)});
                return;
            }
        }
    }
    // Apparent intersection in screen space between the display polylines.
    const auto p1 = displayPoints(c1), p2 = displayPoints(c2);
    for (size_t i = 1; i < p1.size(); ++i) {
        const ON_2dPoint a = project(p1[i - 1]), b = project(p1[i]);
        for (size_t j = 1; j < p2.size(); ++j) {
            double s = 0, t = 0;
            if (!segmentsCross2d(a, b, project(p2[j - 1]), project(p2[j]), s, t)) continue;
            const ON_3dPoint p = p1[i - 1] + s * (p1[i] - p1[i - 1]);
            out.push_back({SnapKind::Int, p, screenDistance(project, cursor, p)});
        }
    }
}

// Middle by arc length, and the closest point: exact for lines, numerical (CurveMath) otherwise.
ON_3dPoint midpoint(const ON_Curve& c)
{
    if (const auto* l = ON_LineCurve::Cast(&c)) return l->m_line.PointAt(0.5);
    // The middle by length, measured once per curve: a surface's edges are copied afresh at every mouse move, so kept by
    // their contents (修正 2026-11-24: measuring every long edge near the cursor took most of a second a move).
    static std::mutex m;
    static std::map<std::tuple<ON__UINT32, double, double, int>, double> kept;
    const ON_Interval d = c.Domain();
    const auto key = std::make_tuple(c.DataCRC(0), d.Min(), d.Max(), c.SpanCount());
    {
        const std::lock_guard<std::mutex> hold(m);
        if (const auto it = kept.find(key); it != kept.end()) return c.PointAt(it->second);
    }
    const double t = middleParameter(c);
    const std::lock_guard<std::mutex> hold(m);
    if (kept.size() > 20000) kept.clear();
    kept[key] = t;
    return c.PointAt(t);
}

// Straight segments of lines and polylines, so their snaps can be computed exactly; empty otherwise.
// The centre of a closed, flat polyline: the centroid of the area it encloses (for a regular
// polygon or a rectangle, its middle). None when the segments do not close or enclose no area.
std::optional<ON_3dPoint> polylineCentroid(const std::vector<ON_Line>& sg, double tol)
{
    if (sg.size() < 3 || sg.front().from.DistanceTo(sg.back().to) > tol) return std::nullopt;
    const ON_3dPoint o = sg.front().from;
    ON_3dVector n(0, 0, 0);
    for (const ON_Line& l : sg) n += ON_CrossProduct(l.from - o, l.to - o);
    const double twiceArea = n.Length();
    if (twiceArea <= tol * tol) return std::nullopt;
    n.Unitize();
    double w = 0;
    ON_3dVector c(0, 0, 0);
    for (const ON_Line& l : sg) {
        const double a = ON_CrossProduct(l.from - o, l.to - o) * n;  // signed, so concave shapes work
        c += a * (ON_3dVector(o) + ON_3dVector(l.from) + ON_3dVector(l.to)) / 3.0;
        w += a;
    }
    return ON_3dPoint(c / w);
}

std::vector<ON_Line> segmentsOf(const ON_Curve& c)
{
    if (const auto* l = ON_LineCurve::Cast(&c)) return {l->m_line};
    std::vector<ON_Line> out;
    if (const auto* pl = ON_PolylineCurve::Cast(&c))
        for (int i = 1; i < pl->m_pline.Count(); ++i)
            if (pl->m_pline[i - 1] != pl->m_pline[i]) out.emplace_back(pl->m_pline[i - 1], pl->m_pline[i]);
    return out;
}

// Parameter on a segment whose projection is nearest the cursor (ternary search; exact enough).
double nearestOnSegment(const ON_Line& l, const Projector& project, const ON_2dPoint& cursor)
{
    double lo = 0, hi = 1;
    for (int i = 0; i < 100; ++i) {
        const double m1 = lo + (hi - lo) / 3, m2 = hi - (hi - lo) / 3;
        if (screenDistance(project, cursor, l.PointAt(m1)) < screenDistance(project, cursor, l.PointAt(m2))) hi = m2;
        else lo = m1;
    }
    return 0.5 * (lo + hi);
}

// ---- circles and arcs: exact snaps

std::optional<ON_Arc> arcOf(const ON_Curve& c)
{
    if (const auto* a = ON_ArcCurve::Cast(&c)) return a->m_arc;
    return std::nullopt;
}

// An exact ellipse (a closed rational quadratic NURBS curve, as Ellipse makes them).
std::optional<ON_Ellipse> ellipseOf(const ON_Curve& c, double tol)
{
    return exactEllipse(c, tol);
}

// Point of the arc's plane closest to p.
ON_3dPoint inPlane(const ON_Arc& arc, const ON_3dPoint& p)
{
    return arc.plane.ClosestPointTo(p);
}

// The 4 quadrant points (along the arc's own plane axes) that lie on the arc.
std::vector<ON_3dPoint> quadrants(const ON_Arc& arc)
{
    const ON_3dPoint c = arc.Center();
    const double r = arc.Radius();
    const ON_3dVector x = arc.plane.xaxis, y = arc.plane.yaxis;
    std::vector<ON_3dPoint> out;
    for (const ON_3dPoint& q : {c + r * x, c + r * y, c - r * x, c - r * y})
        if (onArc(arc, q)) out.push_back(q);
    return out;
}

// Feet of the perpendiculars from p to the arc's circle (nearest and farthest), within the arc.
std::vector<ON_3dPoint> perpendicularFeet(const ON_Arc& arc, const ON_3dPoint& p)
{
    ON_3dVector v = inPlane(arc, p) - arc.Center();
    if (!v.Unitize()) return {};  // p is on the axis: every point is a foot
    std::vector<ON_3dPoint> out;
    for (double s : {1.0, -1.0}) {
        const ON_3dPoint q = arc.Center() + s * arc.Radius() * v;
        if (onArc(arc, q)) out.push_back(q);
    }
    return out;
}

// Tangent points from p (taken in the arc's plane) to its circle, within the arc.
std::vector<ON_3dPoint> tangentPoints(const ON_Arc& arc, const ON_3dPoint& p)
{
    const ON_3dPoint c = arc.Center();
    const double r = arc.Radius();
    ON_3dVector u = inPlane(arc, p) - c;
    const double d = u.Length();
    if (d <= r * (1 + 1e-9) || !u.Unitize()) return {};  // inside or on the circle: no tangent
    const ON_3dVector w = ON_CrossProduct(arc.plane.zaxis, u);
    const double ca = r / d, sa = std::sqrt(std::max(0.0, 1 - ca * ca));
    std::vector<ON_3dPoint> out;
    for (double s : {1.0, -1.0}) {
        const ON_3dPoint q = c + r * (ca * u + s * sa * w);
        if (onArc(arc, q)) out.push_back(q);
    }
    return out;
}

}  // namespace

const char* snapName(SnapKind k)
{
    switch (k) {
    case SnapKind::None: return "";
    case SnapKind::End: return "End";
    case SnapKind::Near: return "Near";
    case SnapKind::Point: return "Point";
    case SnapKind::Mid: return "Mid";
    case SnapKind::Cen: return "Cen";
    case SnapKind::Int: return "Int";
    case SnapKind::Perp: return "Perp";
    case SnapKind::Tan: return "Tan";
    case SnapKind::Quad: return "Quad";
    case SnapKind::Knot: return "Knot";
    case SnapKind::Vertex: return "Vertex";
    case SnapKind::Project: return "Project";
    case SnapKind::Track: return "Track";
    case SnapKind::OnCrv: return "OnCrv";
    case SnapKind::OnSrf: return "OnSrf";
    case SnapKind::OnPolysrf: return "OnPolysrf";
    }
    return "";
}

bool snapImplemented(SnapKind k)
{
    return k == SnapKind::End || k == SnapKind::Near || k == SnapKind::Mid || k == SnapKind::Int || k == SnapKind::Point ||
           k == SnapKind::Perp || k == SnapKind::Cen || k == SnapKind::Quad || k == SnapKind::Tan || k == SnapKind::Vertex ||
           k == SnapKind::Project ||  // ProjectOsnap (docs/commands/osnap_more.md)
           k == SnapKind::Knot;       // card osnap_oneshot
}

SnapResult findSnap(const Document& doc, const Projector& project, const ON_2dPoint& cursor,
                    const SnapSettings& settings, const std::optional<ON_3dPoint>& last,
                    const std::vector<std::vector<ON_3dPoint>>& extra,
                    const std::vector<const ON_Curve*>& extraCurves, const std::vector<ObjectId>& skip)
{
    if (!settings.enabled || settings.suspended) return {};
    // ProjectOsnap: the point found, moved straight onto the construction plane.
    if (settings.project) {
        SnapSettings flat = settings;
        flat.project = false;
        SnapResult r = findSnap(doc, project, cursor, flat, last, extra, extraCurves, skip);
        if (r && settings.plane.IsValid()) r.point = settings.plane.ClosestPointTo(r.point);
        return r;
    }
    auto on = [&](SnapKind k) { return settings.on.count(k) != 0; };
    auto usable = [&](const Object& o) { return snappable(doc, o, settings, skip); };
    auto curves = visibleCurves(doc, settings, skip);
    // Surfaces snap through their edges.
    std::vector<std::unique_ptr<ON_Curve>> edges;
    // Only those whose box comes near the cursor on screen (修正 2026-11-24, the user: a model of 163 dense pipes froze at
    // every mouse move while a command waited, each of their edges copied and searched).
    for (const Object& o : doc.objects())
        if (usable(o))
            if (const auto* b = ON_Brep::Cast(o.geometry.get()); b && boxNearCursor(b->BoundingBox(), project, cursor, 2 * settings.tolerance))
                for (int i = 0; i < b->m_E.Count(); ++i)
                    if (b->m_E[i].m_edge_index >= 0)
                        if (ON_Curve* e = b->m_E[i].DuplicateCurve()) {
                            edges.push_back(std::unique_ptr<ON_Curve>(e));
                            curves.push_back(e);
                        }
    // Block instances near the cursor (docs/commands/blocks.md): their curves and surface edges, moved where they are.
    for (const Object& o : doc.objects()) {
        const auto* ref = ON_InstanceRef::Cast(o.geometry.get());
        if (!ref || !usable(o)) continue;
        const ON_BoundingBox box = ref->m_bbox;
        if (!box.IsValid()) continue;
        ON_3dPoint corners[8];
        box.GetCorners(corners);
        double x0 = ON_DBL_MAX, y0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y1 = -ON_DBL_MAX;
        bool all = true;
        for (const ON_3dPoint& c : corners) {
            const ON_2dPoint q = project(c);
            if (!std::isfinite(q.x) || !std::isfinite(q.y)) all = false;
            else x0 = std::min(x0, q.x), y0 = std::min(y0, q.y), x1 = std::max(x1, q.x), y1 = std::max(y1, q.y);
        }
        const double reach = 30;  // pixels round its box
        if (all && (cursor.x < x0 - reach || cursor.x > x1 + reach || cursor.y < y0 - reach || cursor.y > y1 + reach)) continue;
        for (const BlockPiece& bp : blockPieces(doc, o)) {
            auto keep = [&](ON_Curve* c) {
                if (!c) return;
                if (!c->Transform(bp.xf)) {
                    delete c;
                    return;
                }
                edges.push_back(std::unique_ptr<ON_Curve>(c));
                curves.push_back(c);
            };
            if (const auto* c = ON_Curve::Cast(bp.geometry.get())) keep(c->DuplicateCurve());
            else if (const auto* b = ON_Brep::Cast(bp.geometry.get()))
                for (int i = 0; i < b->m_E.Count(); ++i)
                    if (b->m_E[i].m_edge_index >= 0) keep(b->m_E[i].DuplicateCurve());
        }
    }
    // SubD objects near the cursor (SnapToSubDObject, docs/commands/osnap_more.md): their control net's edges, so its
    // points are Ends and its edges have Mids and Nears.
    if (settings.subdObjects)
        for (const Object& o : doc.objects()) {
            const auto* sd = ON_SubD::Cast(o.geometry.get());
            if (!sd || !usable(o) || !boxNearCursor(sd->BoundingBox(), project, cursor, 2 * settings.tolerance)) continue;
            ON_SubDEdgeIterator eit(*sd);
            for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) {
                const ON_SubDVertex* a = e->Vertex(0);
                const ON_SubDVertex* b = e->Vertex(1);
                if (!a || !b) continue;
                auto* lc = new ON_LineCurve(a->ControlNetPoint(), b->ControlNetPoint());
                edges.push_back(std::unique_ptr<ON_Curve>(lc));
                curves.push_back(lc);
            }
        }
    // Cages near the cursor (docs/commands/cage_edit.md; the user, 2026-12-27: the cage's frame could not be snapped to):
    // their twelve edges, and with their control points shown the net drawn between those (its points are Ends; no Mids,
    // which would lie everywhere, and no crossings within one cage but the edges' own).
    std::map<const ON_Curve*, ObjectId> cageEdges, cageNets;
    for (const Object& o : doc.objects()) {
        const auto* mc = ON_MorphControl::Cast(o.geometry.get());
        if (!mc || !usable(o)) continue;
        const bool net = doc.pointsOn(o.id);
        ON_BoundingBox box = mc->BoundingBox();
        if (net)
            for (const ON_3dPoint& q : controlPoints(*mc)) box.Set(q, true);
        if (!boxNearCursor(box, project, cursor, 2 * settings.tolerance)) continue;
        for (auto& e : cageEdgeCurves(*mc)) {
            cageEdges[e.get()] = o.id;
            curves.push_back(e.get());
            edges.push_back(std::move(e));
        }
        if (!net) continue;
        for (const auto& line : controlPolygons(*mc)) {
            ON_Polyline pl;
            for (const ON_3dPoint& q : line) pl.Append(q);
            if (pl.Count() < 2) continue;
            auto n = std::make_unique<ON_PolylineCurve>(pl);
            cageNets[n.get()] = o.id;
            curves.push_back(n.get());
            edges.push_back(std::move(n));
        }
    }
    // Clipping planes near the cursor (docs/commands/clipping_planes.md; the user, 2026-12-27): their rectangle (not the
    // arrow), a closed polyline: corners, middles of sides, along them, and its centre.
    for (const Object& o : doc.objects()) {
        const auto* cp = o.geometry ? asClippingPlane(*o.geometry) : nullptr;
        if (!cp || !usable(o)) continue;
        const auto drawn = clippingPlaneLines(*cp);
        if (drawn.empty()) continue;
        ON_Polyline frame;
        for (const ON_3dPoint& q : drawn.front()) frame.Append(q);
        auto f = std::make_unique<ON_PolylineCurve>(frame);
        if (!boxNearCursor(f->BoundingBox(), project, cursor, 2 * settings.tolerance)) continue;
        curves.push_back(f.get());
        edges.push_back(std::move(f));
    }
    // Dimensions, leaders and centre marks near the cursor (docs/commands/dim_linear.md, section 7; the user, 2026-12-28):
    // the lines as drawn. The dimension line has ends and a middle; the extension lines can be snapped along and crossed,
    // but their ends give nothing: one lies a small gap off the point measured, where it would be taken for that point.
    std::set<const ON_Curve*> dimLines, dimPlain;
    std::vector<std::pair<SnapKind, ON_3dPoint>> dimPoints;
    auto takeAnnotation = [&](const ON_Geometry& g) {
        if (ON_Text::Cast(&g) || !isShownDimension(g)) return;
        const DimDrawing dr = anyDimensionDrawing(g, defaultDimStyle());  // as its lines are drawn (wireCurves)
        const bool linear = ON_DimLinear::Cast(&g) != nullptr, angular = ON_DimAngular::Cast(&g) != nullptr;
        const bool ordinate = ON_DimOrdinate::Cast(&g) != nullptr;
        for (size_t i = 0; i < dr.lines.size(); ++i) {
            const auto& l = dr.lines[i];
            if (l.size() < 2) continue;
            const bool extension = (linear && i < 2) || (angular && i > 0);
            std::unique_ptr<ON_Curve> c;
            if (angular && i == 0) {
                const ON_Arc arc(l.front(), l[l.size() / 2], l.back());
                if (arc.IsValid()) c = std::make_unique<ON_ArcCurve>(arc);
            }
            if (!c) {
                ON_Polyline pl;
                for (const ON_3dPoint& q : l) pl.Append(q);
                c = std::make_unique<ON_PolylineCurve>(pl);
            }
            if (!boxNearCursor(c->BoundingBox(), project, cursor, 2 * settings.tolerance)) continue;
            dimLines.insert(c.get());
            if (extension || ordinate) dimPlain.insert(c.get());
            if (ordinate) dimPoints.emplace_back(SnapKind::End, l.back());
            curves.push_back(c.get());
            edges.push_back(std::move(c));
        }
    };
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !usable(o)) continue;
        if (ON_Annotation::Cast(o.geometry.get())) takeAnnotation(*o.geometry);
    }
    auto sameCage = [&](const ON_Curve* a, const ON_Curve* b) {  // one of them a line of the net the other belongs to
        auto cageOf = [&](const ON_Curve* c) {
            if (const auto n = cageNets.find(c); n != cageNets.end()) return n->second;
            const auto e = cageEdges.find(c);
            return e != cageEdges.end() ? e->second : ObjectId(0);
        };
        return (cageNets.count(a) || cageNets.count(b)) && cageOf(a) == cageOf(b);
    };
    // Work in progress: chains of two or more points become temporary polylines; a lone point
    // can still be snapped to as an End.
    std::vector<std::unique_ptr<ON_PolylineCurve>> temporary;
    std::vector<ON_3dPoint> lonePoints;
    for (const auto& chain : extra) {
        if (chain.size() == 1) {
            lonePoints.push_back(chain[0]);
            continue;
        }
        if (chain.size() < 2) continue;
        ON_Polyline pl;
        for (const ON_3dPoint& p : chain) pl.Append(p);
        temporary.push_back(std::make_unique<ON_PolylineCurve>(pl));
        curves.push_back(temporary.back().get());
    }
    curves.insert(curves.end(), extraCurves.begin(), extraCurves.end());
    // Guides (batch 19, docs/commands/curve_guides_uv.md): infinite lines, as very long ones; Near, Int and Perp only.
    std::set<const ON_Curve*> guideCurves;
    for (auto& g : guideSnapCurves(doc)) {
        guideCurves.insert(g.get());
        curves.push_back(g.get());
        edges.push_back(std::move(g));
    }
    {
        // Polycurves (lines and arcs joined): snap to each segment, so every joint is an End,
        // every segment has a Mid, and arc segments get their exact snaps.
        std::vector<const ON_Curve*> flat;
        std::function<void(const ON_Curve*)> addFlat = [&](const ON_Curve* c) {
            if (const auto* pc = ON_PolyCurve::Cast(c)) {
                for (int i = 0; i < pc->Count(); ++i)
                    if (const ON_Curve* s = pc->SegmentCurve(i)) addFlat(s);
            } else {
                flat.push_back(c);
            }
        };
        for (const ON_Curve* c : curves) addFlat(c);
        curves = std::move(flat);
    }
    std::vector<Candidate> exact;  // End, Mid, Int, Perp: preferred over Near
    std::optional<Candidate> nearest;

    auto add = [&](SnapKind k, const ON_3dPoint& p) { exact.push_back({k, p, screenDistance(project, cursor, p)}); };
    auto offerNear = [&](const ON_3dPoint& p) {
        const double d = screenDistance(project, cursor, p);
        if (!nearest || d < nearest->distance) nearest = Candidate{SnapKind::Near, p, d};
    };
    if (on(SnapKind::End))
        for (const ON_3dPoint& p : lonePoints) add(SnapKind::End, p);
    for (const auto& [k, p] : dimPoints)
        if (on(k)) add(k, p);
    if (on(SnapKind::Point)) {
        // Control points shown with PointsOn, and point objects (locked ones too).
        for (ObjectId id : doc.objectsWithPointsOn()) {
            const auto pts = controlPoints(*doc.find(id)->geometry);
            for (size_t i = 0; i < pts.size(); ++i)
                if (!doc.isPointHidden(id, int(i))) add(SnapKind::Point, pts[i]);  // not those hidden with HidePt
        }
        for (const Object& o : doc.objects()) {
            if (!usable(o)) continue;
            if (const auto* pt = ON_Point::Cast(o.geometry.get())) add(SnapKind::Point, pt->point);
            // A point cloud's points, unless its box is nowhere near the cursor on screen (a big one has very many).
            if (const auto* cloud = ON_PointCloud::Cast(o.geometry.get())) {
                const ON_BoundingBox box = cloud->BoundingBox();
                ON_3dPoint corners[8];
                box.GetCorners(corners);
                double x0 = ON_DBL_MAX, y0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y1 = -ON_DBL_MAX;
                bool seen = true;
                for (const ON_3dPoint& c : corners) {
                    const ON_2dPoint s = project(c);
                    if (!std::isfinite(s.x) || !std::isfinite(s.y)) seen = false;
                    x0 = std::min(x0, s.x), x1 = std::max(x1, s.x), y0 = std::min(y0, s.y), y1 = std::max(y1, s.y);
                }
                const double reach = 2 * settings.tolerance;
                if (seen && (cursor.x < x0 - reach || cursor.x > x1 + reach || cursor.y < y0 - reach || cursor.y > y1 + reach)) continue;
                for (int i = 0; i < cloud->m_P.Count(); ++i) add(SnapKind::Point, cloud->m_P[i]);
            }
        }
    }
    if (on(SnapKind::Vertex) && settings.meshObjects)  // SnapToMeshObject off: none (docs/commands/osnap_more.md)
        // Mesh vertices, one per place; a mesh whose box is nowhere near the cursor on screen skipped (a big one has
        // very many).
        for (const Object& o : doc.objects()) {
            if (!usable(o)) continue;
            const auto* m = ON_Mesh::Cast(o.geometry.get());
            if (!m) continue;
            ON_3dPoint corners[8];
            m->BoundingBox().GetCorners(corners);
            double x0 = ON_DBL_MAX, y0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y1 = -ON_DBL_MAX;
            bool seen = true;
            for (const ON_3dPoint& c : corners) {
                const ON_2dPoint sc = project(c);
                if (!std::isfinite(sc.x) || !std::isfinite(sc.y)) seen = false;
                x0 = std::min(x0, sc.x), x1 = std::max(x1, sc.x), y0 = std::min(y0, sc.y), y1 = std::max(y1, sc.y);
            }
            const double reach = 2 * settings.tolerance;
            if (seen && (cursor.x < x0 - reach || cursor.x > x1 + reach || cursor.y < y0 - reach || cursor.y > y1 + reach)) continue;
            const ON_MeshTopology& top = m->Topology();
            for (int i = 0; i < top.m_topv.Count(); ++i) add(SnapKind::Vertex, top.TopVertexPoint(i));
        }
    std::vector<std::vector<ON_Line>> segs;  // per curve; empty for curves without straight segments
    std::vector<std::optional<ON_Arc>> arcs;  // per curve; set for circles and arcs
    // Whether a curve passes near the cursor on screen. Every snap point but a centre lies on its
    // curve(s), so a curve that stays away cannot give one: skip the costly work (intersections,
    // free-form middles) for it. Twice the tolerance, as the nearest point is found numerically.
    std::vector<bool> nearCursor;
    std::vector<double> nearT;  // per curve: the parameter nearest the cursor on screen (free-form curves)
    std::vector<double> nearD;  // per curve: its distance from the cursor on screen
    for (const ON_Curve* c : curves) {
        // Every snap of a curve (its ends, middle, centre, quadrants, the feet and crossings on it) lies in its box: a
        // curve whose box stays away from the cursor on screen gives none (修正 2026-11-24: not searched at all, which
        // made each mouse move take seconds in a big model).
        // Not arcs and other rational curves (circles, ellipses): an arc's centre is outside its box, and they are quick.
        const auto* nc = ON_NurbsCurve::Cast(c);
        const bool mayBeArc = ON_ArcCurve::Cast(c) || (nc && nc->IsRational());
        if (!guideCurves.count(c) && !mayBeArc && !boxNearCursor(c->BoundingBox(), project, cursor, 2 * settings.tolerance)) {
            segs.emplace_back();
            arcs.emplace_back();
            nearCursor.push_back(false);
            nearT.push_back(ON_UNSET_VALUE);
            nearD.push_back(1e300);
            continue;
        }
        segs.push_back(segmentsOf(*c));
        arcs.push_back(arcOf(*c));
        double d = 1e300;  // on screen, from the cursor to the curve
        {
            double tNear = ON_UNSET_VALUE;
            if (!segs.back().empty() && !arcs.back())
                for (const ON_Line& l : segs.back())
                    d = std::min(d, screenDistance(project, cursor, l.PointAt(nearestOnSegment(l, project, cursor))));
            else
                d = screenDistance(project, cursor, c->PointAt(tNear = nearestParameter(*c, project, cursor)));
            nearCursor.push_back(d <= 2 * settings.tolerance);
            nearT.push_back(tNear);
            nearD.push_back(d);
        }
        // A closed polyline (polygon, rectangle) has a centre too, which can be far from it.
        std::optional<ON_3dPoint> centroid;
        if (on(SnapKind::Cen) && !arcs.back()) centroid = polylineCentroid(segs.back(), doc.absoluteTolerance());
        if (centroid) {
            const double dc = screenDistance(project, cursor, *centroid);
            if (nearCursor.back() || dc <= settings.tolerance) {
                // As for a circle: near the centre, or near the outline (counted a little farther).
                exact.push_back({SnapKind::Cen, *centroid, std::min(dc, d + settings.tolerance / 2)});
            }
        }
        // An ellipse: its centre as a circle's (near it, or near the outline), its axis ends as quadrants.
        std::optional<ON_Ellipse> ellipse;
        if (!arcs.back() && (on(SnapKind::Cen) || on(SnapKind::Quad))) ellipse = ellipseOf(*c, doc.absoluteTolerance());
        if (ellipse && on(SnapKind::Cen)) {
            const double dc = screenDistance(project, cursor, ellipse->plane.origin);
            if (nearCursor.back() || dc <= settings.tolerance)
                exact.push_back({SnapKind::Cen, ellipse->plane.origin, std::min(dc, d + settings.tolerance / 2)});
        }
        if (!nearCursor.back() && !arcs.back()) continue;  // (a circle's centre can be far from it)
        if (ellipse && on(SnapKind::Quad)) {
            const ON_Plane& pl = ellipse->plane;
            for (int k = 0; k < 4; ++k) {
                const double r = ellipse->radius[k % 2];
                const ON_3dVector v = (k % 2 == 0 ? pl.xaxis : pl.yaxis) * (k < 2 ? r : -r);
                add(SnapKind::Quad, pl.origin + v);
            }
        }
        if (const auto& arc = arcs.back()) {
            // Circles and arcs: everything exact. A full circle has no end or middle.
            if (!arc->IsCircle()) {
                if (on(SnapKind::End)) {
                    add(SnapKind::End, arc->StartPoint());
                    add(SnapKind::End, arc->EndPoint());
                }
                if (on(SnapKind::Mid)) add(SnapKind::Mid, arc->MidPoint());
            }
            const ON_3dPoint onCurve = c->PointAt(nearestParameter(*c, project, cursor));
            if (on(SnapKind::Cen)) {
                // Near the center, or near the curve itself (counted a little farther, so a
                // quadrant or end point right under the cursor still wins).
                const double d = std::min(screenDistance(project, cursor, arc->Center()),
                                          screenDistance(project, cursor, onCurve) + settings.tolerance / 2);
                exact.push_back({SnapKind::Cen, arc->Center(), d});
            }
            if (on(SnapKind::Quad))
                for (const ON_3dPoint& q : quadrants(*arc)) add(SnapKind::Quad, q);
            if (last && on(SnapKind::Perp))
                for (const ON_3dPoint& q : perpendicularFeet(*arc, *last))
                    if (q.DistanceTo(*last) > doc.absoluteTolerance()) add(SnapKind::Perp, q);
            if (last && on(SnapKind::Tan))
                for (const ON_3dPoint& q : tangentPoints(*arc, *last)) add(SnapKind::Tan, q);
            if (on(SnapKind::Near)) offerNear(onCurve);
            continue;
        }
        const auto& sg = segs.back();
        if (!sg.empty()) {
            // Lines and polylines: every vertex is an end, every segment has a midpoint (not a guide's).
            const bool guide = guideCurves.count(c) != 0 || dimPlain.count(c) != 0;  // no ends or middles of its own
            if (on(SnapKind::End) && !guide) {
                add(SnapKind::End, sg.front().from);
                for (const ON_Line& l : sg) add(SnapKind::End, l.to);
            }
            if (on(SnapKind::Mid) && !guide && !cageNets.count(c))
                for (const ON_Line& l : sg) add(SnapKind::Mid, l.PointAt(0.5));
            if (on(SnapKind::Knot) && !guide)  // card osnap_oneshot: a polyline's knots are its vertices
                for (size_t k = 0; k + 1 < sg.size(); ++k) add(SnapKind::Knot, sg[k].to);
            if (on(SnapKind::Perp) && last) {
                for (const ON_Line& l : sg) {
                    double t = 0;
                    // Only a true foot inside the segment, not at a vertex.
                    if (l.ClosestPointTo(*last, &t) && t > 1e-9 && t < 1 - 1e-9 &&
                        l.PointAt(t).DistanceTo(*last) > doc.absoluteTolerance())
                        add(SnapKind::Perp, l.PointAt(t));
                }
            }
            if (on(SnapKind::Near))
                for (const ON_Line& l : sg) offerNear(l.PointAt(nearestOnSegment(l, project, cursor)));
            continue;
        }
        if (!c->IsClosed()) {  // a closed curve has no ends, and its "middle" is arbitrary
            if (on(SnapKind::End)) {
                add(SnapKind::End, c->PointAtStart());
                add(SnapKind::End, c->PointAtEnd());
            }
            if (on(SnapKind::Mid)) add(SnapKind::Mid, midpoint(*c));
        }
        if (on(SnapKind::Knot)) {
            // card osnap_oneshot (docs/commands/osnap_oneshot.md): the curve's distinct inner knots.
            ON_NurbsCurve nc;
            if (c->GetNurbForm(nc)) {
                const ON_Interval dom = nc.Domain();
                double prev = dom.Min();
                for (int k = nc.Order() - 1; k < nc.CVCount(); ++k) {
                    const double t = nc.Knot(k);
                    if (t <= prev + 1e-12 * (1 + std::abs(prev)) || t >= dom.Max() - 1e-12 * (1 + std::abs(t))) continue;
                    prev = t;
                    add(SnapKind::Knot, nc.PointAt(t));
                }
            }
        }
        if (on(SnapKind::Perp) && last) {
            {
                const double t = dn::closestParameter(*c, *last);
                const ON_3dPoint foot = c->PointAt(t);
                // Only a true foot of the perpendicular, not a clamped end point.
                const ON_3dVector tangent = c->TangentAt(t);
                if (std::abs((foot - *last) * tangent) <= 1e-9 * (1 + foot.DistanceTo(*last)) &&
                    foot.DistanceTo(*last) > doc.absoluteTolerance())
                    add(SnapKind::Perp, foot);
            }
        }
        if (on(SnapKind::Near)) offerNear(c->PointAt(nearestParameter(*c, project, cursor)));
    }
    if (on(SnapKind::Int)) {
        // Crossings among the curves nearest the cursor only: in a dense model dozens pass within reach of any point,
        // and every pair of them was searched (修正 2026-11-24, the user's model of 163 pipes: seconds a mouse move).
        {
            std::vector<size_t> near;
            for (size_t i = 0; i < curves.size(); ++i)
                if (nearCursor[i]) near.push_back(i);
            constexpr size_t kMost = 16;
            if (near.size() > kMost) {
                std::nth_element(near.begin(), near.begin() + kMost, near.end(), [&](size_t a, size_t b) { return nearD[a] < nearD[b]; });
                for (size_t k = kMost; k < near.size(); ++k) nearCursor[near[k]] = false;
            }
        }
        for (size_t i = 0; i < curves.size(); ++i) {
            if (!nearCursor[i]) continue;
            // A polyline crossing itself: non-adjacent segments of the same curve.
            for (size_t a = 0; a < segs[i].size(); ++a)
                for (size_t b = a + 2; b < segs[i].size(); ++b)
                    if (auto p = segmentIntersection(segs[i][a], segs[i][b])) add(SnapKind::Int, *p);
            for (size_t j = i + 1; j < curves.size(); ++j) {
                if (!nearCursor[j]) continue;
                if (!cageNets.empty() && sameCage(curves[i], curves[j])) continue;
                const bool ofDim = dimLines.count(curves[i]) || dimLines.count(curves[j]);  // true crossings only
                // Exact intersections involving circles and arcs.
                if (arcs[i] || arcs[j]) {
                    std::vector<ON_3dPoint> pts;
                    if (arcs[i] && arcs[j]) {
                        for (const ON_3dPoint& p : circleCircle(*arcs[i], *arcs[j]))
                            if (onArc(*arcs[i], p) && onArc(*arcs[j], p)) pts.push_back(p);
                    } else {
                        const ON_Arc& arc = arcs[i] ? *arcs[i] : *arcs[j];
                        for (const ON_Line& l : arcs[i] ? segs[j] : segs[i])
                            for (const auto& [t, p] : lineCircle(l, arc))
                                if (t >= -1e-12 && t <= 1 + 1e-12 && onArc(arc, p)) pts.push_back(p);
                    }
                    for (const ON_3dPoint& p : pts) add(SnapKind::Int, p);
                    if (!pts.empty()) continue;
                }
                if (!segs[i].empty() && !segs[j].empty()) {
                    // Exact 3D intersections between straight segments.
                    bool any = false;
                    for (const ON_Line& a : segs[i])
                        for (const ON_Line& b : segs[j])
                            if (auto p = segmentIntersection(a, b)) {
                                add(SnapKind::Int, *p);
                                any = true;
                            }
                    if (any) continue;
                }
                if (ofDim) continue;
                // A long free-form curve (a dense fitted edge) only round the part under the cursor: crossings anywhere
                // else are no snap, and the whole of two such curves takes seconds (修正 2026-11-24).
                const auto pi = pieceNear(*curves[i], nearT[i]), pj = pieceNear(*curves[j], nearT[j]);
                const ON_Curve* ci = pi ? pi.get() : curves[i];
                const ON_Curve* cj = pj ? pj.get() : curves[j];
                if (pi || pj) {  // pieces apart in space cannot cross (an apparent crossing is looked for below all the same)
                    ON_BoundingBox both;
                    ON_BoundingBox bi = ci->BoundingBox(), bj = cj->BoundingBox();
                    const double grow = doc.absoluteTolerance();
                    bi.m_min -= ON_3dVector(grow, grow, grow), bi.m_max += ON_3dVector(grow, grow, grow);
                    if (!both.Intersection(bi, bj)) {
                        addIntersections(*ci, *cj, project, cursor, exact);
                        continue;
                    }
                }
                if ((!arcs[i] && segs[i].empty()) || (!arcs[j] && segs[j].empty())) {
                    // A free-form curve is involved: true 3D intersections, numerically.
                    const auto hits = intersectCurves(*ci, *cj, doc.absoluteTolerance());
                    for (const CurveHit& h : hits) add(SnapKind::Int, h.point);
                    if (!hits.empty()) continue;
                }
                addIntersections(*ci, *cj, project, cursor, exact);  // apparent, in this view
            }
        }
    }

    const Candidate* best = nullptr;
    for (const Candidate& c : exact)
        if (c.distance <= settings.tolerance && (!best || c.distance < best->distance)) best = &c;
    if (best) return {best->kind, best->point};
    if (nearest && nearest->distance <= settings.tolerance) return {SnapKind::Near, nearest->point};
    return {};
}

}  // namespace dn
