// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PolygonCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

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
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

int s_sides = 5;  // kept while the program runs

}  // namespace

std::vector<ON_3dPoint> PolygonCommand::corners(const ON_Plane& pl, const ON_3dPoint& c, int n, double R, double a0)
{
    std::vector<ON_3dPoint> out;
    for (int k = 0; k < n; ++k) {
        const double a = a0 + 2 * ON_PI * k / n;
        out.push_back(c + R * std::cos(a) * pl.xaxis + R * std::sin(a) * pl.yaxis);
    }
    return out;
}

int PolygonCommand::sides() const { return m_fixedSides ? *m_fixedSides : s_sides; }

Prompt PolygonCommand::prompt() const
{
    Prompt p;
    if (m_askSides) {
        p.text = "Number of sides <" + std::to_string(sides()) + ">";
        return p;
    }
    const size_t n = m_points.size();
    switch (m_mode) {
    case Mode::Center:
        p.text = n == 0 ? (m_baseOnly ? "Center of base" : "Center of polygon")
                        : m_size ? "Direction" : (m_circumscribed ? "Midpoint of an edge, or radius" : "Corner of polygon, or radius");
        break;
    case Mode::Edge: p.text = n == 0 ? "Start of edge" : m_size ? "Direction of edge" : "End of edge, or length"; break;
    case Mode::Star: p.text = n == 0 ? "Center of star" : n == 1 ? (m_size ? "Direction" : "Outer corner, or radius") : "Inner corner, or radius"; break;
    }
    if (!m_fixedSides) p.options.push_back({"NumSides", std::to_string(sides())});
    if (n == 0) {
        if (m_mode == Mode::Center && !m_fixedSides) p.options.push_back({"Circumscribed", m_circumscribed ? "Yes" : "No"});
        if (m_mode != Mode::Edge) p.options.push_back({"Edge", {}});
        if (m_mode != Mode::Star && !m_fixedSides && !m_baseOnly) p.options.push_back({"Star", {}});
        if (m_mode == Mode::Center && m_baseOnly) p.options.push_back({"Vertical", m_vertical ? "Yes" : "No"});
        if (m_mode != Mode::Center) p.options.push_back({"Center", {}});
    }
    return p;
}

bool PolygonCommand::option(const std::string& typed)
{
    if (!m_fixedSides && isOption(typed, "numsides")) {
        m_askSides = true;
        return true;
    }
    if (!m_points.empty()) return false;
    if (m_mode == Mode::Center && !m_fixedSides && isOption(typed, "circumscribed")) m_circumscribed = !m_circumscribed;
    else if (m_mode == Mode::Center && m_baseOnly && isOption(typed, "vertical")) m_vertical = !m_vertical;
    else if (isOption(typed, "edge")) m_mode = Mode::Edge;
    else if (!m_fixedSides && !m_baseOnly && isOption(typed, "star")) m_mode = Mode::Star;
    else if (isOption(typed, "center")) m_mode = Mode::Center;
    else return false;
    return true;
}

Step PolygonCommand::start(CommandContext&, const std::string& args)
{
    // The flyout's buttons and the menu start Polygon a given way.
    const std::string a = lower(args);
    if (a.find("square") != std::string::npos) m_fixedSides = 4;
    if (a.find("star") != std::string::npos) m_mode = Mode::Star;
    else if (a.find("edge") != std::string::npos && (a.find("center") == std::string::npos)) m_mode = Mode::Edge;  // "Edge", "By Edge", "Square from edge"
    if (a.find("circumscribed") != std::string::npos || a.find("center and edge") != std::string::npos) m_circumscribed = true;
    return cont(prompt());
}

std::vector<ON_3dPoint> PolygonCommand::shapeWith(const CommandContext& ctx, const ON_3dPoint& p) const
{
    const double tol = ctx.doc.absoluteTolerance();
    if (m_points.empty() || !p.IsValid()) return {};
    ON_Plane pl = m_plane;
    const ON_3dPoint& c = m_points[0];
    if (m_vertical) {
        // Upright: the plane through the first point holding the construction plane's normal and the cursor.
        ON_3dVector x = p - c;
        x -= (x * m_plane.zaxis) * m_plane.zaxis;
        if (!x.Unitize()) x = m_plane.xaxis;
        pl = ON_Plane(c, x, m_plane.zaxis);
    }
    ON_3dVector v = p - c;
    v -= (v * pl.zaxis) * pl.zaxis;  // in the construction plane through the first point
    const double len = v.Length(), ang = std::atan2(v * pl.yaxis, v * pl.xaxis);
    const int n = sides();
    switch (m_mode) {
    case Mode::Center: {
        double R = m_size ? *m_size : len;
        if (R <= tol || (!m_size && len <= tol)) return {};
        if (m_circumscribed) return corners(pl, c, n, R / std::cos(ON_PI / n), ang - ON_PI / n);  // R is the edge midpoint's distance
        return corners(pl, c, n, R, ang);
    }
    case Mode::Edge: {
        if (len <= tol) return {};
        const double L = m_size ? *m_size : len;
        const ON_3dVector d = v / len;
        const ON_3dPoint a = c, b = c + L * d;
        // Counterclockwise from a to b: the polygon lies to the left of the edge.
        const ON_3dVector left = ON_CrossProduct(pl.zaxis, d);
        const ON_3dPoint center = 0.5 * (a + b) + (L / (2 * std::tan(ON_PI / n))) * left;
        const ON_3dVector ca = a - center;
        return corners(pl, center, n, ca.Length(), std::atan2(ca * pl.yaxis, ca * pl.xaxis));
    }
    case Mode::Star: {
        if (m_points.size() == 1) {  // the outer corner: show the polygon of outer corners
            const double R = m_size ? *m_size : len;
            if (R <= tol) return {};
            return corners(pl, c, n, R, ang);
        }
        ON_3dVector o = m_points[1] - c;
        o -= (o * pl.zaxis) * pl.zaxis;
        const double R = o.Length(), a0 = std::atan2(o * pl.yaxis, o * pl.xaxis);
        const double r = len;
        if (r <= tol) return {};
        std::vector<ON_3dPoint> out;
        const auto outer = corners(pl, c, n, R, a0), inner = corners(pl, c, n, r, a0 + ON_PI / n);
        for (int k = 0; k < n; ++k) {
            out.push_back(outer[size_t(k)]);
            out.push_back(inner[size_t(k)]);
        }
        return out;
    }
    }
    return {};
}

Step PolygonCommand::finish(CommandContext& ctx, const std::vector<ON_3dPoint>& pts)
{
    if (m_baseOnly) {
        m_base = pts;
        return {Step::State::Done, {}, {}};
    }
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    pl.Append(pts.front());
    ctx.doc.setSelection({ctx.doc.add(ON_PolylineCurve(pl))});  // batch 27B: left selected, like Box
    return {Step::State::Done, {}, {}};
}

Step PolygonCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
        if (m_askSides && in.kind == Input::Kind::Enter) {
            m_askSides = false;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    const double tol = ctx.doc.absoluteTolerance();
    if (m_askSides) {
        const auto n = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!n || *n < 3 || *n > 1000 || std::abs(*n - std::round(*n)) > 1e-9) return cont(prompt(), "Type a whole number from 3 to 1000.");
        s_sides = int(std::lround(*n));
        m_askSides = false;
        return cont(prompt());
    }
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) {
        point = in.point;
    } else {
        if (option(in.text)) return cont(prompt());
        if (auto num = parseNumber(in.text); num && !m_points.empty() && !(m_mode == Mode::Star && m_points.size() == 2)) {
            if (std::abs(*num) <= tol) return cont(prompt(), "The size must be greater than zero.");
            m_size = std::abs(*num);  // the next point gives the direction
            return cont(prompt());
        }
        if (auto num = parseNumber(in.text); num && m_mode == Mode::Star && m_points.size() == 2) {
            if (std::abs(*num) <= tol) return cont(prompt(), "The size must be greater than zero.");
            const ON_3dVector o = m_points[1] - m_points[0];
            const ON_3dVector dir = ON_CrossProduct(m_plane.zaxis, o);  // any direction: only the distance counts
            return finish(ctx, shapeWith(ctx, m_points[0] + std::abs(*num) * (dir / dir.Length())));
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = point;
    }
    if (m_points.empty()) {
        m_plane = ctx.cplane;
        m_plane.SetOrigin(*point);
        m_points.push_back(*point);
        return cont(prompt());
    }
    auto shape = shapeWith(ctx, *point);
    if (shape.empty()) return cont(prompt(), "The polygon would have no size; pick another point.");
    if (m_mode == Mode::Star && m_points.size() == 1) {  // outer corner given: now the inner one
        ON_3dPoint outer = *point;
        if (m_size) outer = shape.front();
        m_points.push_back(outer);
        m_size.reset();
        return cont(prompt());
    }
    return finish(ctx, shape);
}

Preview PolygonCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_points.empty() || !cursor.IsValid() || m_askSides) return pv;
    m_cursor = cursor;
    pv.markers = m_points;
    const auto shape = shapeWith(ctx, cursor);
    if (shape.size() >= 3) {
        PreviewPolyline line = shape;
        line.push_back(shape.front());
        pv.shapes.push_back(line);
    }
    if (m_mode != Mode::Edge) pv.guides.push_back({m_points[0], cursor});
    if (m_mode == Mode::Star && m_points.size() == 2) pv.guides.push_back({m_points[0], m_points[1]});
    return pv;
}

}  // namespace dn
