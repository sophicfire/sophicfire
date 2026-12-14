// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// docs/commands/draw_partials_finish.md: Circle's and Arc's tangent ways, Circle Around Curve / Fit Points, Line and
// Arc Extension; ByLine, ByArc, ByArcToPoint, ByArcWithCenter (on their own), ContinueInterpCrv, CurveThroughPtConvert,
// CullControlPolygon, ShowEndsOff, MoveCrv.
#include "DrawPartialsCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/ArcMath.h"
#include "core/CurveMath.h"
#include "core/DrawPartials.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && std::string(name).rfind(t, 0) == 0;
}

Step cont(Prompt p, std::string msg = {})
{
    return {Step::State::Continue, std::move(p), std::move(msg)};
}

Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }

PreviewPolyline circlePoints(const ON_Circle& c) { return circleGuide(c.Center(), c.Normal(), c.Plane().xaxis, c.Radius()); }
PreviewPolyline arcPoints(const ON_Arc& a)
{
    return arcGuide(a.Center(), a.Normal(), a.StartPoint() - a.Center(), a.Radius(), a.AngleRadians());
}

std::shared_ptr<const ON_Curve> curveCopy(const Document& doc, std::uint64_t id)
{
    const Object* o = id ? doc.find(ObjectId(id)) : nullptr;
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    return c ? std::shared_ptr<const ON_Curve>(c->DuplicateCurve()) : nullptr;
}

// ---------------------------------------------------------------- circles and arcs touching curves

class TangentCircleCommand : public Command {
public:
    TangentCircleCommand(TangentWay way, CircleSink sink) : m_way(way), m_sink(std::move(sink)) {}
    const char* name() const override { return isArc() ? "Arc" : "Circle"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        const double tol = ctx.doc.absoluteTolerance();
        if (wantsRadius()) {
            std::optional<double> r;
            if (in.kind == Input::Kind::Text) r = parseNumber(in.text);
            if (in.kind == Input::Kind::Point) r = in.point.DistanceTo(m_picks.back().at);
            if (!r) return cont(prompt(), "Type the radius.");
            if (*r <= tol) return cont(prompt(), "The radius must be greater than zero.");
            return make(ctx, r);
        }
        // CircleTangent's third: a number is a radius instead (a circle touching the two).
        if (m_way == TangentWay::CircleTangent && m_picks.size() == 2 && in.kind == Input::Kind::Text)
            if (auto r = parseNumber(in.text)) {
                if (*r <= tol) return cont(prompt(), "The radius must be greater than zero.");
                return make(ctx, r);
            }
        // A curve, or (where a point may be given) a point.
        TangentPick pick;
        std::shared_ptr<const ON_Curve> curve;
        if (in.kind == Input::Kind::Curve && in.object) {
            curve = curveCopy(ctx.doc, in.object);
            if (!curve) return cont(prompt(), "That is not a curve.");
            pick.at = in.point;
        } else {
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) p = in.point;
            else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p || !p->IsValid()) return cont(prompt(), pointAllowed() ? "Pick a curve or a point." : "Pick a curve.");
            if (!pointAllowed()) return cont(prompt(), "Pick a curve.");
            pick.at = *p;
        }
        if (m_picks.empty()) m_plane = ON_Plane(pick.at, ctx.cplane.xaxis, ctx.cplane.yaxis);
        m_curves.push_back(curve);
        pick.curve = curve.get();
        m_picks.push_back(pick);
        if (curve && m_curves.size() >= 1) m_ids.push_back(in.object);
        if (m_picks.size() == 3) return make(ctx, std::nullopt);
        return cont(prompt());
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        for (const auto& p : m_picks) pv.markers.push_back(p.at);
        if (m_picks.size() != 2 || wantsRadius() || !cursor.IsValid()) return pv;
        // The third pick as a point at the cursor: the circle (or arc) through it.
        std::vector<TangentPick> picks = m_picks;
        picks.push_back({nullptr, cursor});
        std::vector<ON_3dPoint> touch;
        if (auto c = tangentCircle(picks, std::nullopt, m_plane, ctx.doc.absoluteTolerance(), &touch)) {
            if (isArc()) {
                if (auto a = arcBetween(*c, touch[0], touch[1], &cursor, ctx.doc.absoluteTolerance())) pv.shapes.push_back(arcPoints(*a));
            } else {
                pv.shapes.push_back(circlePoints(*c));
            }
            pv.readout = "R " + lengthText(ctx.doc, c->Radius());
        }
        return pv;
    }

private:
    bool isArc() const { return m_way == TangentWay::ArcTTR || m_way == TangentWay::ArcTangent; }
    bool wantsRadius() const { return (m_way == TangentWay::CircleTTR || m_way == TangentWay::ArcTTR) && m_picks.size() == 2; }
    // Points may be given for CircleTangent's second and third, and ArcTangent's third (the point on the arc).
    bool pointAllowed() const
    {
        return (m_way == TangentWay::CircleTangent && !m_picks.empty()) || (m_way == TangentWay::ArcTangent && m_picks.size() == 2);
    }
    Prompt prompt() const
    {
        Prompt p;
        const size_t n = m_picks.size();
        if (wantsRadius()) {
            p.text = "Radius";
            return p;
        }
        p.pickCurve = true;
        if (n == 0) p.text = "First tangent curve";
        else if (n == 1) p.text = m_way == TangentWay::CircleTangent ? "Second tangent curve or point" : "Second tangent curve";
        else p.text = m_way == TangentWay::ArcTangent ? "Point on arc" : "Third tangent curve or point, or the radius";
        return p;
    }
    Step make(CommandContext& ctx, std::optional<double> radius)
    {
        const double tol = ctx.doc.absoluteTolerance();
        std::vector<TangentPick> picks(m_picks.begin(), m_picks.begin() + (radius ? 2 : 3));
        std::vector<ON_3dPoint> touch;
        auto c = tangentCircle(picks, radius, m_plane, tol, &touch);
        if (!c) {
            if (picks.size() == 3) {
                m_picks.pop_back(), m_curves.pop_back();
                return cont(prompt(), "No circle touches all three there; pick another.");
            }
            return cont(prompt(), "No circle of that radius touches both there; type another radius.");
        }
        if (!isArc()) {
            if (m_sink) return m_sink(ctx, *c);  // card B-A: a base drawn this way
            ctx.doc.setSelection({ctx.doc.add(ON_ArcCurve(*c))});  // batch 27B: left selected, like Box
            return done();
        }
        const ON_3dPoint* through = picks.size() == 3 ? &picks[2].at : nullptr;
        auto a = arcBetween(*c, touch[0], touch[1], through, tol);
        if (!a) return cont(prompt(), "The arc would have no length.");
        ctx.doc.setSelection({ctx.doc.add(ON_ArcCurve(*a))});  // batch 27B: left selected, like Box
        return done();
    }

    TangentWay m_way;
    std::vector<TangentPick> m_picks;
    std::vector<std::shared_ptr<const ON_Curve>> m_curves;  // kept alive for m_picks
    std::vector<std::uint64_t> m_ids;
    ON_Plane m_plane = ON_xy_plane;
    CircleSink m_sink;
};

// ---------------------------------------------------------------- Circle, Around Curve

class CircleAroundCurveCommand : public Command {
public:
    explicit CircleAroundCurveCommand(CircleSink sink) : m_sink(std::move(sink)) {}
    const char* name() const override { return "Circle"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        const double tol = ctx.doc.absoluteTolerance();
        if (!m_plane) {
            if (in.kind != Input::Kind::Curve || !in.object) return cont(prompt(), "Pick a curve.");
            auto c = curveCopy(ctx.doc, in.object);
            if (!c) return cont(prompt(), "That is not a curve.");
            const double t = closestParameter(*c, in.point);
            ON_3dVector tan = c->TangentAt(t);
            if (!tan.Unitize()) return cont(prompt(), "The curve has no direction there; pick another point.");
            m_plane = ON_Plane(c->PointAt(t), tan);
            return cont(prompt());
        }
        std::optional<double> r;
        if (in.kind == Input::Kind::Text) {
            r = parseNumber(in.text);
            if (!r)
                if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) r = radiusTo(*p);
        } else if (in.kind == Input::Kind::Point) {
            r = radiusTo(in.point);
        }
        if (!r) return cont(prompt(), "Type the radius or pick a point.");
        if (*r <= tol) return cont(prompt(), "The radius must be greater than zero.");
        if (m_sink) return m_sink(ctx, ON_Circle(*m_plane, *r));  // card B-A: a base drawn this way
        ctx.doc.setSelection({ctx.doc.add(ON_ArcCurve(ON_Circle(*m_plane, *r)))});  // batch 27B: left selected, like Box
        return done();
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_plane || !cursor.IsValid()) return pv;
        pv.markers = {m_plane->origin};
        const double r = radiusTo(cursor);
        if (r > ctx.doc.absoluteTolerance()) {
            pv.shapes.push_back(circlePoints(ON_Circle(*m_plane, r)));
            pv.readout = "R " + lengthText(ctx.doc, r);
        }
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_plane) {
            p.text = "Curve to draw the circle around (click where its centre goes)";
            p.pickCurve = true;
        } else {
            p.text = "Radius";
        }
        return p;
    }
    // The distance from the centre, measured in the circle's plane.
    double radiusTo(const ON_3dPoint& p) const
    {
        ON_3dVector v = p - m_plane->origin;
        v -= (v * m_plane->zaxis) * m_plane->zaxis;
        return v.Length();
    }
    std::optional<ON_Plane> m_plane;
    CircleSink m_sink;
};

// ---------------------------------------------------------------- Circle, Fit Points

class CircleFitPointsCommand : public Command {
public:
    explicit CircleFitPointsCommand(CircleSink sink) : m_sink(std::move(sink)) {}
    const char* name() const override { return "Circle"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (points(ctx).size() >= 3) return fit(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().empty()) return cancelled();
            return fit(ctx);
        }
        return cont(prompt(), "Select points, then press Enter.");
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Select points to fit a circle through. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectPoints;
        return p;
    }
    static std::vector<ON_3dPoint> points(const CommandContext& ctx)
    {
        std::vector<ON_3dPoint> pts;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id)) {
                if (const auto* p = ON_Point::Cast(o->geometry.get())) pts.push_back(p->point);
                else if (const auto* pc = ON_PointCloud::Cast(o->geometry.get()))
                    for (int i = 0; i < pc->m_P.Count(); ++i) pts.push_back(pc->m_P[i]);
            }
        return pts;
    }
    Step fit(CommandContext& ctx)
    {
        const auto pts = points(ctx);
        if (pts.size() < 3) return cont(prompt(), "Select at least three points.");
        double off = 0;
        const auto c = fitCircle(pts, &off);
        if (!c) return cont(prompt(), "The points lie on a line; no circle fits them.");
        ctx.doc.clearSelection();
        if (m_sink) return m_sink(ctx, *c);  // card B-A: a base drawn this way
        ctx.doc.setSelection({ctx.doc.add(ON_ArcCurve(*c))});  // batch 27B: left selected, like Box
        char buf[96];
        std::snprintf(buf, sizeof buf, "Circle fitted to %zu points; the farthest is %s off it.", pts.size(),
                      lengthText(ctx.doc, off, 4).c_str());
        return done(buf);
    }
    CircleSink m_sink;
};

// ---------------------------------------------------------------- Line / Arc, Extension

class ExtensionCommand : public Command {
public:
    explicit ExtensionCommand(bool arc) : m_arc(arc) {}
    const char* name() const override { return m_arc ? "Arc" : "Line"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        const double tol = ctx.doc.absoluteTolerance();
        if (!m_end) {
            if (in.kind != Input::Kind::Curve || !in.object) return cont(prompt(), "Pick a curve near its end.");
            auto c = curveCopy(ctx.doc, in.object);
            if (!c) return cont(prompt(), "That is not a curve.");
            if (c->IsClosed()) return cont(prompt(), "A closed curve has no end to go on from.");
            const bool atEnd = in.point.DistanceTo(c->PointAtEnd()) < in.point.DistanceTo(c->PointAtStart());
            ON_3dPoint p;
            ON_3dVector d;
            endAndDirection(*c, atEnd, p, d);
            m_end = p, m_dir = d;
            ctx.lastPoint = p;
            return cont(prompt());
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) {
            if (!m_arc)
                if (auto n = parseNumber(in.text)) {
                    if (*n <= tol) return cont(prompt(), "The length must be greater than zero.");
                    ctx.doc.add(ON_LineCurve(*m_end, *m_end + *n * m_dir));
                    return done();
                }
            p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        }
        if (!p) return cont(prompt(), "Pick the end.");
        if (m_arc) {
            auto a = arcStartDirEnd(*m_end, m_dir, *p, tol);
            if (!a) return cont(prompt(), "That point lies on the curve's tangent line; pick another.");
            ctx.doc.add(ON_ArcCurve(*a));
            return done();
        }
        auto l = lineTo(*p, tol);
        if (!l) return cont(prompt(), "The line goes on ahead of the end; pick a point in front of it.");
        ctx.doc.add(ON_LineCurve(*l));
        return done();
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_end || !cursor.IsValid()) return pv;
        const double tol = ctx.doc.absoluteTolerance();
        pv.markers = {*m_end};
        if (m_arc) {
            if (auto a = arcStartDirEnd(*m_end, m_dir, cursor, tol)) {
                pv.shapes.push_back(arcPoints(*a));
                pv.readout = "R " + lengthText(ctx.doc, a->Radius());
            }
        } else if (auto l = lineTo(cursor, tol)) {
            pv.shapes.push_back({l->from, l->to});
            pv.readout = lengthText(ctx.doc, l->Length());
        }
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_end) {
            p.text = "Curve to go on from, near its end";
            p.pickCurve = true;
        } else {
            p.text = m_arc ? "End of arc" : "End of line or length";
            if (!m_arc) p.constrainTo = ON_Line(*m_end, *m_end + m_dir);
        }
        return p;
    }
    std::optional<ON_Line> lineTo(const ON_3dPoint& p, double tol) const
    {
        const double d = (p - *m_end) * m_dir;
        if (d <= tol) return std::nullopt;
        return ON_Line(*m_end, *m_end + d * m_dir);
    }
    bool m_arc;
    std::optional<ON_3dPoint> m_end;
    ON_3dVector m_dir = ON_3dVector::XAxis;
};

// ---------------------------------------------------------------- ByLine, ByArc, ... on their own

class PolylineOnlyCommand : public Command {
public:
    explicit PolylineOnlyCommand(const char* n) : m_name(n) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext&, const std::string&) override
    {
        return done(std::string(m_name) + " sets how Polyline draws its next segment: use it while Polyline runs.");
    }
    Step input(CommandContext&, const Input&) override { return done(); }

private:
    const char* m_name;
};

// ---------------------------------------------------------------- ContinueInterpCrv

class ContinueInterpCrvCommand : public Command {
public:
    const char* name() const override { return "ContinueInterpCrv"; }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        const double tol = ctx.doc.absoluteTolerance();
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_id) {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Curve || !in.object) return cont(prompt(), "Pick a curve near the end to continue.");
            auto c = curveCopy(ctx.doc, in.object);
            if (!c) return cont(prompt(), "That is not a curve.");
            if (c->IsClosed()) return cont(prompt(), "A closed curve has no end to continue.");
            m_id = ObjectId(in.object);
            m_curve = c;
            m_atEnd = in.point.DistanceTo(c->PointAtEnd()) < in.point.DistanceTo(c->PointAtStart());
            ctx.lastPoint = m_atEnd ? c->PointAtEnd() : c->PointAtStart();
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_more.empty()) return cancelled();
            auto c = continueThroughPoints(*m_curve, m_atEnd, m_more);
            if (!c || !ctx.doc.replace(m_id, *c)) return cont(prompt(), "These points do not make a curve.");
            return done();
        }
        if (in.kind == Input::Kind::Text && isOption(in.text, "undo")) {
            if (!m_more.empty()) m_more.pop_back();
            return cont(prompt());
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Pick the next point.");
        const ON_3dPoint prev = m_more.empty() ? (m_atEnd ? m_curve->PointAtEnd() : m_curve->PointAtStart()) : m_more.back();
        if (p->DistanceTo(prev) <= tol) return cont(prompt(), "That point repeats the previous one; pick another.");
        m_more.push_back(*p);
        ctx.lastPoint = *p;
        return cont(prompt());
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_curve) return pv;
        pv.markers = m_more;
        std::vector<ON_3dPoint> pts = m_more;
        if (cursor.IsValid()) pts.push_back(cursor);
        if (pts.empty()) return pv;
        if (auto c = continueThroughPoints(*m_curve, m_atEnd, pts)) {
            pv.curves.push_back(std::move(c));
            pv.highlight = true;
            pv.quiet = {m_id};
        }
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_id) {
            p.text = "Select curve near the end to continue";
            p.pickCurve = true;
            return p;
        }
        p.text = m_more.empty() ? "Next point" : "Next point. Press Enter when done";
        if (!m_more.empty()) p.options = {{"Undo", {}}};
        return p;
    }
    ObjectId m_id = 0;
    std::shared_ptr<const ON_Curve> m_curve;
    bool m_atEnd = true;
    std::vector<ON_3dPoint> m_more;
};

// ---------------------------------------------------------------- CurveThroughPtConvert, MoveCrv (on selected curves)

Prompt curvesPrompt(const char* text)
{
    Prompt p;
    p.text = text;
    p.selectObjects = true;
    p.selectKinds = SelectCurves;
    return p;
}

std::vector<ObjectId> selectedCurves(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && ON_Curve::Cast(o->geometry.get())) ids.push_back(id);
    return ids;
}

class CurveThroughPtConvertCommand : public Command {
public:
    const char* name() const override { return "CurveThroughPtConvert"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedCurves(ctx.doc).empty()) return run(ctx);
        return cont(curvesPrompt("Select control-point curves to convert. Press Enter when done"));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return selectedCurves(ctx.doc).empty() ? cancelled() : run(ctx);
        return cont(curvesPrompt("Select control-point curves to convert. Press Enter when done"));
    }

private:
    Step run(CommandContext& ctx)
    {
        size_t made = 0, failed = 0;
        for (ObjectId id : selectedCurves(ctx.doc)) {
            const auto* c = ON_Curve::Cast(ctx.doc.find(id)->geometry.get());
            auto n = curveThroughControlPoints(*c);
            if (n && ctx.doc.replace(id, *n)) ++made;
            else ++failed;
        }
        std::string msg = std::to_string(made) + (made == 1 ? " curve now passes its points." : " curves now pass their points.");
        if (failed) msg += " " + std::to_string(failed) + " could not be converted (too few points).";
        return done(msg);
    }
};

class MoveCrvCommand : public Command {
public:
    const char* name() const override { return "MoveCrv"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedCurves(ctx.doc).empty()) return take(ctx);
        return cont(curvesPrompt("Select planar curves to move along their normal. Press Enter when done"));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_ids.empty()) {
            if (in.kind == Input::Kind::Enter) return selectedCurves(ctx.doc).empty() ? cancelled() : take(ctx);
            return cont(curvesPrompt("Select planar curves to move along their normal. Press Enter when done"));
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        std::optional<double> d;
        if (in.kind == Input::Kind::Text) {
            d = parseNumber(in.text);
            if (!d)
                if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) d = distanceTo(*p);
        } else if (in.kind == Input::Kind::Point) {
            d = distanceTo(in.point);
        }
        if (!d) return cont(prompt(), "Type the distance or pick a point.");
        if (std::abs(*d) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The distance must not be zero.");
        for (size_t i = 0; i < m_ids.size(); ++i) {
            const Object* o = ctx.doc.find(m_ids[i]);
            if (!o) continue;
            std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
            g->Translate(*d * m_normals[i]);
            ctx.doc.replace(m_ids[i], *g);
        }
        std::string msg = std::to_string(m_ids.size()) + (m_ids.size() == 1 ? " curve moved " : " curves moved ") +
                          lengthText(ctx.doc, *d) + (m_ids.size() == 1 ? " along its normal." : " along their normal.");
        if (m_skipped) msg += " " + std::to_string(m_skipped) + " not planar, left where they were.";
        return done(msg);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_ids.empty() || !cursor.IsValid()) return pv;
        const double d = distanceTo(cursor);
        for (size_t i = 0; i < m_ids.size(); ++i)
            if (const Object* o = ctx.doc.find(m_ids[i]))
                if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
                    std::shared_ptr<ON_Curve> moved(c->DuplicateCurve());
                    moved->Translate(d * m_normals[i]);
                    pv.curves.push_back(moved);
                }
        pv.highlight = true;
        pv.guides.push_back({m_base, m_base + d * m_normals[0]});
        pv.readout = lengthText(ctx.doc, d);
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Distance to move along the curves' normal";
        p.constrainTo = ON_Line(m_base, m_base + m_normals[0]);
        return p;
    }
    Step take(CommandContext& ctx)
    {
        const double tol = ctx.doc.absoluteTolerance();
        m_skipped = 0;
        for (ObjectId id : selectedCurves(ctx.doc)) {
            ON_Plane pl;
            if (!curvePlane(*ON_Curve::Cast(ctx.doc.find(id)->geometry.get()), ctx.cplane, tol, pl)) {
                ++m_skipped;
                continue;
            }
            if (m_ids.empty()) m_base = ON_Curve::Cast(ctx.doc.find(id)->geometry.get())->PointAtStart();
            m_ids.push_back(id);
            m_normals.push_back(pl.zaxis);
        }
        if (m_ids.empty()) return {Step::State::Cancelled, {}, "None of the curves is planar; MoveCrv moves planar curves."};
        return cont(prompt());
    }
    double distanceTo(const ON_3dPoint& p) const { return (p - m_base) * m_normals[0]; }
    std::vector<ObjectId> m_ids;
    std::vector<ON_3dVector> m_normals;
    ON_3dPoint m_base = ON_3dPoint::Origin;
    size_t m_skipped = 0;
};

// ---------------------------------------------------------------- CullControlPolygon, ShowEndsOff

class CullControlPolygonCommand : public Command {
public:
    const char* name() const override { return "CullControlPolygon"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext&, const std::string& args) override
    {
        const std::string a = lower(args);
        bool& on = cullControlPolygon();
        if (a == "on" || a == "yes") on = true;
        else if (a == "off" || a == "no") on = false;
        else on = !on;
        return done(on ? "CullControlPolygon is on: the control polygon facing away is not drawn."
                       : "CullControlPolygon is off: the whole control polygon is drawn.");
    }
    Step input(CommandContext&, const Input&) override { return done(); }
};

class ShowEndsOffCommand : public Command {
public:
    const char* name() const override { return "ShowEndsOff"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext&, const std::string&) override
    {
        auto& kept = keptShowEnds();
        const size_t n = kept.size();
        kept.clear();
        return done(n ? "Curve ends no longer shown." : "No curve ends were shown.");
    }
    Step input(CommandContext&, const Input&) override { return done(); }
};

}  // namespace

std::unique_ptr<Command> makeTangentCircle(TangentWay way, CircleSink sink) { return std::make_unique<TangentCircleCommand>(way, std::move(sink)); }
std::unique_ptr<Command> makeCircleAroundCurve(CircleSink sink) { return std::make_unique<CircleAroundCurveCommand>(std::move(sink)); }
std::unique_ptr<Command> makeCircleFitPoints(CircleSink sink) { return std::make_unique<CircleFitPointsCommand>(std::move(sink)); }
std::unique_ptr<Command> makeExtension(bool arc) { return std::make_unique<ExtensionCommand>(arc); }

std::vector<PreviewMarks> keptEndMarks(const Document& doc)
{
    PreviewMarks m;
    m.color = ON_Color(230, 0, 140);
    for (std::uint64_t id : keptShowEnds())
        if (const Object* o = doc.find(ObjectId(id)); o && doc.isVisible(*o))
            if (const auto* c = ON_Curve::Cast(o->geometry.get()); c && !c->IsClosed()) {
                m.dots.push_back(c->PointAtStart());
                m.dots.push_back(c->PointAtEnd());
            }
    if (m.dots.empty()) return {};
    return {m};
}

}  // namespace dn

DN_COMMAND("ByLine", dn::PolylineOnlyCommand("ByLine"))
DN_COMMAND("ByArc", dn::PolylineOnlyCommand("ByArc"))
DN_COMMAND("ByArcToPoint", dn::PolylineOnlyCommand("ByArcToPoint"))
DN_COMMAND("ByArcWithCenter", dn::PolylineOnlyCommand("ByArcWithCenter"))
DN_COMMAND("ContinueInterpCrv", dn::ContinueInterpCrvCommand())
DN_COMMAND("CurveThroughPtConvert", dn::CurveThroughPtConvertCommand())
DN_COMMAND("MoveCrv", dn::MoveCrvCommand())
DN_COMMAND("CullControlPolygon", dn::CullControlPolygonCommand())
DN_COMMAND("ShowEndsOff", dn::ShowEndsOffCommand())
