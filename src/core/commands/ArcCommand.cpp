// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ArcCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/ArcMath.h"
#include "core/commands/DrawPartialsCommands.h"
#include "core/PointInput.h"
#include "core/Tr.h"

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

PreviewPolyline arcPoints(const ON_Arc& a)
{
    return arcGuide(a.Center(), a.Normal(), a.StartPoint() - a.Center(), a.Radius(), a.AngleRadians());
}

std::string degrees(double radians)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f°", radians * 180.0 / ON_PI);
    return buf;
}

}  // namespace

Prompt ArcCommand::prompt() const
{
    Prompt p;
    const size_t n = m_points.size();
    switch (m_mode) {
    case Mode::CenterStartAngle:
        if (n == 0) {
            p.text = tr("Center of arc");
            p.options = {{"3Point", {}}, {"StartEnd", {}}, {"Tangent", {}}, {"Extension", {}}};
        } else {
            p.text = n == 1 ? tr("Start of arc") : tr("End point or angle");
        }
        break;
    case Mode::ThreePoint:
        p.text = n == 0 ? tr("Start of arc") : n == 1 ? tr("Point on arc") : tr("End of arc");
        break;
    case Mode::StartDirEnd:
        p.text = n == 0 ? tr("Start of arc") : !m_dir ? tr("Direction at start") : tr("End of arc");
        break;
    case Mode::StartEnd:
        if (n < 2) {
            p.text = n == 0 ? tr("Start of arc") : tr("End of arc");
            break;
        }
        switch (m_third) {
        case Third::Point: p.text = tr("Point on arc"); break;
        case Third::Direction: p.text = tr("Direction at start"); break;
        case Third::Radius: p.text = m_radius ? tr("Side of arc") : tr("Radius"); break;
        }
        if (m_third != Third::Point) p.options.push_back({"Point", {}});
        if (m_third != Third::Direction) p.options.push_back({"Direction", {}});
        if (m_third != Third::Radius) p.options.push_back({"Radius", {}});
        break;
    }
    return p;
}

bool ArcCommand::option(const std::string& typed)
{
    const size_t n = m_points.size();
    if (m_mode == Mode::CenterStartAngle && n == 0) {
        if (isOption(typed, "3point")) {
            m_mode = Mode::ThreePoint;
            return true;
        }
        if (isOption(typed, "startend")) {
            m_mode = Mode::StartEnd;
            return true;
        }
    }
    if (m_mode == Mode::StartEnd && n == 2) {
        const Third before = m_third;
        if (isOption(typed, "point")) m_third = Third::Point;
        else if (isOption(typed, "direction")) m_third = Third::Direction;
        else if (isOption(typed, "radius")) m_third = Third::Radius;
        else return false;
        if (m_third != before) m_radius.reset();
        return true;
    }
    return false;
}

Step ArcCommand::start(CommandContext& ctx, const std::string& args)
{
    // Menu entries pass the way of drawing, e.g. "Start, End, Radius".
    const std::string a = lower(args);
    std::string msg;
    // docs/commands/draw_partials_finish.md: the tangent ways and Extension.
    if (a.find("tangent, tangent") != std::string::npos || a == "ttr") m_sub = makeTangentCircle(TangentWay::ArcTTR);
    else if (a.find("tangent") != std::string::npos) m_sub = makeTangentCircle(TangentWay::ArcTangent);
    else if (a.find("extension") != std::string::npos) m_sub = makeExtension(true);
    if (m_sub) return m_sub->start(ctx, args);
    if (a.rfind("start, direction", 0) == 0) {
        m_mode = Mode::StartDirEnd;
        return cont(prompt());
    }
    // "Point on arc, End" (the right click of "Start, End, Point on arc"): start, a point on the arc, end.
    if (a == "start, point, end" || a == "point on arc, end") m_mode = Mode::ThreePoint;
    else if (a.rfind("start, end", 0) == 0) {
        m_mode = Mode::StartEnd;
        if (a.find("direction") != std::string::npos) m_third = Third::Direction;
        else if (a.find("radius") != std::string::npos) m_third = Third::Radius;
    } else if (!a.empty() && a != "center, start, angle")
        msg = tr("Arc, %1: not implemented yet; drawing by center, start and angle.", args);
    return cont(prompt(), msg);
}

double ArcCommand::sweepTo(const CommandContext&, const ON_3dPoint& p) const
{
    // The angle of p around the center from the start direction, taken in (-pi, pi], then moved by
    // whole turns to be nearest the last tracked sweep, so the arc grows past 180 degrees.
    const ON_3dPoint& c = m_points[0];
    ON_3dVector x = m_points[1] - c, v = p - c;
    x -= (x * m_normal) * m_normal;
    v -= (v * m_normal) * m_normal;
    double a = std::atan2(ON_CrossProduct(x, v) * m_normal, x * v);
    double best = a;
    for (double k : {-1.0, 1.0}) {
        const double b = a + k * 2 * ON_PI;
        if (std::abs(b - m_sweep) < std::abs(best - m_sweep)) best = b;
    }
    return std::clamp(best, -2 * ON_PI, 2 * ON_PI);
}

std::optional<ON_Arc> ArcCommand::arcWith(const CommandContext& ctx, const ON_3dPoint& p) const
{
    const double tol = ctx.doc.absoluteTolerance();
    if (m_points.size() != 2) return std::nullopt;
    const ON_3dPoint &a = m_points[0], &b = m_points[1];
    switch (m_mode) {
    case Mode::CenterStartAngle: return arcCenterStartAngle(a, b, sweepTo(ctx, p), m_normal, tol);
    case Mode::ThreePoint: return arcStartPointEnd(a, b, p, tol);
    case Mode::StartDirEnd: return std::nullopt;
    case Mode::StartEnd:
        switch (m_third) {
        case Third::Point: return arcStartPointEnd(a, p, b, tol);
        case Third::Direction: return arcStartDirEnd(a, p - a, b, tol);
        case Third::Radius:
            if (!m_radius) return std::nullopt;
            return arcStartEndRadius(a, b, *m_radius, p, ctx.cplane, tol);
        }
    }
    return std::nullopt;
}

Step ArcCommand::finish(CommandContext& ctx, const ON_Arc& a)
{
    ctx.doc.setSelection({ctx.doc.add(ON_ArcCurve(a))});  // batch 27B: left selected, like Box
    return {Step::State::Done, {}, {}};
}

Step ArcCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_sub) return m_sub->input(ctx, in);
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (m_mode == Mode::CenterStartAngle && m_points.empty() && in.kind == Input::Kind::Text &&
        (isOption(in.text, "tangent") || isOption(in.text, "extension"))) {
        m_sub = isOption(in.text, "tangent") ? makeTangentCircle(TangentWay::ArcTangent) : makeExtension(true);
        return m_sub->start(ctx, {});
    }
    if (m_mode == Mode::StartDirEnd) {
        // Start, then the direction leaving it, then the end.
        const double tol0 = ctx.doc.absoluteTolerance();
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
        if (m_points.empty()) {
            m_points.push_back(*p);
            ctx.lastPoint = p;
            return cont(prompt());
        }
        if (!m_dir) {
            ON_3dVector d = *p - m_points[0];
            if (d.Length() <= tol0 || !d.Unitize()) return cont(prompt(), tr("The direction needs a point away from the start."));
            m_dir = d;
            return cont(prompt());
        }
        if (auto a = arcStartDirEnd(m_points[0], *m_dir, *p, tol0)) return finish(ctx, *a);
        return cont(prompt(), tr("That point lies on the start direction; pick another."));
    }
    const double tol = ctx.doc.absoluteTolerance();
    const size_t n = m_points.size();

    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else {
        if (option(in.text)) return cont(prompt());
        if (n == 2 && (m_mode == Mode::CenterStartAngle || (m_mode == Mode::StartEnd && m_third == Third::Radius && !m_radius))) {
            if (auto num = parseNumber(in.text)) {
                if (m_mode == Mode::CenterStartAngle) {
                    if (auto a = arcCenterStartAngle(m_points[0], m_points[1], *num * ON_PI / 180.0, m_normal, tol))
                        return finish(ctx, *a);
                    return cont(prompt(), tr("The angle must not be zero or a whole turn."));
                }
                const double half = 0.5 * m_points[0].DistanceTo(m_points[1]);
                if (*num < half - tol) {
                    return cont(prompt(), tr("The radius must be at least half the distance between the points (%1).",
                                             lengthText(ctx.doc, half)));
                }
                m_radius = *num;
                return cont(prompt());
            }
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
        ctx.lastPoint = point;
    }

    if (n < 2) {
        if (n == 1) {
            if (point->DistanceTo(m_points[0]) <= tol)
                return cont(prompt(), tr("That point repeats the previous one; pick another."));
            if (m_mode == Mode::CenterStartAngle) {
                ON_3dVector v = *point - m_points[0];
                v -= (v * m_normal) * m_normal;
                if (v.Length() <= tol) return cont(prompt(), tr("The start must be away from the center; pick another."));
            }
        } else if (m_mode == Mode::CenterStartAngle) {
            m_normal = ctx.cplane.zaxis;
        }
        m_points.push_back(*point);
        m_sweep = 0;
        return cont(prompt());
    }
    if (m_mode == Mode::StartEnd && m_third == Third::Radius && !m_radius)
        return cont(prompt(), tr("Type the radius."));
    if (auto a = arcWith(ctx, *point)) return finish(ctx, *a);
    if (m_mode == Mode::CenterStartAngle) return cont(prompt(), tr("The arc would have no angle; pick another point."));
    if (m_mode == Mode::StartEnd && m_third == Third::Direction)
        return cont(prompt(), tr("The direction runs along the line between the points; pick another."));
    return cont(prompt(), tr("The points are on one line; pick another."));
}

Preview ArcCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (m_sub) return m_sub->preview(ctx, cursor);
    Preview pv;
    if (m_points.empty() || !cursor.IsValid()) return pv;
    if (m_mode == Mode::StartDirEnd) {
        pv.markers = m_points;
        if (!m_dir) {
            pv.guides = {{m_points[0], cursor}};
        } else if (auto a = arcStartDirEnd(m_points[0], *m_dir, cursor, ctx.doc.absoluteTolerance())) {
            pv.guides = {{m_points[0], m_points[0] + *m_dir * std::max(1.0, cursor.DistanceTo(m_points[0]))}};
            pv.shapes = {arcPoints(*a)};
            pv.readout = "R " + lengthText(ctx.doc, a->Radius());
        }
        return pv;
    }
    pv.markers = m_points;
    if (m_points.size() == 1) {
        pv.guides = {{m_points[0], cursor}};
        if (m_mode == Mode::CenterStartAngle) {
            ON_3dVector v = cursor - m_points[0];
            v -= (v * m_normal) * m_normal;
            if (v.Length() > ctx.doc.absoluteTolerance()) {
                pv.guides.push_back(circleGuide(m_points[0], m_normal, v, v.Length()));
                pv.readout = "R " + lengthText(ctx.doc, v.Length());
            }
        }
        return pv;
    }
    if (m_mode == Mode::CenterStartAngle) {
        m_sweep = sweepTo(ctx, cursor);  // follow the cursor
        pv.guides = {{m_points[0], m_points[1]}, {m_points[0], cursor}};
        pv.readout = degrees(m_sweep);
    } else if (m_mode == Mode::StartEnd && m_third == Third::Direction) {
        pv.guides = {{m_points[0], cursor}};
    }
    if (auto a = arcWith(ctx, cursor)) {
        pv.shapes = {arcPoints(*a)};
        if (m_mode != Mode::CenterStartAngle) pv.readout = "R " + lengthText(ctx.doc, a->Radius());
    }
    return pv;
}

}  // namespace dn
