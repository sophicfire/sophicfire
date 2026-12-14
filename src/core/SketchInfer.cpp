// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch drawing's inference (docs/commands/sketch_draw_infer.md); see SketchInfer.h.

#include "core/SketchInfer.h"

#include <algorithm>
#include <functional>
#include <cctype>
#include <cmath>
#include <map>

#include "core/Command.h"
#include "core/Document.h"
#include "core/SketchModel.h"

namespace dn {

namespace {

const ON_Color kRed(220, 40, 40), kGreen(40, 170, 60), kBlue(40, 90, 230);
const ON_Color kCyan(0, 175, 200), kYellow(225, 180, 0), kPurple(140, 60, 210), kMagenta(225, 0, 150);

const ON_3dVector& worldAxis(int a) { return a == 0 ? ON_3dVector::XAxis : a == 1 ? ON_3dVector::YAxis : ON_3dVector::ZAxis; }
// 0..2 the world axes; 3 an extra direction along an edge, 4 one square to an edge (InferDirection).
ON_Color axisColor(int a) { return a == 0 ? kRed : a == 1 ? kGreen : a == 2 ? kBlue : a == 3 ? kPurple : kMagenta; }
InferKind axisKind(int a)
{
    return a == 0 ? InferKind::AxisX : a == 1 ? InferKind::AxisY : a == 2 ? InferKind::AxisZ : a == 3 ? InferKind::Parallel : InferKind::Perpendicular;
}

struct Cand {
    ON_3dPoint p;
    InferKind kind;
    std::uint64_t object;
};
struct Seg {
    ON_Line line;
    std::uint64_t object;
};

// Everything shown that a point may be drawn to.
struct Scene {
    std::vector<Cand> points;
    std::vector<Seg> segs;
    ON_BoundingBox box;
};

void addCurve(Scene& s, const ON_Curve& c, std::uint64_t id)
{
    ON_SimpleArray<ON_3dPoint> pts;
    ON_Polyline pl;
    if (c.IsPolyline(&pts) >= 2) {
        for (int i = 0; i < pts.Count(); ++i) s.points.push_back({pts[i], InferKind::Endpoint, id});
        for (int i = 0; i + 1 < pts.Count(); ++i) {
            s.segs.push_back({ON_Line(pts[i], pts[i + 1]), id});
            s.points.push_back({0.5 * (pts[i] + pts[i + 1]), InferKind::Midpoint, id});
        }
        return;
    }
    const ON_Interval d = c.Domain();
    s.points.push_back({c.PointAtStart(), InferKind::Endpoint, id});
    if (!c.IsClosed()) s.points.push_back({c.PointAtEnd(), InferKind::Endpoint, id});
    s.points.push_back({c.PointAt(d.Mid()), InferKind::Midpoint, id});
    ON_Arc arc;
    if (c.IsArc(nullptr, &arc)) s.points.push_back({arc.Center(), InferKind::Center, id});
    const int n = 24;
    ON_3dPoint prev = c.PointAtStart();
    for (int i = 1; i <= n; ++i) {
        const ON_3dPoint q = c.PointAt(d.ParameterAt(double(i) / n));
        s.segs.push_back({ON_Line(prev, q), id});
        prev = q;
    }
}

Scene gather(const Document& doc)
{
    Scene s;
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !doc.isVisible(o)) continue;
        if (isSketchObject(o)) {
            auto m = sketchModelOf(doc, o.id);
            if (!m) continue;
            for (const auto& v : m->vertices())
                if (v.alive) s.points.push_back({v.p, InferKind::Endpoint, o.id});
            // A circle's centre (its pieces closed round): the middle of its points.
            std::map<int, std::pair<ON_3dPoint, int>> curves;
            for (const auto& e : m->edges()) {
                if (!e.alive) continue;
                const ON_3dPoint a = m->point(e.v[0]), b = m->point(e.v[1]);
                if (e.curve >= 0) {
                    auto& [sum, n] = curves[e.curve];
                    sum = n ? sum + a : a;
                    ++n;
                }
                if (e.soft || e.hidden) continue;
                s.segs.push_back({ON_Line(a, b), o.id});
                if (e.curve < 0) s.points.push_back({0.5 * (a + b), InferKind::Midpoint, o.id});
            }
            for (const auto& [id, sn] : curves)
                if (sn.second >= 6) s.points.push_back({sn.first / double(sn.second), InferKind::Center, o.id});
            for (int f = 0; f < int(m->faces().size()); ++f)
                if (m->faces()[size_t(f)].alive) s.points.push_back({m->faceCenter(f), InferKind::Center, o.id});
            continue;
        }
        const ON_Geometry* g = o.geometry.get();
        if (const auto* b = ON_Brep::Cast(g)) {
            if (b->m_V.Count() > 20000) continue;
            for (int i = 0; i < b->m_V.Count(); ++i) s.points.push_back({b->m_V[i].point, InferKind::Endpoint, o.id});
            for (int i = 0; i < b->m_E.Count(); ++i) {
                const ON_BrepEdge& e = b->m_E[i];
                if (e.IsLinear()) {
                    s.segs.push_back({ON_Line(e.PointAtStart(), e.PointAtEnd()), o.id});
                    s.points.push_back({e.PointAt(e.Domain().Mid()), InferKind::Midpoint, o.id});
                } else {
                    addCurve(s, e, o.id);
                }
            }
        } else if (const auto* c = ON_Curve::Cast(g)) {
            addCurve(s, *c, o.id);
        } else if (const auto* p = ON_Point::Cast(g)) {
            s.points.push_back({p->point, InferKind::Endpoint, o.id});
        }
    }
    for (const Cand& c : s.points) s.box.Set(c.p, s.box.IsValid());
    return s;
}

// The two closest points of two infinite lines (false when parallel).
bool closestLines(const ON_Line& a, const ON_Line& b, double& ta, double& tb)
{
    return ON_Intersect(a, b, &ta, &tb);
}

}  // namespace

const char* inferName(InferKind k)
{
    switch (k) {
    case InferKind::None: return "";
    case InferKind::Endpoint: return "Endpoint";
    case InferKind::Midpoint: return "Midpoint";
    case InferKind::Center: return "Center";
    case InferKind::OnEdge: return "On Edge";
    case InferKind::OnFace: return "On Face";
    case InferKind::AxisX: return "On Red Axis";
    case InferKind::AxisY: return "On Green Axis";
    case InferKind::AxisZ: return "On Blue Axis";
    case InferKind::Parallel: return "Parallel to Edge";
    case InferKind::Perpendicular: return "Perpendicular to Edge";
    }
    return "";
}

int inferShape(InferKind k)
{
    switch (k) {
    case InferKind::Midpoint: return 1;
    case InferKind::OnEdge: return 2;
    case InferKind::OnFace: return 3;
    case InferKind::Center: return 4;
    default: return 0;
    }
}

ON_Color inferColor(InferKind k)
{
    switch (k) {
    case InferKind::Endpoint: return kGreen;
    case InferKind::Midpoint: return kCyan;
    case InferKind::OnEdge: return kRed;
    case InferKind::OnFace: return kBlue;
    case InferKind::Center: return kYellow;
    case InferKind::AxisX: return kRed;
    case InferKind::AxisY: return kGreen;
    case InferKind::AxisZ: return kBlue;
    case InferKind::Parallel: return kPurple;
    case InferKind::Perpendicular: return kMagenta;
    default: return ON_Color(20, 20, 20);
    }
}

ON_3dPoint closestOnLineToRay(const ON_Line& line, const ON_Line& ray)
{
    double a = 0, b = 0;
    if (!closestLines(line, ray, a, b)) return line.from;
    return line.PointAt(a);
}

ON_3dPoint ontoPlane(const ON_Plane& plane, const ON_3dPoint& cursor, const std::optional<ON_Line>& ray)
{
    if (ray) {
        ON_3dVector d = ray->Direction();
        d.Unitize();
        if (std::abs(d * plane.zaxis) > 1e-4) {
            double t = 0;
            if (ON_Intersect(*ray, plane, &t)) return ray->PointAt(t);
        }
    }
    return plane.ClosestPointTo(cursor);
}

ON_Plane sketchDrawingPlane(const ON_3dPoint& at, const ON_3dVector& normal)
{
    ON_3dVector n = normal;
    n.Unitize();
    ON_3dVector x = std::abs(n.z) > 0.999 ? ON_3dVector::XAxis : ON_CrossProduct(ON_3dVector::ZAxis, n);
    x = x - (x * n) * n;
    x.Unitize();
    ON_3dVector y = ON_CrossProduct(n, x);
    y.Unitize();
    ON_Plane pl(at, x, y);
    pl.zaxis = n;
    pl.UpdateEquation();
    return pl;
}

bool sketchFacePlane(const Document& doc, std::uint64_t id, int face, ON_Plane& out)
{
    const Object* o = doc.find(id);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b || face < 0 || face >= b->m_F.Count()) return false;
    const ON_Surface* s = b->m_F[face].SurfaceOf();
    if (!s || !s->IsPlanar(&out, doc.absoluteTolerance())) return false;
    if (b->m_F[face].m_bRev) out.Flip();
    return true;
}

int sketchAxisPlane(const ON_3dVector& normal)
{
    ON_3dVector n = normal;
    if (!n.Unitize()) return 0;
    const double c = std::cos(ON_PI / 180.0);
    if (std::abs(n.z) >= c) return 1;
    if (std::abs(n.y) >= c) return 2;
    if (std::abs(n.x) >= c) return 3;
    return 0;
}

ON_Color sketchAxisPlaneColor(int axisPlane)
{
    switch (axisPlane) {
    case 1: return ON_Color(215, 190, 40);   // red and green
    case 2: return ON_Color(175, 70, 185);   // red and blue
    case 3: return ON_Color(40, 160, 175);   // green and blue
    default: return ON_Color(150, 150, 150);
    }
}

InferResult sketchInfer(const Document& doc, const InferQuery& q)
{
    InferResult out;
    if (!q.cursor.IsValid()) return out;
    const Scene scene = gather(doc);
    ON_BoundingBox box = scene.box;
    box.Set(q.cursor, box.IsValid());
    const double fallback = std::max(box.IsValid() ? box.Diagonal().Length() : 0.0, 10.0) / 200.0;
    auto pix = [&](const ON_3dPoint& p) {
        const double s = q.pixelSize ? q.pixelSize(p) : 0;
        return s > 0 && std::isfinite(s) ? s : fallback;
    };
    const double tol = doc.absoluteTolerance();
    // The point under the cursor at a candidate's depth, and its distance from the candidate in pixels.
    auto rayGap = [&](const ON_3dPoint& p) {
        if (!q.ray) return p.DistanceTo(q.cursor) / pix(p);
        const ON_3dPoint r = q.ray->ClosestPointTo(p);
        return p.DistanceTo(r) / pix(p);
    };
    // Behind the face under the cursor: not seen, not taken.
    auto hidden = [&](const ON_3dPoint& p) {
        if (!q.ray || !q.face) return false;
        ON_3dVector d = q.ray->Direction();
        d.Unitize();
        return (p - q.ray->from) * d > (q.cursor - q.ray->from) * d + std::max(10 * tol, 3 * pix(p));
    };
    auto inPlane = [&](const ON_3dPoint& p) { return q.plane ? q.plane->ClosestPointTo(p) : p; };
    // The cursor itself (on the plane drawn in, when there is one).
    const ON_3dPoint base = q.plane ? ontoPlane(*q.plane, q.cursor, q.ray) : q.cursor;
    // The point of a line under the cursor.
    auto onLine = [&](const ON_Line& l) {
        return q.ray ? closestOnLineToRay(l, *q.ray) : l.ClosestPointTo(base);
    };

    // ---- Shift: the inference kept.
    if (q.lock && q.lock->kind != InferKind::None) {
        InferResult r = *q.lock;
        r.locked = true;
        switch (r.kind) {
        case InferKind::Endpoint:
        case InferKind::Midpoint:
        case InferKind::Center: return r;
        case InferKind::OnEdge:
            if (r.edge) r.point = inPlane(onLine(*r.edge));
            return r;
        case InferKind::OnFace:
            if (r.plane) r.point = ontoPlane(*r.plane, q.cursor, q.ray);
            return r;
        default:
            if (r.line && q.from) {
                ON_Line l = *r.line;
                const ON_3dVector d = l.Direction();
                l = ON_Line(*q.from, *q.from + d);
                r.line = l;
                r.point = onLine(l);
            }
            return r;
        }
    }

    // ---- the directions inferred along: the world axes (those in the plane drawn in), then the extra ones not already
    // among them (code 3 along an edge, 4 square to one)
    struct Dir {
        ON_3dVector d;
        int code;
        const InferDirection* extra;
    };
    std::vector<Dir> dirs;
    for (int a = 0; a < 3; ++a) {
        const ON_3dVector& d = worldAxis(a);
        if (q.plane && std::abs(d * q.plane->zaxis) > 1e-6) continue;  // not in the plane drawn in
        dirs.push_back({d, a, nullptr});
    }
    for (const InferDirection& e : q.directions) {
        ON_3dVector d = e.dir;
        if (q.plane) d = d - (d * q.plane->zaxis) * q.plane->zaxis;
        if (!d.Unitize()) continue;
        bool known = false;
        for (const Dir& x : dirs)
            if (std::abs(x.d * d) > std::cos(0.25 * ON_PI / 180.0)) known = true;
        if (!known) dirs.push_back({d, e.perpendicular ? 4 : 3, &e});
    }
    auto edgeOfCode = [&](const InferDirection* e, InferResult& r) {
        if (e && e->edge) r.edge = e->edge;
    };

    // ---- an axis from the last point (an arrow key locks one)
    struct AxisHit {
        int axis = -1;
        ON_3dPoint p;
        double gap = 1e300;
        ON_Line line;
        const InferDirection* extra = nullptr;
    };
    AxisHit ax;
    if (q.from) {
        for (const Dir& dir : dirs) {
            if (q.lockAxis >= 0 && dir.code != q.lockAxis) continue;
            const ON_Line l(*q.from, *q.from + dir.d);
            const ON_3dPoint p = onLine(l);
            const double gap = rayGap(p);
            if (q.lockAxis < 0 && (gap > 10 || p.DistanceTo(*q.from) < 3 * pix(p))) continue;
            if (gap < ax.gap) ax = {dir.code, p, gap, l, dir.extra};
        }
    }
    const bool axisLocked = q.lockAxis >= 0 && ax.axis >= 0;
    auto withAxis = [&](InferResult r) {
        if (ax.axis >= 0) {
            r.axis = ax.axis;
            r.line = ON_Line(*q.from, r.point);
            if (!r.edge) edgeOfCode(ax.extra, r);
        }
        return r;
    };

    // ---- a point near the cursor (endpoint, then midpoint, then centre)
    for (InferKind k : {InferKind::Endpoint, InferKind::Midpoint, InferKind::Center}) {
        const Cand* best = nullptr;
        double bestGap = 8;
        auto offer = [&](const Cand& c) {
            if (c.kind != k || hidden(c.p)) return;
            const double gap = rayGap(c.p);
            if (gap < bestGap) bestGap = gap, best = &c;
        };
        for (const Cand& c : scene.points) offer(c);
        const std::vector<Cand> own = [&] {
            std::vector<Cand> v;
            for (const auto& p : q.own) v.push_back({p, InferKind::Endpoint, 0});
            return v;
        }();
        for (const Cand& c : own) offer(c);
        if (!best) continue;
        if (axisLocked) {
            // Along the locked axis, level with the point.
            out.point = ax.line.ClosestPointTo(best->p);
            out.kind = axisKind(ax.axis);
            out.locked = true;
            return withAxis(out);
        }
        out.point = inPlane(best->p);
        out.kind = k;
        out.object = best->object;
        return out;
    }

    // ---- extensions: along an axis from a remembered point (one drawn earlier, or hovered over)
    struct Guide {
        ON_Line line;  // from the remembered point
        int axis;
        const InferDirection* extra;
    };
    std::vector<Guide> guides;
    for (const ON_3dPoint& t : q.tracked) {
        if (q.from && t.DistanceTo(*q.from) <= tol) continue;  // the last point has its own axes
        for (const Dir& dir : dirs) guides.push_back({ON_Line(t, t + dir.d), dir.code, dir.extra});
    }
    // Where an axis from the last point meets an extension: the corner that closes a shape.
    if (ax.axis >= 0 && !guides.empty()) {
        double bestGap = 10;
        InferResult best;
        ON_3dVector axd = ax.line.Direction();
        axd.Unitize();
        for (const Guide& g : guides) {
            ON_3dVector gd = g.line.Direction();
            gd.Unitize();
            if (std::abs(gd * axd) > 1 - 1e-9) continue;  // parallel: they do not meet
            double a = 0, b = 0;
            if (!closestLines(ax.line, g.line, a, b)) continue;
            const ON_3dPoint p = ax.line.PointAt(a);
            if (p.DistanceTo(g.line.PointAt(b)) > std::max(10 * tol, pix(p) * 0.5)) continue;  // they do not meet
            if (p.DistanceTo(*q.from) < 3 * pix(p)) continue;
            const double gap = rayGap(p);
            if (gap < bestGap) {
                bestGap = gap;
                best.point = p;
                best.kind = axisKind(ax.axis);
                best.axis = ax.axis;
                best.line = ON_Line(*q.from, p);
                best.guide = ON_Line(g.line.from, p);
                best.guideAxis = g.axis;
                best.locked = axisLocked;
                best.edge.reset();
                edgeOfCode(ax.extra, best);
            }
        }
        if (best) return best;
    }

    // ---- where two extensions from different remembered points cross (level with one corner, in line with another)
    if (q.guideCrossings && guides.size() >= 2) {
        std::vector<const Guide*> close;  // only those passing near the cursor: a few pairs, however many points
        for (const Guide& g : guides)
            if (rayGap(onLine(g.line)) <= 10) close.push_back(&g);
        double bestGap = 10;
        InferResult best;
        for (size_t i = 0; i < close.size(); ++i)
            for (size_t j = i + 1; j < close.size(); ++j) {
                const Guide &g = *close[i], &h = *close[j];
                if (g.line.from.DistanceTo(h.line.from) <= tol) continue;  // from one point: that point itself
                ON_3dVector gd = g.line.Direction(), hd = h.line.Direction();
                gd.Unitize(), hd.Unitize();
                if (std::abs(gd * hd) > 1 - 1e-9) continue;
                double a = 0, b = 0;
                if (!closestLines(g.line, h.line, a, b)) continue;
                const ON_3dPoint p = g.line.PointAt(a);
                if (p.DistanceTo(h.line.PointAt(b)) > std::max(10 * tol, pix(p) * 0.5)) continue;
                if (p.DistanceTo(g.line.from) < 3 * pix(p) || p.DistanceTo(h.line.from) < 3 * pix(p)) continue;
                const double gap = rayGap(p);
                if (gap < bestGap) {
                    bestGap = gap;
                    best = InferResult{};
                    best.point = inPlane(p);
                    best.kind = axisKind(g.axis);
                    best.guide = ON_Line(g.line.from, best.point);
                    best.guideAxis = g.axis;
                    best.guide2 = ON_Line(h.line.from, best.point);
                    best.guideAxis2 = h.axis;
                }
            }
        if (best) return best;
    }

    // ---- the nearest edge under the cursor
    const Seg* edge = nullptr;
    ON_3dPoint edgeAt;
    {
        double bestGap = 6;
        for (const Seg& s : scene.segs) {
            ON_3dPoint p;
            if (q.ray) {
                double a = 0, b = 0;
                if (closestLines(s.line, *q.ray, a, b)) p = s.line.PointAt(std::clamp(a, 0.0, 1.0));
                else p = s.line.ClosestPointTo(q.ray->from);
            } else {
                p = s.line.ClosestPointTo(base);
            }
            if (hidden(p)) continue;
            const double gap = rayGap(p);
            if (gap < bestGap) bestGap = gap, edge = &s, edgeAt = p;
        }
    }

    if (ax.axis >= 0) {
        out.point = ax.p;
        out.kind = axisKind(ax.axis);
        out.locked = axisLocked;
        edgeOfCode(ax.extra, out);
        // Where the axis meets the edge under the cursor: on both.
        if (edge) {
            double a = 0, b = 0;
            if (closestLines(ax.line, edge->line, a, b) && b >= -1e-9 && b <= 1 + 1e-9 &&
                ax.line.PointAt(a).DistanceTo(edge->line.PointAt(b)) <= std::max(10 * tol, 2 * pix(edgeAt))) {
                out.point = ax.line.PointAt(a);
                out.kind = InferKind::OnEdge;
                out.edge = edge->line;
                out.object = edge->object;
            }
        }
        return withAxis(out);
    }
    if (edge) {
        out.point = inPlane(edgeAt);
        out.kind = InferKind::OnEdge;
        out.edge = edge->line;
        out.object = edge->object;
        return out;
    }

    // ---- on an extension alone (no axis from the last point near)
    {
        double bestGap = 8;
        InferResult best;
        for (const Guide& g : guides) {
            const ON_3dPoint p = onLine(g.line);
            if (p.DistanceTo(g.line.from) < 3 * pix(p)) continue;
            const double gap = rayGap(p);
            if (gap < bestGap) {
                bestGap = gap;
                best.point = inPlane(p);
                best.kind = axisKind(g.axis);
                best.guide = ON_Line(g.line.from, best.point);
                best.guideAxis = g.axis;
                best.edge.reset();
                edgeOfCode(g.extra, best);
            }
        }
        if (best) return best;
    }

    // ---- parallel to an edge of the object drawn on, perpendicular to one at the last point
    if (q.from) {
        const std::uint64_t at = sketchObjectAt(doc, *q.from);
        ON_3dVector normal = q.plane ? q.plane->zaxis : ON_3dVector::ZAxis;
        if (!q.plane && at) {
            if (auto m = sketchModelOf(doc, at)) {
                const int f = m->faceAt(*q.from);
                if (f >= 0) normal = m->faces()[size_t(f)].normal;
            }
        }
        double bestGap = 6;
        InferResult best;
        for (const Seg& s : scene.segs) {
            if (!at || s.object != at) continue;
            ON_3dVector u = s.line.Direction();
            if (!u.Unitize()) continue;
            const bool touches = s.line.from.DistanceTo(*q.from) <= tol || s.line.to.DistanceTo(*q.from) <= tol;
            for (int kind = 0; kind < 2; ++kind) {
                ON_3dVector d = kind == 0 ? u : ON_CrossProduct(normal, u);
                if (kind == 0 && touches) continue;       // along the edge itself: it is an edge
                if (kind == 1 && !touches) continue;      // perpendicular only to the edges at the last point
                if (!d.Unitize()) continue;
                if (q.plane && std::abs(d * q.plane->zaxis) > 1e-6) continue;
                // A world axis already says it.
                bool isAxis = false;
                for (int a = 0; a < 3; ++a)
                    if (std::abs(std::abs(d * worldAxis(a)) - 1) < 1e-9) isAxis = true;
                if (isAxis) continue;
                const ON_Line l(*q.from, *q.from + d);
                const ON_3dPoint p = onLine(l);
                if (p.DistanceTo(*q.from) < 3 * pix(p)) continue;
                const double gap = rayGap(p);
                if (gap < bestGap) {
                    bestGap = gap;
                    best.point = p;
                    best.kind = kind == 0 ? InferKind::Parallel : InferKind::Perpendicular;
                    best.line = ON_Line(*q.from, p);
                    best.edge = s.line;
                    best.object = at;
                }
            }
        }
        if (best) return best;
    }

    // ---- on the face under the cursor
    out.point = base;
    if (q.face) {
        ON_Plane pl;
        if (sketchFacePlane(doc, q.face->first, q.face->second, pl)) {
            out.kind = InferKind::OnFace;
            out.plane = pl;
        }
        out.object = q.face->first;
        out.face = q.face->second;
    }
    return out;
}

void addSketchCue(Preview& pv, const Document& doc, const CommandContext& ctx, const InferResult& r,
                  const std::optional<ON_3dPoint>& from, const std::string& dimension)
{
    Preview::SketchCue cue;
    cue.cursor = r.point;
    cue.dimension = dimension;
    if (r.kind != InferKind::None && r.kind != InferKind::AxisX && r.kind != InferKind::AxisY && r.kind != InferKind::AxisZ &&
        r.kind != InferKind::Parallel && r.kind != InferKind::Perpendicular)
        cue.marks.push_back({r.point, inferShape(r.kind), inferColor(r.kind), inferName(r.kind)});
    else if (r.kind != InferKind::None)
        cue.marks.push_back({r.point, -1, inferColor(r.kind), r.guide2 ? "Where Guides Cross" : inferName(r.kind)});  // a name only
    if (r.axis >= 0 && from) {
        // The axis drawn through the last point, a little past the cursor both ways.
        ON_3dVector d = r.point - *from;
        const double len = d.Length();
        if (len > 0) {
            d.Unitize();
            cue.lines.push_back({{*from - 0.25 * len * d, r.point + 0.25 * len * d}, axisColor(r.axis), true});
        }
    }
    if (r.guide && r.guideAxis >= 0) {
        // The extension from the remembered point, dotted in its axis's colour, with a small dot at that point.
        cue.lines.push_back({{r.guide->from, r.guide->to}, axisColor(r.guideAxis), true});
        cue.marks.push_back({r.guide->from, 0, axisColor(r.guideAxis), {}});
    }
    if (r.guide2 && r.guideAxis2 >= 0) {
        cue.lines.push_back({{r.guide2->from, r.guide2->to}, axisColor(r.guideAxis2), true});
        cue.marks.push_back({r.guide2->from, 0, axisColor(r.guideAxis2), {}});
        cue.marks.push_back({r.point, 0, ON_Color(20, 20, 20), {}});
    }
    if ((r.kind == InferKind::Parallel || r.kind == InferKind::Perpendicular) && r.edge) {
        cue.lines.push_back({{r.edge->from, r.edge->to}, inferColor(r.kind), false});
        if (from && r.axis < 0 && !r.guide) cue.lines.push_back({{*from, r.point}, inferColor(r.kind), true});
    }
    if (r.kind == InferKind::OnEdge && r.edge) cue.lines.push_back({{r.edge->from, r.edge->to}, inferColor(r.kind), false});
    // The face under the cursor (or the ground): which world plane it lies in, and that face tinted.
    ON_Plane pl = ctx.cplane;
    const std::optional<std::pair<std::uint64_t, int>> face =
        r.face >= 0 ? std::optional(std::make_pair(r.object, r.face)) : ctx.faceUnderCursor;
    bool onFace = false;
    if (face) onFace = sketchFacePlane(doc, face->first, face->second, pl);
    cue.axisPlane = sketchAxisPlane(pl.zaxis);
    if (onFace && cue.axisPlane) {
        if (const Object* o = doc.find(face->first); o && isSketchObject(*o)) {
            if (auto m = sketchModelOf(doc, face->first)) {
                const int f = m->faceForBrepFace(face->second);
                if (f >= 0)
                    for (const auto& loop : m->faceLoops(f)) {
                        PreviewPolyline pts;
                        for (int v : loop) pts.push_back(m->point(v));
                        cue.tint.push_back(std::move(pts));
                    }
            }
        } else if (const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr) {
            const ON_BrepFace& f = b->m_F[face->second];
            for (int li = 0; li < f.LoopCount(); ++li) {
                const ON_BrepLoop* loop = f.Loop(li);
                PreviewPolyline pts;
                for (int ti = 0; loop && ti < loop->TrimCount(); ++ti) {
                    const ON_BrepTrim* t = loop->Trim(ti);
                    const ON_BrepEdge* e = t ? t->Edge() : nullptr;
                    if (!e) continue;
                    const ON_Interval d = e->Domain();
                    const int n = e->IsLinear() ? 1 : 12;
                    for (int k = 0; k < n; ++k) {
                        const double s = double(k) / n;
                        pts.push_back(e->PointAt(d.ParameterAt(t->m_bRev3d ? 1 - s : s)));
                    }
                }
                if (pts.size() >= 3) cue.tint.push_back(std::move(pts));
            }
        }
    }
    pv.sketch = std::move(cue);
}

std::uint64_t sketchTargetFor(const Document& doc, const std::vector<ON_3dPoint>& pts, bool closed)
{
    for (const auto& p : pts)
        if (const auto id = sketchObjectAt(doc, p)) return id;
    const double tol = doc.absoluteTolerance();
    const size_t n = pts.size();
    for (const Object& o : doc.objects()) {
        // Groups keep to themselves (docs/commands/sketch_groups_paint.md), as in sketchObjectAt.
        if (!isSketchObject(o) || !doc.isVisible(o) || isSketchGroup(o)) continue;
        auto m = sketchModelOf(doc, o.id);
        if (!m) continue;
        for (const auto& e : m->edges()) {
            if (!e.alive) continue;
            const ON_Line el(m->point(e.v[0]), m->point(e.v[1]));
            for (size_t i = 0; i + 1 < n + (closed ? 1 : 0); ++i) {
                const ON_Line sl(pts[i], pts[(i + 1) % n]);
                double a = 0, b = 0;
                if (!ON_Intersect(el, sl, &a, &b)) continue;
                if (a < -1e-9 || a > 1 + 1e-9 || b < -1e-9 || b > 1 + 1e-9) continue;
                if (el.PointAt(a).DistanceTo(sl.PointAt(b)) <= tol) return o.id;
            }
        }
    }
    return 0;
}

std::optional<int> parseSides(const std::string& text)
{
    if (text.size() < 2 || (text.back() != 's' && text.back() != 'S')) return std::nullopt;
    int n = 0;
    for (size_t i = 0; i + 1 < text.size(); ++i) {
        if (!std::isdigit((unsigned char)text[i])) return std::nullopt;
        n = n * 10 + (text[i] - '0');
        if (n > 1000) return std::nullopt;
    }
    return n >= 3 ? std::optional<int>(n) : std::nullopt;
}

bool SketchInferState::typed(const std::string& text)
{
    std::string t = text;
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    int a = -2;
    if (t == "lockx") a = 0;
    else if (t == "locky") a = 1;
    else if (t == "lockz") a = 2;
    else if (t == "lockoff") a = -1;
    if (a == -2) return false;
    m_axis = (a >= 0 && m_axis == a) ? -1 : a;
    m_lock.reset();
    return true;
}

InferResult SketchInferState::infer(const Document& doc, const CommandContext& ctx, const ON_3dPoint& cursor,
                                    const std::optional<ON_3dPoint>& from, const std::vector<ON_3dPoint>& own,
                                    const std::optional<ON_Plane>& plane,
                                    std::optional<std::optional<std::pair<std::uint64_t, int>>> face,
                                    const InferExtras* extras) const
{
    InferQuery q;
    q.cursor = cursor;
    q.ray = ctx.cursorRay;
    q.pixelSize = ctx.pixelSize;
    q.face = face ? *face : ctx.faceUnderCursor;
    q.from = from;
    q.own = own;
    q.lockAxis = m_axis;
    q.plane = plane;
    q.tracked = own;
    for (const ON_3dPoint& t : m_tracked) q.tracked.push_back(t);
    if (extras) {
        q.tracked.insert(q.tracked.end(), extras->tracked.begin(), extras->tracked.end());
        q.directions = extras->directions;
        q.guideCrossings = true;
    }
    // Shift held: the inference shown when it went down stays (an axis only from the same last point).
    const bool held = ctx.lockHeld && ctx.lockHeld();
    if (!held) m_lock.reset();
    else if (!m_lock && m_last.kind != InferKind::None) m_lock = m_last;
    q.lock = m_lock;
    m_last = sketchInfer(doc, q);
    // A point the cursor rests on is remembered (the last three), so lines can be drawn level with it later.
    if (m_last.kind == InferKind::Endpoint || m_last.kind == InferKind::Midpoint || m_last.kind == InferKind::Center) {
        const double tol = doc.absoluteTolerance();
        std::erase_if(m_tracked, [&](const ON_3dPoint& t) { return t.DistanceTo(m_last.point) <= tol; });
        m_tracked.push_back(m_last.point);
        if (m_tracked.size() > 3) m_tracked.erase(m_tracked.begin());
    }
    return m_last;
}

// ---------------------------------------------------------------- SmartTrack (docs/commands/osnap_more.md)

TrackResult smartTrack(const std::vector<TrackPoint>& tracked, const TrackQuery& q)
{
    TrackResult out;
    if (tracked.empty() || !q.cursor.IsValid()) return out;
    auto pix = [&](const ON_3dPoint& p) {
        const double s = q.pixelSize ? q.pixelSize(p) : 0;
        return s > 0 && std::isfinite(s) ? s : 0.01;
    };
    auto gapOf = [&](const ON_3dPoint& p) {  // from the cursor, in pixels
        if (!q.ray) return p.DistanceTo(q.cursor) / pix(p);
        return p.DistanceTo(q.ray->ClosestPointTo(p)) / pix(p);
    };
    auto onGuide = [&](const ON_Line& l) { return q.ray ? closestOnLineToRay(l, *q.ray) : l.ClosestPointTo(q.cursor); };
    struct Guide {
        ON_Line line;
        int axis;
        size_t from;
    };
    std::vector<Guide> guides;
    for (size_t i = 0; i < tracked.size(); ++i) {
        const TrackPoint& t = tracked[i];
        if (!t.at.IsValid()) continue;
        guides.push_back({ON_Line(t.at, t.at + q.plane.xaxis), 0, i});
        guides.push_back({ON_Line(t.at, t.at + q.plane.yaxis), 1, i});
        for (ON_3dVector d : t.along) {
            // Not along the plane's own axes again.
            if (d.Unitize() && std::abs(d * q.plane.xaxis) < 1 - 1e-9 && std::abs(d * q.plane.yaxis) < 1 - 1e-9)
                guides.push_back({ON_Line(t.at, t.at + d), 2, i});
        }
    }
    auto nearTracked = [&](const ON_3dPoint& p) {
        for (const TrackPoint& t : tracked)
            if (t.at.IsValid() && t.at.DistanceTo(p) < 3 * pix(p)) return true;
        return false;
    };
    // Where two guides of different points cross: preferred, within the same reach.
    double best = q.tolerance;
    for (size_t a = 0; a < guides.size(); ++a)
        for (size_t b = a + 1; b < guides.size(); ++b) {
            if (guides[a].from == guides[b].from) continue;
            double s = 0, t = 0;
            if (!closestLines(guides[a].line, guides[b].line, s, t)) continue;
            const ON_3dPoint p = guides[a].line.PointAt(s);
            if (p.DistanceTo(guides[b].line.PointAt(t)) > 0.5 * pix(p) || nearTracked(p)) continue;  // they do not meet
            const double gap = gapOf(p);
            if (gap <= best) {
                best = gap;
                out.point = p;
                out.guides = {ON_Line(guides[a].line.from, p), ON_Line(guides[b].line.from, p)};
                out.axes = {guides[a].axis, guides[b].axis};
            }
        }
    if (out) return out;
    for (const Guide& g : guides) {
        const ON_3dPoint p = onGuide(g.line);
        if (nearTracked(p)) continue;
        const double gap = gapOf(p);
        if (gap <= best) {
            best = gap;
            out.point = p;
            out.guides = {ON_Line(g.line.from, p)};
            out.axes = {g.axis};
        }
    }
    return out;
}

std::vector<ON_3dVector> curveDirectionsAt(const Document& doc, const ON_3dPoint& p)
{
    const double tol = std::max(doc.absoluteTolerance(), 1e-9 * (1 + p.MaximumCoordinate()));
    std::vector<ON_3dVector> out;
    auto add = [&](ON_3dVector d) {
        if (!d.Unitize()) return;
        for (const ON_3dVector& e : out)
            if (std::abs(e * d) > 1 - 1e-9) return;  // that line already
        out.push_back(d);
    };
    // One curve: a polyline's corners (both segments go on past them), else its ends, and the ends of each piece of a
    // curve made of pieces.
    std::function<void(const ON_Curve&)> curve = [&](const ON_Curve& c) {
        ON_Polyline pl;
        if (c.IsPolyline(&pl) && pl.PointCount() >= 2) {
            const int n = pl.PointCount();
            const bool closed = pl.IsClosed(tol);
            for (int i = 0; i < n; ++i) {
                if (pl[i].DistanceTo(p) > tol) continue;
                if (i > 0) add(pl[i] - pl[i - 1]);
                else if (closed && n > 2) add(pl[0] - pl[n - 2]);
                if (i + 1 < n) add(pl[i] - pl[i + 1]);
                else if (closed && n > 2) add(pl[n - 1] - pl[1]);
            }
            return;
        }
        if (const auto* pc = ON_PolyCurve::Cast(&c)) {
            for (int k = 0; k < pc->Count(); ++k)
                if (const ON_Curve* seg = pc->SegmentCurve(k)) curve(*seg);
            return;
        }
        if (c.PointAtStart().DistanceTo(p) <= tol && !c.IsClosed()) add(-c.TangentAt(c.Domain().Min()));
        if (c.PointAtEnd().DistanceTo(p) <= tol && !c.IsClosed()) add(c.TangentAt(c.Domain().Max()));
    };
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !doc.isVisible(o)) continue;
        if (!o.geometry->BoundingBox().IsPointIn(p, false) &&
            o.geometry->BoundingBox().ClosestPoint(p).DistanceTo(p) > tol)
            continue;
        if (const auto* c = ON_Curve::Cast(o.geometry.get())) {
            curve(*c);
        } else if (const auto* b = ON_Brep::Cast(o.geometry.get())) {
            // The edges ending at p (a box's corner: its three edges).
            for (int e = 0; e < b->m_E.Count(); ++e) {
                const ON_BrepEdge& E = b->m_E[e];
                if (E.PointAtStart().DistanceTo(p) <= tol) add(-E.TangentAt(E.Domain().Min()));
                if (E.PointAtEnd().DistanceTo(p) <= tol) add(E.TangentAt(E.Domain().Max()));
            }
        }
    }
    return out;
}

void addTrackCue(Preview& pv, const std::vector<TrackPoint>& tracked, const TrackResult& r)
{
    if (tracked.empty()) return;
    if (!pv.sketch) pv.sketch = Preview::SketchCue{};
    for (size_t i = 0; i < r.guides.size(); ++i) {
        const int a = i < r.axes.size() ? r.axes[i] : 0;
        pv.sketch->lines.push_back({{r.guides[i].from, r.guides[i].to}, a == 0 ? kRed : a == 1 ? kGreen : kPurple, true});
    }
    for (const TrackPoint& t : tracked)
        if (t.at.IsValid()) pv.sketch->marks.push_back({t.at, 0, ON_Color(250, 250, 250), {}});
}

bool SmartTracker::hover(const std::optional<TrackPoint>& p, double ms, double tol)
{
    if (!p || !p->at.IsValid()) {
        m_at.reset();
        return false;
    }
    if (!m_at || m_at->at.DistanceTo(p->at) > tol) {  // a new rest begins
        m_at = p;
        m_since = ms;
        m_done = false;
        return false;
    }
    if (m_done || ms - m_since < kDwellMs) return false;
    m_done = true;
    const auto known = std::find_if(m_points.begin(), m_points.end(),
                                    [&](const TrackPoint& t) { return t.at.DistanceTo(p->at) <= tol; });
    if (known != m_points.end()) {
        m_points.erase(known);  // resting on it again: forgotten
        return true;
    }
    m_points.push_back(*p);
    if (m_points.size() > kMaxPoints) m_points.erase(m_points.begin());
    return true;
}

}  // namespace dn
