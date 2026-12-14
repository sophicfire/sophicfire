// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// One-shot object snaps (docs/commands/osnap_oneshot.md).
#include "core/OneShotSnap.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>

#include "core/CurveMath.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/PointsFromObjects.h"
#include "core/Tr.h"

namespace dn {

namespace {

struct Name {
    OneShot kind;
    const char* shortName;
    const char* commandName;  // as in the command list
};

const Name kNames[] = {
    {OneShot::End, "End", "Endobjectsnap"},
    {OneShot::Near, "Near", "Nearobjectsnap"},
    {OneShot::Point, "Point", "Pointobjectsnap"},
    {OneShot::Mid, "Mid", "Midpointobjectsnap"},
    {OneShot::Cen, "Cen", "Centerobjectsnap"},
    {OneShot::Int, "Int", "Intersectionobjectsnap"},
    {OneShot::PerpFrom, "PerpFrom", "PerpendicularFromobjectsnap"},
    {OneShot::Perp, "Perp", "PerpendicularToobjectsnap"},
    {OneShot::TanFrom, "TanFrom", "TangentFromobjectsnap"},
    {OneShot::Tan, "Tan", "TangentToobjectsnap"},
    {OneShot::Quad, "Quad", "Quadrantobjectsnap"},
    {OneShot::Knot, "Knot", "Knotobjectsnap"},
    {OneShot::Vertex, "Vertex", "Vertexobjectsnap"},
    {OneShot::OnCrv, "OnCrv", "OnCrvobjectsnap"},
    {OneShot::OnSrf, "OnSrf", "OnSurfaceobjectsnap"},
    {OneShot::OnPolysrf, "OnPolysrf", "OnPolysurfaceobjectsnap"},
    {OneShot::Between, "Between", "Betweenobjectsnap"},
    {OneShot::From, "From", "Fromobjectsnap"},
    {OneShot::AlongLine, "AlongLine", "AlongLineobjectsnap"},
    {OneShot::AlongParallel, "AlongParallel", "AlongParallelobjectsnap"},
    {OneShot::Multiple, "MultipleOsnaps", "Multipleobjectsnaps"},
    {OneShot::NoSnap, "NoSnap", "NoSnapobjectsnap"},
    {OneShot::Percentage, "Percentage", "Percentageobjectsnap"},  // batch 19
};

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool isSimple(OneShot k) { return oneShotKind(k) != SnapKind::None; }

double screenDistance(const Projector& project, const ON_2dPoint& cursor, const ON_3dPoint& p)
{
    const ON_2dPoint s = project(p);
    return std::isfinite(s.x) && std::isfinite(s.y) ? cursor.DistanceTo(s) : ON_DBL_MAX;
}

// The parameter of `c` whose point is nearest the cursor on screen: the best of a sampling, refined.
double nearestOnScreen(const ON_Curve& c, const Projector& project, const ON_2dPoint& cursor)
{
    const ON_Interval d = c.Domain();
    const int n = 512;
    auto dist = [&](double t) { return screenDistance(project, cursor, c.PointAt(t)); };
    double bestT = d.Min(), best = ON_DBL_MAX;
    for (int i = 0; i <= n; ++i)
        if (const double t = d.ParameterAt(double(i) / n), dd = dist(t); dd < best) best = dd, bestT = t;
    double lo = std::max(d.Min(), bestT - d.Length() / n), hi = std::min(d.Max(), bestT + d.Length() / n);
    for (int i = 0; i < 80; ++i) {
        const double m1 = lo + (hi - lo) / 3, m2 = hi - (hi - lo) / 3;
        if (dist(m1) < dist(m2)) hi = m2;
        else lo = m1;
    }
    return 0.5 * (lo + hi);
}

// The curve of a picked curve object, or of a surface's edge.
std::unique_ptr<ON_Curve> pickedCurve(const Document& doc, ObjectId id, int edge)
{
    const Object* o = doc.find(id);
    if (!o) return nullptr;
    if (edge < 0) {
        const auto* c = ON_Curve::Cast(o->geometry.get());
        return c ? std::unique_ptr<ON_Curve>(c->DuplicateCurve()) : nullptr;
    }
    const auto* b = ON_Brep::Cast(o->geometry.get());
    if (!b || edge >= b->m_E.Count()) return nullptr;
    return std::unique_ptr<ON_Curve>(b->m_E[edge].DuplicateCurve());
}

// The point of a line nearest the cursor on screen (exact in parallel views; near enough in perspective).
ON_3dPoint onLineAtCursor(const ON_Line& line, const OneShotQuery& q, const ON_3dPoint& fallback)
{
    if (!q.project) return line.ClosestPointTo(fallback);
    const ON_2dPoint a = q.project(line.from), b = q.project(line.to);
    const ON_2dVector ab = b - a;
    const double len2 = ab * ab;
    if (!(len2 > 1e-12) || !a.IsValid() || !b.IsValid()) return line.ClosestPointTo(fallback);
    return line.PointAt(((q.cursor - a) * ab) / len2);
}

// ---- batch 19, Percentage (docs/commands/analysis_annotation.md)
// The fraction of the curve's length from its start to `t`.
double lengthFraction(const ON_Curve& c, double t)
{
    const ON_Interval d = c.Domain();
    const double total = arcLength(c, d.Min(), d.Max());
    if (!(total > 0)) return d.NormalizedParameterAt(t);
    if (t <= d.Min()) return 0;
    if (t >= d.Max()) return 1;
    return std::clamp(arcLength(c, d.Min(), t) / total, 0.0, 1.0);
}
// The point `percent` of the length from the start (or from the end).
ON_3dPoint pointAtPercent(const ON_Curve& c, double percent, bool fromEnd)
{
    double s = std::clamp(percent / 100.0, 0.0, 1.0);
    if (fromEnd) s = 1 - s;
    const ON_Interval d = c.Domain();
    if (s <= 0) return c.PointAtStart();
    if (s >= 1) return c.PointAtEnd();
    const auto ts = parametersAtLengths(c, {s * arcLength(c, d.Min(), d.Max())});
    return c.PointAt(ts.empty() ? d.ParameterAt(s) : ts[0]);
}
// Measured from the end nearer where the curve was picked.
bool measuredFromEnd(const ON_Curve& c, const ON_3dPoint& picked)
{
    return !c.IsClosed() && picked.IsValid() && picked.DistanceTo(c.PointAtEnd()) < picked.DistanceTo(c.PointAtStart());
}
// "25", "25%", "12.5 %": a percentage typed.
std::optional<double> typedPercent(std::string text)
{
    while (!text.empty() && (text.back() == ' ' || text.back() == '%')) text.pop_back();
    if (text.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (!end || *end != 0 || !std::isfinite(v)) return std::nullopt;
    return v;
}

// Card 58F: in English, translated (they were written in Chinese, so the English interface showed Chinese).
std::string hint(OneShot k, size_t gathered)
{
    switch (k) {
    case OneShot::Between: return gathered == 0 ? tr("first point") : tr("second point");
    case OneShot::From: return tr("base point");
    case OneShot::AlongLine: return gathered == 0 ? tr("start of the line") : tr("end of the line");
    case OneShot::AlongParallel: return gathered == 0 ? tr("start of the direction") : gathered == 1 ? tr("end of the direction") : tr("start of the parallel line");
    case OneShot::OnCrv: case OneShot::PerpFrom: case OneShot::TanFrom: case OneShot::Percentage: return tr("pick a curve");
    case OneShot::OnSrf: return tr("pick a surface");
    case OneShot::OnPolysrf: return tr("pick a polysurface");
    default: return "";
    }
}

}  // namespace

OneShot oneShotFor(const std::string& word)
{
    std::string w = word;
    while (!w.empty() && (w.front() == '\'' || w.front() == '_' || w.front() == ' ')) w.erase(w.begin());
    while (!w.empty() && w.back() == ' ') w.pop_back();
    w = lower(w);
    if (w.empty()) return OneShot::None;
    for (const Name& n : kNames)
        if (w == lower(n.shortName) || w == lower(n.commandName)) return n.kind;
    if (w == "multipleosnap" || w == "multiple") return OneShot::Multiple;
    return OneShot::None;
}

const char* oneShotName(OneShot k)
{
    for (const Name& n : kNames)
        if (n.kind == k) return n.shortName;
    return "";
}

const char* oneShotCommandName(OneShot k)
{
    for (const Name& n : kNames)
        if (n.kind == k) return n.commandName;
    return "";
}

const std::vector<OneShot>& oneShotMenu()
{
    static const std::vector<OneShot> menu = {
        OneShot::End, OneShot::Near, OneShot::Point, OneShot::Mid, OneShot::Cen, OneShot::Int, OneShot::Perp,
        OneShot::Tan, OneShot::Quad, OneShot::Knot, OneShot::Vertex, OneShot::PerpFrom, OneShot::TanFrom,
        OneShot::OnCrv, OneShot::OnSrf, OneShot::OnPolysrf, OneShot::Between, OneShot::From, OneShot::AlongLine,
        OneShot::AlongParallel, OneShot::Percentage, OneShot::Multiple, OneShot::NoSnap};
    return menu;
}

SnapKind oneShotKind(OneShot k)
{
    switch (k) {
    case OneShot::End: return SnapKind::End;
    case OneShot::Near: return SnapKind::Near;
    case OneShot::Point: return SnapKind::Point;
    case OneShot::Mid: return SnapKind::Mid;
    case OneShot::Cen: return SnapKind::Cen;
    case OneShot::Int: return SnapKind::Int;
    case OneShot::Perp: return SnapKind::Perp;
    case OneShot::Tan: return SnapKind::Tan;
    case OneShot::Quad: return SnapKind::Quad;
    case OneShot::Knot: return SnapKind::Knot;
    case OneShot::Vertex: return SnapKind::Vertex;
    default: return SnapKind::None;
    }
}

bool promptWantsPoint(const Prompt& p)
{
    return !p.selectObjects && !p.pickCurve && !p.pickEdges && !p.pickFaces && !p.pickMeshEdges && !p.pickMeshVertices &&
           !p.noSnap && !p.sketchInfer && !p.faceUnderCursor && !p.curveUnderCursor && !p.pickControlPoint &&
           p.stroke == 0 && p.subdParts == 0;
}

std::vector<ON_3dPoint> perpendicularPointsFrom(const ON_Curve& c, const ON_3dPoint& from)
{
    // Where (C(t) - from) . C'(t) changes sign, then bisected; the curve's ends are not feet.
    std::vector<ON_3dPoint> out;
    const ON_Interval d = c.Domain();
    const int n = 400;
    auto g = [&](double t) {
        ON_3dPoint p;
        ON_3dVector v;
        c.Ev1Der(t, p, v);
        return (p - from) * v;
    };
    double t0 = d.Min(), g0 = g(t0);
    for (int i = 1; i <= n; ++i) {
        const double t1 = d.ParameterAt(double(i) / n), g1 = g(t1);
        if (g0 == 0 || (g0 < 0) != (g1 < 0)) {
            double lo = t0, hi = t1, glo = g0;
            for (int k = 0; k < 80 && glo != 0; ++k) {
                const double m = 0.5 * (lo + hi), gm = g(m);
                if ((gm < 0) == (glo < 0)) lo = m, glo = gm;
                else hi = m;
            }
            const double t = g0 == 0 ? t0 : 0.5 * (lo + hi);  // exactly at the sample: that one
            const ON_3dPoint p = c.PointAt(t);
            const bool atEnd = !c.IsClosed() && (std::abs(t - d.Min()) < 1e-9 * d.Length() || std::abs(t - d.Max()) < 1e-9 * d.Length());
            if (!atEnd && std::none_of(out.begin(), out.end(), [&](const ON_3dPoint& o) { return o.DistanceTo(p) < 1e-9; }))
                out.push_back(p);
        }
        t0 = t1, g0 = g1;
    }
    return out;
}

std::vector<ON_3dPoint> tangentPointsFrom(const ON_Curve& c, const ON_3dPoint& from, const ON_3dVector& normal)
{
    // Where ((C(t) - from) x C'(t)) . normal changes sign: the line from `from` touches the curve there.
    std::vector<ON_3dPoint> out;
    const ON_Interval d = c.Domain();
    const int n = 400;
    auto g = [&](double t) {
        ON_3dPoint p;
        ON_3dVector v;
        c.Ev1Der(t, p, v);
        v.Unitize();
        ON_3dVector u = p - from;
        u.Unitize();
        return ON_CrossProduct(u, v) * normal;
    };
    double t0 = d.Min(), g0 = g(t0);
    for (int i = 1; i <= n; ++i) {
        const double t1 = d.ParameterAt(double(i) / n), g1 = g(t1);
        if ((g0 < 0) != (g1 < 0) && std::abs(g0 - g1) < 1.0) {  // not a jump across a kink or the far side
            double lo = t0, hi = t1, glo = g0;
            for (int k = 0; k < 80; ++k) {
                const double m = 0.5 * (lo + hi), gm = g(m);
                if ((gm < 0) == (glo < 0)) lo = m, glo = gm;
                else hi = m;
            }
            const ON_3dPoint p = c.PointAt(0.5 * (lo + hi));
            if (p.DistanceTo(from) > 1e-9 && std::none_of(out.begin(), out.end(), [&](const ON_3dPoint& o) { return o.DistanceTo(p) < 1e-9; }))
                out.push_back(p);
        }
        t0 = t1, g0 = g1;
    }
    return out;
}

int OneShotSnaps::Frame::pointsToGather() const
{
    switch (kind) {
    case OneShot::Between: return 2 - int(pts.size());
    case OneShot::From: return 1 - int(pts.size());
    case OneShot::AlongLine: return 2 - int(pts.size());
    case OneShot::AlongParallel: return 3 - int(pts.size());
    default: return 0;
    }
}

bool OneShotSnaps::Frame::wantsObject() const
{
    return kind == OneShot::OnCrv || kind == OneShot::OnSrf || kind == OneShot::OnPolysrf || kind == OneShot::PerpFrom ||
           kind == OneShot::TanFrom || kind == OneShot::Percentage;
}

bool OneShotSnaps::type(OneShot k, const Prompt& prompt, std::string& message)
{
    const std::string name = oneShotName(k);
    if (k == OneShot::None) return false;
    if (!promptWantsPoint(prompt)) {
        message = tr("%1: only while a point is asked for", name);
        return false;
    }
    if (k == OneShot::Multiple) {
        m_multiple = !m_multiple;
        if (!m_multiple)
            m_frames.erase(std::remove_if(m_frames.begin(), m_frames.end(), [](const Frame& f) { return isSimple(f.kind); }),
                           m_frames.end());
        message = m_multiple ? tr("MultipleOsnaps on: one-shot snaps stay on; type MultipleOsnaps again (or Esc) to end")
                             : tr("MultipleOsnaps off");
        return true;
    }
    Frame* top = m_frames.empty() ? nullptr : &m_frames.back();
    if (isSimple(k)) {
        if (top && isSimple(top->kind) && m_multiple) {
            top->kinds.insert(oneShotKind(k));
        } else if (top && (isSimple(top->kind) || top->kind == OneShot::NoSnap)) {
            top->kind = k;
            top->kinds = {oneShotKind(k)};
        } else {
            Frame f;
            f.kind = k;
            f.kinds = {oneShotKind(k)};
            m_frames.push_back(f);
        }
        message = tr("%1: the next point uses only this snap", name);
        return true;
    }
    if (k == OneShot::NoSnap) {
        if (top && (isSimple(top->kind) || top->kind == OneShot::NoSnap)) {
            top->kind = k;
            top->kinds.clear();
        } else {
            m_frames.push_back(Frame{k});
        }
        message = tr("NoSnap: the next point uses no snap");
        return true;
    }
    m_frames.push_back(Frame{k});
    message = tr("%1: %2", name, hint(k, 0));
    return true;
}

std::string OneShotSnaps::label() const
{
    if (!active()) return {};
    std::string s;
    for (const Frame& f : m_frames) {
        if (!s.empty()) s += " › ";
        if (isSimple(f.kind)) {
            std::string kinds;
            for (SnapKind sk : f.kinds) kinds += (kinds.empty() ? "" : "+") + std::string(snapName(sk));
            s += kinds;
        } else {
            s += oneShotName(f.kind);
        }
    }
    if (!m_frames.empty()) {
        const Frame& top = m_frames.back();
        if (top.pointsToGather() > 0 || (top.wantsObject() && !top.picked())) s = tr("%1: %2", s, hint(top.kind, top.pts.size()));
        else if (top.kind == OneShot::Percentage && m_percentShown >= 0) {
            char b[32];
            std::snprintf(b, sizeof b, " %g%%", m_percentShown);
            s += b;
        }
    }
    if (m_multiple) s = m_frames.empty() ? "MultipleOsnaps" : tr("Multiple %1", s);
    return "[" + s + "]";
}

std::optional<ON_3dPoint> OneShotSnaps::fromBase() const
{
    for (auto it = m_frames.rbegin(); it != m_frames.rend(); ++it)
        if (it->kind == OneShot::From && it->pts.size() == 1) return it->pts[0];
    return std::nullopt;
}

OneShotPoint OneShotSnaps::topPoint(const OneShotQuery& q) const
{
    OneShotPoint r;
    r.point = q.plain;
    if (!q.doc || !q.project) return r;
    const Frame* top = m_frames.empty() ? nullptr : &m_frames.back();
    if (top && top->kind == OneShot::NoSnap) return r;
    if (top && top->kind == OneShot::Percentage && top->picked()) return r;  // the cursor's place along the curve only
    if (top && top->wantsObject() && !top->picked()) {
        // Choosing the object: the cursor shows where it is on the one under it.
        if (top->kind == OneShot::OnSrf || top->kind == OneShot::OnPolysrf) {
            const auto depth = q.distance ? q.distance : [](const ON_3dPoint&) { return 0.0; };
            if (const SubRef f = pickBrepFace(*q.doc, q.project, depth, q.cursor, q.settings.tolerance)) r.point = f.at;
        } else if (const SubRef c = pickCurveOrEdge(*q.doc, q.project, q.cursor, q.settings.tolerance, {}, q.distance)) {
            r.snap = {SnapKind::Near, c.at};
            r.point = c.at;
        }
        return r;
    }
    SnapSettings s = q.settings;
    if (top && isSimple(top->kind)) {
        // Only this kind (or these, with MultipleOsnaps), whatever is ticked; even with Osnap off or paused.
        s.on = top->kinds;
        s.enabled = true;
        s.suspended = false;
    }
    if (const SnapResult f = findSnap(*q.doc, q.project, q.cursor, s, q.last, q.extra, q.extraCurves)) {
        r.snap = f;
        r.point = f.point;
        return r;
    }
    // Perp and Tan on the curve under the cursor: the foot (or touching point) nearest the cursor, wherever on the curve
    // the cursor is (findSnap wants the cursor at that point, and knows tangents to circles only).
    const bool perp = top && top->kinds.count(SnapKind::Perp), tan = top && top->kinds.count(SnapKind::Tan);
    if ((perp || tan) && q.last)
        if (const SubRef c = pickCurveOrEdge(*q.doc, q.project, q.cursor, s.tolerance, {}, q.distance))
            if (const auto curve = pickedCurve(*q.doc, c.id, c.index)) {
                const ON_3dVector n = s.plane.IsValid() ? s.plane.zaxis : ON_3dVector::ZAxis;
                double best = ON_DBL_MAX;
                auto offer = [&](SnapKind k, const std::vector<ON_3dPoint>& pts) {
                    for (const ON_3dPoint& p : pts)
                        if (const double d = screenDistance(q.project, q.cursor, p); d < best && p.DistanceTo(*q.last) > 1e-9) {
                            best = d;
                            r.snap = {k, p};
                            r.point = p;
                        }
                };
                if (perp) offer(SnapKind::Perp, perpendicularPointsFrom(*curve, *q.last));
                if (tan) offer(SnapKind::Tan, tangentPointsFrom(*curve, *q.last, n));
            }
    return r;
}

ON_3dPoint OneShotSnaps::constrain(const Frame& f, const ON_3dPoint& p, const OneShotQuery& q) const
{
    // `q.project` set and no snap: the cursor's own place decides (see at()); otherwise the point given is moved.
    const bool cursor = q.project && !(p != q.plain) && q.plain.IsValid();
    switch (f.kind) {
    case OneShot::AlongLine:
    case OneShot::AlongParallel: {
        ON_Line line = f.kind == OneShot::AlongLine ? ON_Line(f.pts[0], f.pts[1])
                                                    : ON_Line(f.pts[2], f.pts[2] + (f.pts[1] - f.pts[0]));
        if (!(line.Length() > 0)) return p;
        return cursor ? onLineAtCursor(line, q, p) : line.ClosestPointTo(p);
    }
    case OneShot::OnCrv: {
        if (!q.doc) return p;
        const auto c = pickedCurve(*q.doc, f.object, f.part);
        if (!c) return p;
        return c->PointAt(cursor ? nearestOnScreen(*c, q.project, q.cursor) : closestParameter(*c, p));
    }
    case OneShot::Percentage: {
        if (!q.doc) return p;
        const auto c = pickedCurve(*q.doc, f.object, f.part);
        if (!c) return p;
        const bool fromEnd = measuredFromEnd(*c, f.pts.empty() ? ON_3dPoint::UnsetPoint : f.pts[0]);
        double percent = 100.0 * lengthFraction(*c, cursor ? nearestOnScreen(*c, q.project, q.cursor) : closestParameter(*c, p));
        if (fromEnd) percent = 100.0 - percent;
        if (cursor) percent = std::round(percent);  // 1 % steps under the cursor
        m_percentShown = percent;
        return pointAtPercent(*c, percent, fromEnd);
    }
    case OneShot::OnSrf:
    case OneShot::OnPolysrf: {
        const Object* o = q.doc ? q.doc->find(f.object) : nullptr;
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) return p;
        if (cursor) {
            // Under the cursor on the face (or any face of the polysurface), nearest the viewer.
            std::optional<ON_3dPoint> best;
            double bestD = ON_DBL_MAX;
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                if (f.part >= 0 && fi != f.part) continue;
                if (const auto hit = hitOnFace(o->geometry, fi, q.project, q.distance, q.cursor)) {
                    const double d = q.distance ? q.distance(*hit) : 0.0;
                    if (!best || d < bestD) best = hit, bestD = d;
                }
            }
            if (best) return *best;
        }
        // Off it (or a snapped or typed point): its nearest point.
        ON_3dPoint near = p;
        if (f.part >= 0 && f.part < b->m_F.Count()) {
            std::unique_ptr<ON_Brep> face(b->DuplicateFace(f.part, false));
            if (face && closestPointOn(*face, p, near)) return near;
        }
        return closestPointOn(*b, p, near) ? near : p;
    }
    default: return p;
    }
}

OneShotPoint OneShotSnaps::at(const OneShotQuery& q) const
{
    OneShotPoint r = topPoint(q);
    // Frames waiting for their last point move it onto their line, curve or surface, from the top down to the first
    // one still gathering (its points are not constrained by those below).
    OneShotQuery cq = q;
    if (r.snap) cq.plain = ON_3dPoint::UnsetPoint;  // a snapped point is moved, not the cursor's place
    for (auto it = m_frames.rbegin(); it != m_frames.rend(); ++it) {
        if (it->pointsToGather() > 0 || (it->wantsObject() && !it->picked())) break;
        const ON_3dPoint before = r.point;
        r.point = constrain(*it, r.point, cq);
        if (r.point != before) cq.plain = ON_3dPoint::UnsetPoint;
    }
    return r;
}

std::vector<ON_3dPoint> OneShotSnaps::take(const ON_3dPoint& p0, const OneShotQuery& q, std::string& message)
{
    ON_3dPoint p = p0;
    std::optional<ON_3dPoint> before;  // PerpFrom / TanFrom: the point on the curve, given first
    for (int i = int(m_frames.size()) - 1; i >= 0; --i) {
        Frame& f = m_frames[size_t(i)];
        if (f.wantsObject() && !f.picked()) {
            if (!q.doc || !q.project) {
                message = tr("%1: pick it in a view", oneShotName(f.kind));
                return {};
            }
            SubRef ref;
            if (f.kind == OneShot::OnSrf || f.kind == OneShot::OnPolysrf) {
                const auto depth = q.distance ? q.distance : [](const ON_3dPoint&) { return 0.0; };
                ref = pickBrepFace(*q.doc, q.project, depth, q.cursor, q.settings.tolerance);
                if (ref && f.kind == OneShot::OnPolysrf) ref.index = -1;
            } else {
                ref = pickCurveOrEdge(*q.doc, q.project, q.cursor, q.settings.tolerance, {}, q.distance);
            }
            if (!ref) {
                message = f.kind == OneShot::OnSrf ? tr("%1: no surface there", oneShotName(f.kind))
                          : f.kind == OneShot::OnPolysrf ? tr("%1: no polysurface there", oneShotName(f.kind))
                                                         : tr("%1: no curve there", oneShotName(f.kind));
                return {};
            }
            f.object = ref.id;
            f.part = ref.index;
            f.pts = {ref.at};  // where it was picked (PerpFrom, TanFrom: the foot nearest it is taken)
            message = tr("%1: %2", oneShotName(f.kind),
                         f.kind == OneShot::PerpFrom ? tr("pick the next point; the line leaves the curve square to it")
                         : f.kind == OneShot::TanFrom ? tr("pick the next point; the line leaves the curve along its tangent")
                         : f.kind == OneShot::Percentage ? tr("pick a point on the curve, or type a percentage (25)")
                                                         : tr("the next point lies on it"));
            return {};
        }
        if (f.pointsToGather() > 0) {
            f.pts.push_back(p);
            if (f.kind == OneShot::Between && f.pts.size() == 2) {
                p = 0.5 * (f.pts[0] + f.pts[1]);
                m_frames.erase(m_frames.begin() + i);
                continue;
            }
            if (f.pointsToGather() > 0) message = tr("%1: %2", oneShotName(f.kind), hint(f.kind, f.pts.size()));
            else if (f.kind == OneShot::From) message = tr("From: the next point from the base point (@x,y can be typed)");
            else message = tr("%1: the next point is on this line", oneShotName(f.kind));
            return {};
        }
        p = constrain(f, p, OneShotQuery{q.doc});
        if (f.kind == OneShot::PerpFrom || f.kind == OneShot::TanFrom) {
            const auto c = q.doc ? pickedCurve(*q.doc, f.object, f.part) : nullptr;
            std::vector<ON_3dPoint> feet;
            if (c) {
                const ON_3dVector n = q.settings.plane.IsValid() ? q.settings.plane.zaxis : ON_3dVector::ZAxis;
                feet = f.kind == OneShot::PerpFrom ? perpendicularPointsFrom(*c, p) : tangentPointsFrom(*c, p, n);
            }
            if (feet.empty()) {
                message = f.kind == OneShot::PerpFrom ? tr("PerpFrom: no foot on the curve from this point; try another place")
                                                      : tr("TanFrom: no tangent to the curve from this point; try another place");
                return {};
            }
            const ON_3dPoint at = f.pts.empty() ? p : f.pts[0];
            before = *std::min_element(feet.begin(), feet.end(),
                                       [&](const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(at) < b.DistanceTo(at); });
        }
        if (!(m_multiple && isSimple(f.kind))) m_frames.erase(m_frames.begin() + i);
    }
    if (before) return {*before, p};
    return {p};
}

std::optional<ON_3dPoint> OneShotSnaps::typedPoint(const std::string& text, const ON_Plane& cplane,
                                                   const std::optional<ON_3dPoint>& last, const Document* m_doc) const
{
    // Percentage waiting for its point: a number is the percentage (batch 19).
    if (!m_frames.empty() && m_frames.back().kind == OneShot::Percentage && m_frames.back().picked() && m_doc)
        if (const auto percent = typedPercent(text)) {
            const Frame& f = m_frames.back();
            const auto c = pickedCurve(*m_doc, f.object, f.part);
            if (!c) return std::nullopt;
            m_percentShown = std::clamp(*percent, 0.0, 100.0);
            return pointAtPercent(*c, *percent, measuredFromEnd(*c, f.pts.empty() ? ON_3dPoint::UnsetPoint : f.pts[0]));
        }
    const auto base = fromBase();
    return parsePoint(text, cplane, base ? base : last);
}

void OneShotSnaps::decorate(Preview& preview, const ON_3dPoint& cursor) const
{
    if (!active()) return;
    for (const Frame& f : m_frames) {
        for (const ON_3dPoint& p : f.pts) preview.markers.push_back(p);
        const bool ready = cursor.IsValid();
        if (f.kind == OneShot::Between && f.pts.size() == 1 && ready) preview.guides.push_back({f.pts[0], cursor});
        if (f.kind == OneShot::From && f.pts.size() == 1 && ready) preview.guides.push_back({f.pts[0], cursor});
        auto longLine = [&](const ON_3dPoint& a, const ON_3dVector& dir) {
            ON_3dVector d = dir;
            if (!d.Unitize()) return;
            double reach = 1000;
            if (ready) reach = std::max(reach, 4 * a.DistanceTo(cursor));
            preview.guides.push_back({a - reach * d, a + reach * d});
        };
        if (f.kind == OneShot::AlongLine && f.pts.size() == 2) longLine(f.pts[0], f.pts[1] - f.pts[0]);
        if (f.kind == OneShot::AlongLine && f.pts.size() == 1 && ready) preview.guides.push_back({f.pts[0], cursor});
        if (f.kind == OneShot::AlongParallel && f.pts.size() >= 2) {
            preview.guides.push_back({f.pts[0], f.pts[1]});
            if (f.pts.size() == 3) longLine(f.pts[2], f.pts[1] - f.pts[0]);
        }
        if (f.kind == OneShot::AlongParallel && f.pts.size() == 1 && ready) preview.guides.push_back({f.pts[0], cursor});
    }
    if (cursor.IsValid()) preview.labels.emplace_back(cursor, label());
}

}  // namespace dn
