// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CircleCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/PointInput.h"
#include "core/Tr.h"
#include "core/DrawPartials.h"
#include "core/commands/DrawPartialsCommands.h"

namespace dn {

namespace {

// "Center of base" (cylinder, cone), "Center of torus": the circle drawn as the base of another command's object.
std::string centerOf(const std::string& noun)
{
    if (noun == "base") return tr("Center of base");
    if (noun == "torus") return tr("Center of torus");
    return tr("Center of %1", noun);
}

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

PreviewPolyline circlePoints(const ON_Circle& c)
{
    return circleGuide(c.Center(), c.Normal(), c.Plane().xaxis, c.Radius());
}

// A plane through `origin` whose x axis is `x` and whose y axis is the cplane normal (an upright circle).
// When `x` has no horizontal part, the cplane x axis is used.
ON_Plane uprightPlane(const ON_Plane& cplane, const ON_3dPoint& origin, ON_3dVector x)
{
    const ON_3dVector z = cplane.zaxis;
    x -= (x * z) * z;
    if (!x.Unitize()) x = cplane.xaxis;
    return ON_Plane(origin, x, z);
}

}  // namespace

Prompt CircleCommand::prompt() const
{
    Prompt p;
    const size_t n = m_points.size();
    switch (m_mode) {
    case Mode::CenterRadius:
        if (n == 0) {
            p.text = m_sphere ? tr("Center of sphere") : m_baseOnly ? centerOf(m_noun) : tr("Center of circle");
            if (m_sphere) p.options = {{"Diameter", {}}, {"3Point", {}}};
            else {
                p.options = {{"Vertical", m_vertical ? "Yes" : "No"}, {"2Point", {}}, {"3Point", {}}};
                // Card 75F (F10): Deformable (a NURBS curve of Circle's own) only on Circle: a solid's base (Cylinder,
                // Cone, Tube, Torus and their mesh and SubD forms) is a true circle, and option() refuses it there.
                if (!m_baseOnly) {
                    p.options.insert(p.options.begin(), {"Deformable", m_deformable ? "Yes" : "No"});
                    if (m_deformable)
                        p.options.insert(p.options.begin() + 1, {{"Degree", std::to_string(m_degree)}, {"PointCount", std::to_string(m_count)}});
                }
                if (m_axisOption) p.options.insert(p.options.begin(), {"Axis", std::string(1, m_axis)});
                if (!m_baseOnly)
                    for (const char* o : {"Tangent", "AroundCurve", "FitPoints"}) p.options.push_back({o, {}});
            }
            if (m_ask) {
                p.text = m_ask == 1 ? tr("Degree of the deformable circle") : tr("Number of control points");
                p.options.clear();
            }
        } else {
            p.text = m_diameter ? tr("Diameter") : tr("Radius");
            p.options = {{m_diameter ? "Radius" : "Diameter", {}}};
        }
        break;
    case Mode::TwoPoint:
        p.text = n == 0 ? tr("Start of diameter") : tr("End of diameter");
        if (n == 0 && !m_sphere) p.options = {{"Vertical", m_vertical ? "Yes" : "No"}};
        if (n == 0 && m_axisOption) p.options.insert(p.options.begin(), {"Axis", std::string(1, m_axis)});
        break;
    case Mode::ThreePoint:
        p.text = n == 0 ? tr("First point on circle") : n == 1 ? tr("Second point on circle") : tr("Third point on circle");
        break;
    }
    return p;
}

bool CircleCommand::option(const std::string& typed)
{
    const size_t n = m_points.size();
    if (n == 0 && !m_sphere && !m_baseOnly && m_mode == Mode::CenterRadius) {
        if (isOption(typed, "deformable")) {
            m_deformable = !m_deformable;
            return true;
        }
        if (m_deformable && isOption(typed, "degree")) {
            m_ask = 1;
            return true;
        }
        if (m_deformable && isOption(typed, "pointcount")) {
            m_ask = 2;
            return true;
        }
    }
    if (n == 0 && m_sphere && m_mode == Mode::CenterRadius && isOption(typed, "diameter")) {
        m_mode = Mode::TwoPoint;  // the two ends of a diameter
        return true;
    }
    // Batch 29B: Axis=X|Y|Z (Axis alone goes Z, X, Y round).
    if (n == 0 && m_axisOption && m_mode != Mode::ThreePoint) {
        const std::string t = lower(typed);
        const size_t eq = t.find('=');
        const std::string head = t.substr(0, eq);
        if (head.size() >= 2 && std::string("axis").rfind(head, 0) == 0) {
            if (eq == std::string::npos) m_axis = m_axis == 'Z' ? 'X' : m_axis == 'X' ? 'Y' : 'Z';
            else if (t.size() == eq + 2 && (t[eq + 1] == 'x' || t[eq + 1] == 'y' || t[eq + 1] == 'z'))
                m_axis = char(std::toupper(static_cast<unsigned char>(t[eq + 1])));
            else
                return false;
            if (m_axis != 'Z') m_vertical = false;
            return true;
        }
    }
    if (n == 0 && !m_sphere && m_mode != Mode::ThreePoint && isOption(typed, "vertical")) {
        m_vertical = !m_vertical;
        if (m_vertical) m_axis = 'Z';
        return true;
    }
    if (n == 0 && m_mode == Mode::CenterRadius) {
        if (isOption(typed, "2point")) {
            m_mode = Mode::TwoPoint;
            return true;
        }
        if (isOption(typed, "3point")) {
            m_mode = Mode::ThreePoint;
            return true;
        }
    }
    if (n == 1 && m_mode == Mode::CenterRadius &&
        (isOption(typed, m_diameter ? "radius" : "diameter"))) {
        m_diameter = !m_diameter;
        return true;
    }
    return false;
}

Step CircleCommand::start(CommandContext& ctx, const std::string& args)
{
    // Menu entries pass the way of drawing, e.g. "2 Points".
    const std::string a = lower(args);
    std::string msg;
    // docs/commands/draw_partials_finish.md: the ways run by their own command.
    if (a.find("around curve") != std::string::npos || a == "aroundcurve") m_sub = makeCircleAroundCurve(baseSink());
    else if (a.find("tangent, tangent") != std::string::npos) m_sub = makeTangentCircle(TangentWay::CircleTTR, baseSink());
    else if (a.find("tangent") != std::string::npos) m_sub = makeTangentCircle(TangentWay::CircleTangent, baseSink());
    else if (a.find("fit points") != std::string::npos || a == "fitpoints") m_sub = makeCircleFitPoints(baseSink());
    if (m_sub) return m_sub->start(ctx, args);
    if (a.find("deformable") != std::string::npos) {
        m_deformable = true;
        return cont(prompt());
    }
    // "Diameter" (also "Vertical to CPlane: diameter"): the two ends of a diameter, as 2Point.
    if (a.find("2 point") != std::string::npos || a.find("2point") != std::string::npos || a.find("diameter") != std::string::npos)
        m_mode = Mode::TwoPoint;
    else if (a.find("3 point") != std::string::npos || a.find("3point") != std::string::npos) m_mode = Mode::ThreePoint;
    else if (!a.empty() && a.find("center") == std::string::npos && a.find("vertical") == std::string::npos)
        msg = tr("Circle, %1: not implemented yet; drawing by center and radius.", args);
    // Card 58F: "Vertical" from the menu, and Vertical=Yes / Vertical=No given with the name (the prompt offers it).
    if (a.find("vertical") != std::string::npos) m_vertical = a.find("vertical=no") == std::string::npos;
    return cont(prompt(), msg);
}

std::optional<ON_Circle> CircleCommand::circleWith(const CommandContext& ctx, const ON_3dPoint& p) const
{
    const double tol = ctx.doc.absoluteTolerance();
    const ON_Plane& cp = ctx.cplane;
    ON_Circle c;
    switch (m_mode) {
    case Mode::CenterRadius: {
        if (m_points.size() != 1) return std::nullopt;
        const ON_3dPoint& center = m_points[0];
        if (m_vertical) {
            const double r = p.DistanceTo(center);
            if (r <= tol) return std::nullopt;
            c = ON_Circle(uprightPlane(cp, center, p - center), r);
        } else {
            // The radius is measured in the construction plane through the center (square to Axis when given).
            const ON_Plane bp = axisPlane(cp, center);
            ON_3dVector v = p - center;
            v -= (v * bp.zaxis) * bp.zaxis;
            if (v.Length() <= tol) return std::nullopt;
            c = ON_Circle(bp, v.Length());
            if (m_sphere) c = ON_Circle(ON_Plane(center, v, ON_CrossProduct(cp.zaxis, v)), v.Length());  // seam toward the point
        }
        break;
    }
    case Mode::TwoPoint: {
        if (m_points.size() != 1) return std::nullopt;
        const ON_3dPoint& a = m_points[0];
        ON_3dVector d = p - a;
        if (m_vertical) {
            if (d.Length() <= tol) return std::nullopt;
            // Upright: the diameter is the real segment; the circle's plane holds it and the cplane normal.
            ON_3dVector x = d, y = cp.zaxis;
            x.Unitize();
            y -= (y * x) * x;
            if (!y.Unitize()) {  // the diameter is along the normal itself
                y = cp.xaxis - (cp.xaxis * x) * x;
                y.Unitize();
            }
            c = ON_Circle(ON_Plane(a + 0.5 * d, x, y), 0.5 * d.Length());
        } else {
            const ON_Plane bp = axisPlane(cp, a);
            d -= (d * bp.zaxis) * bp.zaxis;  // the direction in the construction plane, at the first point's height
            if (d.Length() <= tol) return std::nullopt;
            c = ON_Circle(axisPlane(cp, a + 0.5 * d), 0.5 * d.Length());
            if (m_sphere) c = ON_Circle(ON_Plane(a + 0.5 * d, d, ON_CrossProduct(cp.zaxis, d)), 0.5 * d.Length());  // seam at the second end
        }
        break;
    }
    case Mode::ThreePoint: {
        if (m_points.size() != 2) return std::nullopt;
        if (!c.Create(m_points[0], m_points[1], p)) return std::nullopt;
        break;
    }
    }
    if (!c.IsValid() || c.Radius() <= tol) return std::nullopt;
    return c;
}

std::optional<ON_Circle> CircleCommand::circleOfSize(const CommandContext& ctx, double radius) const
{
    if (m_points.size() != 1 || radius <= ctx.doc.absoluteTolerance()) return std::nullopt;
    const ON_3dPoint& center = m_points[0];
    if (m_vertical) return ON_Circle(uprightPlane(ctx.cplane, center, ctx.cplane.xaxis), radius);
    return ON_Circle(axisPlane(ctx.cplane, center), radius);
}

ON_Plane CircleCommand::axisPlane(const ON_Plane& cp, const ON_3dPoint& origin) const
{
    if (m_axis == 'X') return ON_Plane(origin, cp.yaxis, cp.zaxis);  // its normal is the cplane's X
    if (m_axis == 'Y') return ON_Plane(origin, cp.zaxis, cp.xaxis);  // its normal is the cplane's Y
    return ON_Plane(origin, cp.xaxis, cp.yaxis);
}

Step CircleCommand::finish(CommandContext& ctx, const ON_Circle& c)
{
    if (m_baseOnly) {
        m_base = c;
        return {Step::State::Done, {}, {}};
    }
    if (m_deformable) {
        // A NURBS curve close to the circle, its points free to be moved (docs/commands/draw_partials_finish.md).
        if (auto d = deformableCircle(c, m_degree, m_count)) {
            ctx.doc.setSelection({ctx.doc.add(*d)});  // batch 27B: left selected, like Box
            return {Step::State::Done, {}, {}};
        }
    }
    ctx.doc.setSelection({ctx.doc.add(ON_ArcCurve(c))});  // batch 27B: left selected, like Box
    return {Step::State::Done, {}, {}};
}

Step CircleCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_sub) return m_sub->input(ctx, in);
    if (m_ask) {  // Deformable's degree or point count
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (in.kind == Input::Kind::Enter) {
            m_ask = 0;
            return cont(prompt());
        }
        const int k = v ? int(std::lround(*v)) : 0;
        if (m_ask == 1 && (!v || k < 1 || k > 11)) return cont(prompt(), tr("The degree is a whole number from 1 to 11."));
        if (m_ask == 2 && (!v || k < std::max(3, m_degree + 1))) {
            return cont(prompt(), tr("At least %1 points.", std::max(3, m_degree + 1)));
        }
        (m_ask == 1 ? m_degree : m_count) = k;
        m_count = std::max(m_count, std::max(3, m_degree + 1));
        m_ask = 0;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text && m_points.empty() && m_mode == Mode::CenterRadius && !m_baseOnly && !m_sphere) {
        if (isOption(in.text, "tangent")) m_sub = makeTangentCircle(TangentWay::CircleTangent, baseSink());
        else if (isOption(in.text, "aroundcurve")) m_sub = makeCircleAroundCurve(baseSink());
        else if (isOption(in.text, "fitpoints")) m_sub = makeCircleFitPoints(baseSink());
        if (m_sub) return m_sub->start(ctx, {});
    }

    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else {
        if (option(in.text)) return cont(prompt());
        if (m_mode == Mode::CenterRadius && m_points.size() == 1) {
            if (auto n = parseNumber(in.text)) {
                const double r = m_diameter ? *n / 2 : *n;
                if (auto c = circleOfSize(ctx, r)) return finish(ctx, *c);
                return cont(prompt(), m_diameter ? tr("Diameter must be greater than zero.") : tr("Radius must be greater than zero."));
            }
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
        ctx.lastPoint = point;
    }

    const size_t needed = m_mode == Mode::ThreePoint ? 2 : 1;  // points before the last one
    if (m_points.size() < needed) {
        if (!m_points.empty() && point->DistanceTo(m_points.back()) <= ctx.doc.absoluteTolerance())
            return cont(prompt(), tr("That point repeats the previous one; pick another."));
        m_points.push_back(*point);
        return cont(prompt());
    }
    if (auto c = circleWith(ctx, *point)) return finish(ctx, *c);
    if (m_mode == Mode::ThreePoint) return cont(prompt(), tr("The three points are on one line; pick another."));
    return cont(prompt(), tr("The circle would have zero size; pick another point."));
}

Preview CircleCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (m_sub) return m_sub->preview(ctx, cursor);
    Preview pv;
    if (m_points.empty() || !cursor.IsValid()) return pv;
    pv.markers = m_points;
    if (m_mode == Mode::ThreePoint && m_points.size() == 1) {
        pv.guides = {{m_points[0], cursor}};
        return pv;
    }
    if (auto c = circleWith(ctx, cursor)) {
        pv.shapes = {circlePoints(*c)};
        if (m_mode == Mode::CenterRadius) pv.guides = {{c->Center(), cursor}};
        else if (m_mode == Mode::TwoPoint) pv.guides = {{m_points[0], cursor}};
        const double size = m_diameter ? 2 * c->Radius() : c->Radius();
        pv.readout = (m_diameter || m_mode == Mode::TwoPoint ? "D " : "R ") +
                     lengthText(ctx.doc, m_mode == Mode::TwoPoint ? 2 * c->Radius() : size);
    }
    return pv;
}

}  // namespace dn
