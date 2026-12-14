// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "EllipseCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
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
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

int s_pointCount = 12;  // Deformable's control points, kept while the program runs (item 4)

// `v` with its part along `n` taken out.
ON_3dVector across(ON_3dVector v, const ON_3dVector& n) { return v - (v * n) * n; }

PreviewPolyline ellipsePoints(const EllipseShape& e)
{
    PreviewPolyline pts;
    for (int i = 0; i <= 96; ++i) {
        const double t = 2 * ON_PI * i / 96;
        pts.push_back(e.plane.origin + e.a * std::cos(t) * e.plane.xaxis + e.b * std::sin(t) * e.plane.yaxis);
    }
    return pts;
}

}  // namespace

std::unique_ptr<ON_Curve> ellipseCurve(const EllipseShape& e, bool deformable, int points)
{
    if (!deformable) {
        auto nc = std::make_unique<ON_NurbsCurve>();
        if (!ON_Ellipse(e.plane, e.a, e.b).GetNurbForm(*nc)) return nullptr;
        return nc;
    }
    // A uniform periodic cubic passes through (P[i-1] + 4 P[i] + P[i+1]) / 6 at its knots: control points on
    // an ellipse grown by 6 / (4 + 2 cos(2 pi / n)) put those points on the ellipse itself.
    const int n = std::max(points, 4);
    const double grow = 6.0 / (4.0 + 2.0 * std::cos(2 * ON_PI / n));
    std::vector<ON_3dPoint> cv;
    for (int i = 0; i < n; ++i) {
        const double t = 2 * ON_PI * i / n;
        cv.push_back(e.plane.origin + grow * (e.a * std::cos(t) * e.plane.xaxis + e.b * std::sin(t) * e.plane.yaxis));
    }
    return curveFromControlPoints(cv, 3, true);
}

std::pair<ON_3dPoint, ON_3dPoint> ellipseFoci(const EllipseShape& e)
{
    const double c = std::sqrt(std::abs(e.a * e.a - e.b * e.b));
    const ON_3dVector along = e.a >= e.b ? e.plane.xaxis : e.plane.yaxis;
    return {e.plane.origin - c * along, e.plane.origin + c * along};
}

Prompt EllipseCommand::prompt() const
{
    Prompt p;
    const size_t n = m_points.size();
    if (m_askCount) {
        char buf[48];
        std::snprintf(buf, sizeof buf, "Number of control points <%d>", s_pointCount);
        p.text = buf;
        return p;
    }
    if (m_around && !m_aroundPlane) {
        p.text = m_baseOnly ? "Curve to draw the ellipsoid around (click where its centre goes)"
                            : "Curve to draw the ellipse around (click where its centre goes)";
        p.pickCurve = true;
        return p;
    }
    switch (m_mode) {
    case Mode::Center: p.text = n == 0 ? (m_baseOnly ? "Center of ellipsoid" : "Ellipse center") : n == 1 ? "End of first axis" : "End of second axis"; break;
    case Mode::Diameter: p.text = n == 0 ? "Start of first axis" : n == 1 ? "End of first axis" : "End of second axis"; break;
    case Mode::Corner: p.text = n == 0 ? "First corner of the ellipse's rectangle" : "Other corner"; break;
    case Mode::Foci: p.text = n == 0 ? "First focus" : n == 1 ? "Second focus" : "Point on ellipse"; break;
    }
    if (n == 0) {
        if (m_mode != Mode::Corner) p.options.push_back({"Vertical", m_vertical ? "Yes" : "No"});
        if (m_mode != Mode::Diameter) p.options.push_back({"Diameter", {}});
        if (m_mode != Mode::Foci) p.options.push_back({"FromFoci", {}});
        if (m_mode != Mode::Corner) p.options.push_back({"Corner", {}});
        if (!m_baseOnly) {
            p.options.push_back({"Deformable", m_deformable ? "Yes" : "No"});
            if (m_deformable) p.options.push_back({"PointCount", std::to_string(s_pointCount)});
            p.options.push_back({"MarkFoci", m_markFoci ? "Yes" : "No"});
        }
    }
    return p;
}

bool EllipseCommand::option(const std::string& typed)
{
    if (!m_points.empty()) return false;
    if (m_mode != Mode::Corner && isOption(typed, "vertical")) m_vertical = !m_vertical;
    else if (m_mode != Mode::Diameter && isOption(typed, "diameter")) m_mode = Mode::Diameter;
    else if (m_mode != Mode::Foci && isOption(typed, "fromfoci")) m_mode = Mode::Foci;
    else if (m_mode != Mode::Corner && isOption(typed, "corner")) {
        m_mode = Mode::Corner;
        m_vertical = false;
    } else if (!m_baseOnly && isOption(typed, "deformable")) m_deformable = !m_deformable;
    else if (!m_baseOnly && m_deformable && isOption(typed, "pointcount")) m_askCount = true;
    else if (!m_baseOnly && isOption(typed, "markfoci")) m_markFoci = !m_markFoci;
    else return false;
    return true;
}

Step EllipseCommand::start(CommandContext&, const std::string& args)
{
    const std::string a = lower(args);
    if (a.find("diameter") != std::string::npos) m_mode = Mode::Diameter;
    else if (a.find("corner") != std::string::npos) m_mode = Mode::Corner;
    else if (a.find("foci") != std::string::npos) m_mode = Mode::Foci;
    if (a.find("deformable") != std::string::npos) m_deformable = true;
    if (a.find("vertical") != std::string::npos) m_vertical = true;
    // AroundCurve (card B-A): the centre on a curve, the ellipse square to the curve there; then the two axes.
    if (a.find("around") != std::string::npos) {
        m_around = true;
        m_mode = Mode::Center;
        m_vertical = false;
    }
    return cont(prompt());
}

Step EllipseCommand::input(CommandContext& ctx, const Input& in)
{
    if (!m_around) return inputInPlane(ctx, in);
    if (!m_aroundPlane) {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        const Object* o = in.kind == Input::Kind::Curve && in.object ? ctx.doc.find(ObjectId(in.object)) : nullptr;
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cont(prompt(), "Pick a curve.");
        const double t = closestParameter(*c, in.point);
        ON_3dVector tan = c->TangentAt(t);
        if (!tan.Unitize()) return cont(prompt(), "The curve has no direction there; pick another point.");
        m_aroundPlane = ON_Plane(c->PointAt(t), tan);
        m_points = {m_aroundPlane->origin};
        return cont(prompt());
    }
    // The axes are drawn in the plane square to the curve, as if it were the construction plane.
    const ON_Plane keep = ctx.cplane;
    ctx.cplane = *m_aroundPlane;
    Step s = inputInPlane(ctx, in);
    ctx.cplane = keep;
    return s;
}

bool EllipseCommand::firstAxis(const CommandContext& ctx, ON_3dPoint& center, ON_3dVector& dir, double& a) const
{
    const double tol = ctx.doc.absoluteTolerance();
    if (m_points.size() < 2) return false;
    // The first axis lies in the construction plane (at the first point's height).
    ON_3dVector d = across(m_points[1] - m_points[0], ctx.cplane.zaxis);
    if (m_mode == Mode::Center) {
        center = m_points[0];
        a = d.Length();
    } else {
        center = m_points[0] + 0.5 * d;
        a = 0.5 * d.Length();
    }
    if (a <= tol || !d.Unitize()) return false;
    dir = d;
    return true;
}

std::optional<EllipseShape> EllipseCommand::shapeWith(const CommandContext& ctx, const ON_3dPoint& p) const
{
    const double tol = ctx.doc.absoluteTolerance();
    const ON_Plane& cp = ctx.cplane;
    EllipseShape e;
    switch (m_mode) {
    case Mode::Center:
    case Mode::Diameter: {
        ON_3dPoint c;
        ON_3dVector x;
        double a = 0;
        if (!firstAxis(ctx, c, x, a)) return std::nullopt;
        // The second axis: across the first, in the construction plane (or along its normal when Vertical);
        // only the distance from the first axis counts.
        const ON_3dVector y = m_vertical ? cp.zaxis : ON_CrossProduct(cp.zaxis, x);
        e = {ON_Plane(c, x, y), a, std::abs((p - c) * y)};
        break;
    }
    case Mode::Corner: {
        if (m_points.size() != 1) return std::nullopt;
        const ON_3dVector d = across(p - m_points[0], cp.zaxis);
        const double w = d * cp.xaxis, h = d * cp.yaxis;
        e = {ON_Plane(m_points[0] + 0.5 * d, cp.xaxis, cp.yaxis), 0.5 * std::abs(w), 0.5 * std::abs(h)};
        break;
    }
    case Mode::Foci: {
        if (m_points.size() != 2) return std::nullopt;
        const ON_3dPoint f1 = m_points[0], f2 = m_points[1], c = 0.5 * (f1 + f2);
        const double half = 0.5 * f1.DistanceTo(f2);
        const double a = 0.5 * (p.DistanceTo(f1) + p.DistanceTo(f2));
        ON_3dVector x = f2 - f1;
        if (!x.Unitize()) x = cp.xaxis;
        // The ellipse's plane holds both foci and the point (or, with the point on their line, the
        // construction plane's normal across them; Vertical: upright).
        ON_3dVector y = m_vertical ? cp.zaxis : across(p - c, x);
        if (m_vertical) y = across(y, x);
        if (!y.Unitize()) {
            y = across(m_vertical ? cp.zaxis : ON_CrossProduct(cp.zaxis, x), x);
            if (!y.Unitize()) return std::nullopt;
        }
        e = {ON_Plane(c, x, y), a, std::sqrt(std::max(0.0, a * a - half * half))};
        break;
    }
    }
    if (!(e.a > tol) || !(e.b > tol) || !e.plane.IsValid()) return std::nullopt;
    return e;
}

Step EllipseCommand::finish(CommandContext& ctx, const EllipseShape& e)
{
    if (m_baseOnly) {
        m_base = e;
        return {Step::State::Done, {}, {}};
    }
    auto curve = ellipseCurve(e, m_deformable, s_pointCount);
    if (!curve) return cont(prompt(), "Could not make that ellipse.");
    const ObjectId made = ctx.doc.add(*curve);
    if (m_markFoci) {
        const auto [f1, f2] = ellipseFoci(e);
        ctx.doc.add(ON_Point(f1));
        if (f2.DistanceTo(f1) > ctx.doc.absoluteTolerance()) ctx.doc.add(ON_Point(f2));
    }
    ctx.doc.setSelection({made});  // batch 27B: left selected, like Box
    return {Step::State::Done, {}, {}};
}

Step EllipseCommand::inputInPlane(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_askCount) {
        if (in.kind == Input::Kind::Enter) {
            m_askCount = false;
            return cont(prompt());
        }
        const auto n = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!n || *n < 4 || std::abs(*n - std::round(*n)) > 1e-9) return cont(prompt(), "Type a whole number, 4 or more.");
        s_pointCount = int(std::round(*n));
        m_askCount = false;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else {
        if (option(in.text)) return cont(prompt());
        if (auto n = parseNumber(in.text)) {
            // A typed half axis: the first along the construction plane's x axis, the second at once.
            const size_t k = m_points.size();
            if (m_mode == Mode::Center && k == 1) {
                if (*n <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The axis must be longer than zero.");
                m_points.push_back(m_points[0] + *n * ctx.cplane.xaxis);
                return cont(prompt());
            }
            if ((m_mode == Mode::Center || m_mode == Mode::Diameter) && k == 2) {
                ON_3dPoint c;
                ON_3dVector x;
                double a = 0;
                if (*n > ctx.doc.absoluteTolerance() && firstAxis(ctx, c, x, a)) {
                    const ON_3dVector y = m_vertical ? ctx.cplane.zaxis : ON_CrossProduct(ctx.cplane.zaxis, x);
                    if (auto e = shapeWith(ctx, c + *n * y)) return finish(ctx, *e);
                }
                return cont(prompt(), "The axis must be longer than zero.");
            }
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = point;
    }
    const size_t needed = m_mode == Mode::Corner ? 1 : 2;
    if (m_points.size() < needed) {
        if (!m_points.empty() && point->DistanceTo(m_points.back()) <= ctx.doc.absoluteTolerance() && m_mode != Mode::Foci)
            return cont(prompt(), "That point repeats the previous one; pick another.");
        m_points.push_back(*point);
        if (m_points.size() == 2 && m_mode != Mode::Foci) {
            ON_3dPoint c;
            ON_3dVector x;
            double a = 0;
            if (!firstAxis(ctx, c, x, a)) {
                m_points.pop_back();
                return cont(prompt(), "The axis must be longer than zero.");
            }
        }
        return cont(prompt());
    }
    if (auto e = shapeWith(ctx, *point)) return finish(ctx, *e);
    return cont(prompt(), "The ellipse would be flat; pick another point.");
}

Preview EllipseCommand::previewInPlane(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_points.empty() || !cursor.IsValid() || m_askCount) return pv;
    pv.markers = m_points;
    if (auto e = shapeWith(ctx, cursor)) {
        pv.shapes = {ellipsePoints(*e)};
        pv.guides = {{e->plane.origin - e->a * e->plane.xaxis, e->plane.origin + e->a * e->plane.xaxis},
                     {e->plane.origin - e->b * e->plane.yaxis, e->plane.origin + e->b * e->plane.yaxis}};
        pv.readout = lengthText(ctx.doc, e->a) + " × " + lengthText(ctx.doc, e->b);
    } else if (m_points.size() == 1 && m_mode != Mode::Corner) {
        pv.guides = {{m_points[0], cursor}};
    }
    return pv;
}

Preview EllipseCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (!m_around) return previewInPlane(ctx, cursor);
    if (!m_aroundPlane) return {};
    CommandContext c = ctx;
    c.cplane = *m_aroundPlane;
    return previewInPlane(c, cursor);
}

}  // namespace dn
