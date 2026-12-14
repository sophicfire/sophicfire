// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RectangleCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/ArcMath.h"
#include "core/DrawPartials.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/Tr.h"

namespace dn {

namespace {

// The first prompt: "Center of rectangle", "First corner of plane" (the rectangle drawn as another command's base).
std::string startText(bool center, const std::string& what)
{
    if (what == "rectangle") return center ? tr("Center of rectangle") : tr("First corner of rectangle");
    if (what == "base") return center ? tr("Center of base") : tr("First corner of base");
    if (what == "plane") return center ? tr("Center of plane") : tr("First corner of plane");
    if (what == "clipping plane") return center ? tr("Center of clipping plane") : tr("First corner of clipping plane");
    return center ? tr("Center of %1", what) : tr("First corner of %1", what);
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

double shortSide(const RectangleCommand::Corners& c)
{
    return std::min(c[0].DistanceTo(c[1]), c[1].DistanceTo(c[2]));
}

}  // namespace

std::unique_ptr<ON_Curve> RectangleCommand::curveFor(const Corners& c, double r, double tol, double rho)
{
    if (r <= tol) {
        ON_Polyline pl;
        for (const ON_3dPoint& p : c) pl.Append(p);
        pl.Append(c[0]);
        return std::make_unique<ON_PolylineCurve>(pl);
    }
    // Going round the corners: at each, a line up to r before it, then a tangent quarter arc.
    auto pc = std::make_unique<ON_PolyCurve>();
    auto dirTo = [&](int k) {  // unit direction of the edge arriving at corner k
        ON_3dVector d = c[k] - c[(k + 3) % 4];
        d.Unitize();
        return d;
    };
    const ON_3dPoint start = c[0] + r * dirTo(1);
    ON_3dPoint at = start;
    for (int i = 1; i <= 4; ++i) {
        const int k = i % 4;
        const ON_3dVector in = dirTo(k), out = dirTo((k + 1) % 4);
        const ON_3dPoint before = c[k] - r * in;
        const ON_3dPoint after = i == 4 ? start : c[k] + r * out;
        if (at.DistanceTo(before) > tol) pc->Append(new ON_LineCurve(at, before));
        if (rho > 0 && rho < 1) {  // a conic corner: the sharp corner as its middle control point
            auto conic = conicCorner(before, c[k], after, rho);
            if (!conic) return nullptr;
            pc->Append(conic.release());
            at = after;
            continue;
        }
        const auto arc = arcStartDirEnd(before, in, after, tol);
        if (!arc) return nullptr;
        pc->Append(new ON_ArcCurve(*arc));
        at = after;
    }
    return pc;
}

Prompt RectangleCommand::prompt() const
{
    Prompt p;
    const size_t n = m_points.size();
    if (m_corners) {
        p.text = m_askRho ? tr("Rho of the conic corners (between 0 and 1)") : tr("Corner radius");
        if (!m_askRho) {
            p.options = {{"Corner", m_conic ? "Conic" : "Arc"}};
            if (m_conic) p.options.push_back({"Rho", std::to_string(m_rho).substr(0, 6)});
        }
        return p;
    }
    if (n == 0) {
        p.text = startText(m_mode == Mode::Center, m_baseOnly ? m_noun : "rectangle");
        if (m_mode != Mode::Corner) p.options.push_back({"Corner", {}});
        if (m_mode != Mode::Center) p.options.push_back({"Center", {}});
        if (m_mode != Mode::ThreePoint) p.options.push_back({"3Point", {}});
        if (m_mode != Mode::Vertical) p.options.push_back({"Vertical", {}});
    } else if (n == 1) {
        switch (m_mode) {
        case Mode::Corner: p.text = m_length ? tr("Width. Press Enter to use the length") : tr("Other corner or length"); break;
        case Mode::Center: p.text = m_length ? tr("Width. Press Enter to use the length") : tr("Corner or length"); break;
        case Mode::ThreePoint: p.text = tr("End of first edge"); break;
        case Mode::Vertical: p.text = tr("End of base edge"); break;
        }
        if ((m_mode == Mode::Corner || m_mode == Mode::Center) && !m_length) {
            // Ortho (Shift held): a square, from the first corner or the centre.
            p.orthoFrom = m_points[0];
            p.orthoSquare = true;
        }
    } else {
        p.text = m_mode != Mode::Vertical ? tr("Width. Press Enter to use the length of the first edge")
                 : m_baseOnly             ? tr("Height of base. Press Enter to use the length of the first edge")
                                          : tr("Height. Press Enter to use the length of the first edge");
        if (m_mode == Mode::Vertical) {
            // The height runs square to the construction plane, from the end of the base edge (in a
            // view looking down that way, the cursor's distance from that end is the height).
            ON_3dVector e = m_points[1] - m_points[0];
            e -= (e * m_plane.zaxis) * m_plane.zaxis;
            const ON_3dPoint b = m_points[0] + e;
            p.constrainTo = ON_Line(b, b + m_plane.zaxis);
        }
    }
    if (!m_baseOnly) p.options.push_back({"Rounded", m_rounded ? "Yes" : "No"});
    return p;
}

bool RectangleCommand::option(const std::string& typed)
{
    if (m_corners) return false;
    if (!m_baseOnly && isOption(typed, "rounded")) {
        m_rounded = !m_rounded;
        return true;
    }
    if (!m_points.empty()) return false;
    if (isOption(typed, "corner")) m_mode = Mode::Corner;
    else if (isOption(typed, "center")) m_mode = Mode::Center;
    else if (isOption(typed, "3point")) m_mode = Mode::ThreePoint;
    else if (isOption(typed, "vertical")) m_mode = Mode::Vertical;
    else return false;
    return true;
}

Step RectangleCommand::start(CommandContext&, const std::string& args)
{
    const std::string a = lower(args);
    if (a.find("center") != std::string::npos) m_mode = Mode::Center;
    else if (a.find("3 point") != std::string::npos || a.find("3point") != std::string::npos) m_mode = Mode::ThreePoint;
    else if (a.find("vertical") != std::string::npos) m_mode = Mode::Vertical;
    if (a.find("rounded") != std::string::npos) m_rounded = true;
    if (a.find("conic") != std::string::npos) m_rounded = m_conic = true;
    return cont(prompt());
}

ON_Plane RectangleCommand::cornerPlane(const CommandContext& ctx) const
{
    // Corner and Center: the plane of the viewport the other corner is picked in, through the first
    // corner (pick in Top, then in Front: an upright rectangle). The others keep the first point's plane.
    if ((m_mode == Mode::Corner || m_mode == Mode::Center) && !m_points.empty())
        return ON_Plane(m_points[0], ctx.cplane.xaxis, ctx.cplane.yaxis);
    return m_plane;
}

double RectangleCommand::cursorSign(const CommandContext& ctx, int axis) const
{
    if (!m_cursor || m_points.empty()) return 1;
    const ON_Plane pl = cornerPlane(ctx);
    const ON_3dVector v = *m_cursor - m_points[0];
    const double d = axis == 0 ? v * pl.xaxis : axis == 1 ? v * pl.yaxis : v * pl.zaxis;
    return d < 0 ? -1 : 1;
}

std::optional<RectangleCommand::Corners> RectangleCommand::planar(const CommandContext& ctx, const ON_3dPoint& o,
                                                                  double dx, double dy) const
{
    const double tol = ctx.doc.absoluteTolerance();
    if (std::abs(dx) <= tol || std::abs(dy) <= tol) return std::nullopt;
    const ON_Plane pl = cornerPlane(ctx);
    const ON_3dVector X = dx * pl.xaxis, Y = dy * pl.yaxis;
    Corners c = {o, o + X, o + X + Y, o + Y};
    if (dx * dy < 0) std::swap(c[1], c[3]);  // keep counterclockwise seen from the plane's normal
    return c;
}

ON_3dVector RectangleCommand::widthDirection(const CommandContext&) const
{
    if (m_mode == Mode::Vertical) return m_plane.zaxis;
    // 3Point: across the first edge, in the plane that holds the edge and the cplane's in-plane directions.
    ON_3dVector e = m_points[1] - m_points[0];
    ON_3dVector w = ON_CrossProduct(m_plane.zaxis, e);
    if (!w.Unitize()) {  // the edge runs along the normal
        w = ON_CrossProduct(e, m_plane.xaxis);
        w.Unitize();
    }
    return w;
}

std::optional<RectangleCommand::Corners> RectangleCommand::fromEdge(const CommandContext& ctx, const ON_3dVector& side,
                                                                    double offset) const
{
    const double tol = ctx.doc.absoluteTolerance();
    ON_3dPoint a = m_points[0], b = m_points[1];
    if (m_mode == Mode::Vertical) {  // the base edge lies in the construction plane through the first corner
        ON_3dVector e = b - a;
        b = a + (e - (e * m_plane.zaxis) * m_plane.zaxis);
    }
    if (a.DistanceTo(b) <= tol || std::abs(offset) <= tol) return std::nullopt;
    const ON_3dVector o = offset * side;
    Corners c = {a, b, b + o, a + o};
    if (m_mode == Mode::ThreePoint && offset < 0) std::swap(c[1], c[3]);  // counterclockwise
    return c;
}

std::optional<RectangleCommand::Corners> RectangleCommand::cornersWith(const CommandContext& ctx,
                                                                       const ON_3dPoint& p) const
{
    if (m_points.empty()) return std::nullopt;
    const ON_3dPoint& a = m_points[0];
    const ON_Plane pl = cornerPlane(ctx);
    const ON_3dVector v = p - a;
    const double x = v * pl.xaxis, y = v * pl.yaxis;
    switch (m_mode) {
    case Mode::Corner:
        if (m_points.size() != 1) return std::nullopt;
        if (m_length) return planar(ctx, a, (x < 0 ? -1 : 1) * *m_length, y);
        return planar(ctx, a, x, y);
    case Mode::Center: {
        if (m_points.size() != 1) return std::nullopt;
        const double hx = m_length ? *m_length / 2 : std::abs(x), hy = std::abs(y);
        return planar(ctx, a - hx * pl.xaxis - hy * pl.yaxis, 2 * hx, 2 * hy);
    }
    case Mode::ThreePoint: {
        // N-G2: the rectangle lies in the plane of the three points, the width as far as the third point is from the
        // edge's line (an upright plane from a point straight above the edge; it used to be read in the construction
        // plane, and then had no width).
        if (m_points.size() != 2) return std::nullopt;
        const auto w = acrossEdge(p);
        if (!w) return std::nullopt;
        return fromEdge(ctx, *w / w->Length(), w->Length());
    }
    case Mode::Vertical:
        if (m_points.size() != 2) return std::nullopt;
        return fromEdge(ctx, widthDirection(ctx), v * widthDirection(ctx));
    }
    return std::nullopt;
}

std::optional<ON_3dVector> RectangleCommand::acrossEdge(const ON_3dPoint& p) const
{
    if (m_points.size() != 2) return std::nullopt;
    ON_3dVector e = m_points[1] - m_points[0];
    if (!e.Unitize()) return std::nullopt;
    ON_3dVector w = p - m_points[0];
    w -= (w * e) * e;
    const double len = w.Length();
    if (!(len > 1e-12 * (1 + m_points[0].DistanceTo(m_points[1])))) return std::nullopt;
    return w;
}

std::optional<RectangleCommand::Corners> RectangleCommand::cornersWithNumber(const CommandContext& ctx,
                                                                             double value) const
{
    const double s = std::abs(value);
    switch (m_mode) {
    case Mode::Corner:
        return planar(ctx, m_points[0], cursorSign(ctx, 0) * *m_length, cursorSign(ctx, 1) * s);
    case Mode::Center: {
        const double hx = *m_length / 2, hy = s / 2;
        const ON_Plane pl = cornerPlane(ctx);
        return planar(ctx, m_points[0] - hx * pl.xaxis - hy * pl.yaxis, 2 * hx, 2 * hy);
    }
    case Mode::ThreePoint:
        // A typed width: toward where the cursor is (in any plane through the edge); with no cursor (typed through MCP),
        // in the construction plane's direction across the edge.
        if (m_cursor)
            if (const auto w = acrossEdge(*m_cursor)) return fromEdge(ctx, *w / w->Length(), s);
        [[fallthrough]];
    case Mode::Vertical: {
        const ON_3dVector w = widthDirection(ctx);
        const double side = (m_cursor && (*m_cursor - m_points[0]) * w < 0) ? -1 : 1;
        return fromEdge(ctx, w, side * s);
    }
    }
    return std::nullopt;
}

Step RectangleCommand::defined(CommandContext& ctx, const Corners& c)
{
    if (m_baseOnly) {
        m_base = c;
        return {Step::State::Done, {}, {}};
    }
    if (!m_rounded) return finish(ctx, c, 0);
    m_corners = c;
    return cont(prompt());
}

Step RectangleCommand::finish(CommandContext& ctx, const Corners& c, double radius)
{
    auto curve = curveFor(c, radius, ctx.doc.absoluteTolerance(), m_conic ? m_rho : 0);
    if (!curve) return cont(prompt(), tr("That radius does not fit; type another."));
    ctx.doc.setSelection({ctx.doc.add(*curve)});  // batch 27B: left selected, like Box
    return {Step::State::Done, {}, {}};
}

Step RectangleCommand::input(CommandContext& ctx, const Input& in)
{
    const double tol = ctx.doc.absoluteTolerance();
    const size_t n = m_points.size();
    // Enter for the width: the same as the length, a square.
    if (in.kind == Input::Kind::Enter && !m_corners) {
        std::optional<double> side;
        if ((m_mode == Mode::Corner || m_mode == Mode::Center) && n == 1 && m_length) side = m_length;
        if ((m_mode == Mode::ThreePoint || m_mode == Mode::Vertical) && n == 2) {
            ON_3dVector e = m_points[1] - m_points[0];
            if (m_mode == Mode::Vertical) e -= (e * m_plane.zaxis) * m_plane.zaxis;
            side = e.Length();
        }
        if (side && *side > tol)
            if (auto c = cornersWithNumber(ctx, *side)) return defined(ctx, *c);
    }
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};

    // The corner radius: a number, or a point whose distance to the nearest corner is the radius.
    if (m_corners) {
        if (m_askRho) {  // docs/commands/draw_partials_finish.md
            const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
            if (!v || *v <= 0 || *v >= 1) return cont(prompt(), tr("Rho is a number between 0 and 1 (0.5: a parabola)."));
            m_rho = *v;
            m_askRho = false;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text && isOption(in.text, "corner")) {
            m_conic = !m_conic;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text && m_conic && isOption(in.text, "rho")) {
            m_askRho = true;
            return cont(prompt());
        }
        double r = 0;
        if (in.kind == Input::Kind::Point) {
            r = ON_DBL_MAX;
            for (const ON_3dPoint& c : *m_corners) r = std::min(r, c.DistanceTo(in.point));
        } else if (auto num = parseNumber(in.text)) {
            r = *num;
        } else if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
            r = ON_DBL_MAX;
            for (const ON_3dPoint& c : *m_corners) r = std::min(r, c.DistanceTo(*p));
        } else {
            return cont(prompt(), tr("Type the corner radius."));
        }
        if (r <= tol) return cont(prompt(), tr("The radius must be greater than zero."));
        const double half = shortSide(*m_corners) / 2;
        if (r > half + tol)
            return cont(prompt(), tr("The radius can be at most half the short side (%1).", lengthText(ctx.doc, half)));
        return finish(ctx, *m_corners, std::min(r, half));
    }

    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else {
        if (option(in.text)) return cont(prompt());
        if (auto num = parseNumber(in.text); num && n >= 1) {
            if (std::abs(*num) <= tol) return cont(prompt(), tr("The size must be greater than zero."));
            if ((m_mode == Mode::Corner || m_mode == Mode::Center) && n == 1) {
                if (!m_length) {
                    m_length = std::abs(*num);
                    return cont(prompt());
                }
                if (auto c = cornersWithNumber(ctx, *num)) return defined(ctx, *c);
            }
            if ((m_mode == Mode::ThreePoint || m_mode == Mode::Vertical) && n == 2)
                if (auto c = cornersWithNumber(ctx, *num)) return defined(ctx, *c);
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
        ctx.lastPoint = point;
    }

    if (n == 0) {
        m_plane = ctx.cplane;
        m_plane.SetOrigin(*point);
        m_points.push_back(*point);
        m_cursor.reset();
        return cont(prompt());
    }
    if (n == 1 && (m_mode == Mode::ThreePoint || m_mode == Mode::Vertical)) {
        ON_3dVector e = *point - m_points[0];
        if (m_mode == Mode::Vertical) e -= (e * m_plane.zaxis) * m_plane.zaxis;
        if (e.Length() <= tol) return cont(prompt(), tr("The edge needs two different points."));
        m_points.push_back(*point);
        return cont(prompt());
    }
    if (auto c = cornersWith(ctx, *point)) return defined(ctx, *c);
    return cont(prompt(), tr("The rectangle would have no width or length; pick another point."));
}

Preview RectangleCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_points.empty() || !cursor.IsValid()) return pv;
    m_cursor = cursor;
    pv.markers = m_points;
    const double tol = ctx.doc.absoluteTolerance();
    if (m_corners) {
        double r = ON_DBL_MAX;
        for (const ON_3dPoint& c : *m_corners) r = std::min(r, c.DistanceTo(cursor));
        r = std::min(r, shortSide(*m_corners) / 2);
        if (auto c = curveFor(*m_corners, r, tol, m_conic ? m_rho : 0)) pv.shapes = {displayPoints(*c)};
        pv.readout = "R " + lengthText(ctx.doc, r);
        return pv;
    }
    if (m_points.size() == 1 && (m_mode == Mode::ThreePoint || m_mode == Mode::Vertical)) {
        pv.guides = {{m_points[0], cursor}};
        return pv;
    }
    if (auto c = cornersWith(ctx, cursor)) {
        pv.shapes = {{(*c)[0], (*c)[1], (*c)[2], (*c)[3], (*c)[0]}};
        // "18.00 × 10.00 mm": the unit once, at the end.
        std::string a = lengthText(ctx.doc, (*c)[0].DistanceTo((*c)[1]));
        if (const auto sp = a.rfind(' '); sp != std::string::npos) a.resize(sp);
        pv.readout = a + " × " + lengthText(ctx.doc, (*c)[1].DistanceTo((*c)[2]));
    }
    return pv;
}

}  // namespace dn
