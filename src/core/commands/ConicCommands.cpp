// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ConicCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/CurveMath.h"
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
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }
const char* yesNo(bool b) { return b ? "Yes" : "No"; }

// Remembered between runs; saved only when a run finishes.
bool s_parabolaFromVertex = false, s_markFocus = false, s_oneSide = false;
bool s_bothSides = false;
double s_rho = 0.5;

std::shared_ptr<const ON_Curve> shared(std::unique_ptr<ON_NurbsCurve> c) { return std::shared_ptr<const ON_Curve>(c.release()); }

// A point typed or picked; nothing (and `why` set) for anything else.
std::optional<ON_3dPoint> pointOf(CommandContext& ctx, const Input& in, std::string& why)
{
    if (in.kind == Input::Kind::Point) {
        ctx.lastPoint = in.point;
        return in.point;
    }
    if (in.kind != Input::Kind::Text) return std::nullopt;
    auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) {
        why = "Unknown input: \"" + in.text + "\"";
        return std::nullopt;
    }
    ctx.lastPoint = p;
    return p;
}

ON_3dVector across(ON_3dVector v, const ON_3dVector& n) { return v - (v * n) * n; }

}  // namespace

// ---- Parabola

ParabolaCommand::ParabolaCommand() : m_fromVertex(s_parabolaFromVertex), m_markFocus(s_markFocus), m_oneSide(s_oneSide) {}

Prompt ParabolaCommand::prompt() const
{
    Prompt p;
    const size_t n = m_points.size();
    if (n == 0) p.text = m_fromVertex ? "Vertex of parabola" : "Focus of parabola";
    else if (n == 1) p.text = "Direction the parabola opens";
    else p.text = "End of parabola";
    if (n == 0) p.options.push_back({m_fromVertex ? "Focus" : "Vertex", {}});
    p.options.push_back({"MarkFocus", yesNo(m_markFocus)});
    p.options.push_back({"OneSide", yesNo(m_oneSide)});
    return p;
}

bool ParabolaCommand::option(const std::string& typed)
{
    if (m_points.empty() && !m_fromVertex && isOption(typed, "vertex")) m_fromVertex = true;
    else if (m_points.empty() && m_fromVertex && isOption(typed, "focus")) m_fromVertex = false;
    else if (isOption(typed, "markfocus")) m_markFocus = !m_markFocus;
    else if (isOption(typed, "oneside")) m_oneSide = !m_oneSide;
    else return false;
    return true;
}

Step ParabolaCommand::start(CommandContext&, const std::string& args)
{
    const std::string a = lower(args);
    if (a.find("vertex") != std::string::npos) m_fromVertex = true;
    else if (a.find("focus") != std::string::npos) m_fromVertex = false;  // the toolbar's "from the focus" button
    return cont(prompt());
}

std::optional<ParabolaShape> ParabolaCommand::shapeWith(const CommandContext& ctx, const ON_3dPoint& end, double& reach) const
{
    if (m_points.size() != 2) return std::nullopt;
    const double tol = ctx.doc.absoluteTolerance();
    const ON_3dVector opens = m_points[1] - m_points[0];
    return m_fromVertex ? parabolaFromVertex(m_points[0], opens, end, reach, tol)
                        : parabolaFromFocus(m_points[0], opens, end, reach, tol);
}

std::unique_ptr<ON_NurbsCurve> ParabolaCommand::curveOf(const ParabolaShape& p, double reach) const
{
    return parabolaCurve(p, m_oneSide ? 0.0 : -reach, reach);
}

Step ParabolaCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
    if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt());
    std::string why;
    const auto p = pointOf(ctx, in, why);
    if (!p) return cont(prompt(), why);
    const double tol = ctx.doc.absoluteTolerance();
    if (m_points.size() < 2) {
        if (!m_points.empty() && p->DistanceTo(m_points[0]) <= tol)
            return cont(prompt(), "That point repeats the previous one; pick another.");
        m_points.push_back(*p);
        return cont(prompt());
    }
    double reach = 0;
    const auto shape = shapeWith(ctx, *p, reach);
    if (!shape) {
        return cont(prompt(), m_fromVertex ? "The end must lie off the axis, on the side the parabola opens to."
                                           : "The end must lie off the parabola's axis.");
    }
    const auto c = curveOf(*shape, reach);
    if (!c) return cont(prompt(), "Could not make that parabola.");
    ctx.doc.add(*c);
    if (m_markFocus) ctx.doc.add(ON_Point(shape->focus()));
    s_parabolaFromVertex = m_fromVertex, s_markFocus = m_markFocus, s_oneSide = m_oneSide;
    char buf[120];
    std::snprintf(buf, sizeof buf, "Parabola: focal length %s.", lengthText(ctx.doc, shape->focal, 4).c_str());
    return done(buf);
}

Preview ParabolaCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    pv.markers = m_points;
    if (m_points.empty() || !cursor.IsValid()) return pv;
    if (m_points.size() == 1) {
        pv.guides.push_back({m_points[0], cursor});
        return pv;
    }
    pv.guides.push_back({m_points[0], m_points[1]});
    double reach = 0;
    const auto shape = shapeWith(ctx, cursor, reach);
    if (!shape) return pv;
    if (auto c = curveOf(*shape, reach)) pv.curves.push_back(shared(std::move(c)));
    // The axis from the vertex, and the focus.
    pv.guides.push_back({shape->vertex, shape->vertex + std::max(2 * shape->focal, reach * reach / (4 * shape->focal)) * shape->axis});
    pv.dots.push_back(shape->focus());
    pv.readout = "f " + lengthText(ctx.doc, shape->focal);
    return pv;
}

// ---- Parabola3Pt

Prompt Parabola3PtCommand::prompt() const
{
    Prompt p;
    const size_t n = m_points.size();
    p.text = n == 0 ? "Start of parabola" : n == 1 ? "Point on parabola" : "End of parabola";
    return p;
}

Step Parabola3PtCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step Parabola3PtCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
    std::string why;
    const auto p = pointOf(ctx, in, why);
    if (!p) return cont(prompt(), why);
    const double tol = ctx.doc.absoluteTolerance();
    for (const auto& q : m_points)
        if (p->DistanceTo(q) <= tol) return cont(prompt(), "That point repeats one already given; pick another.");
    if (m_points.size() < 2) {
        m_points.push_back(*p);
        return cont(prompt());
    }
    double x0 = 0, x1 = 0;
    const auto shape = parabolaThrough(m_points[0], m_points[1], *p, x0, x1, tol);
    if (!shape) return cont(prompt(), "The point on the parabola must lie off the line from start to end, and between them along it.");
    const auto c = parabolaCurve(*shape, x0, x1);
    if (!c) return cont(prompt(), "Could not make that parabola.");
    ctx.doc.add(*c);
    return done();
}

Preview Parabola3PtCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    pv.markers = m_points;
    if (m_points.empty() || !cursor.IsValid()) return pv;
    if (m_points.size() == 1) {
        pv.guides.push_back({m_points[0], cursor});
        return pv;
    }
    pv.guides.push_back({m_points[0], cursor});
    double x0 = 0, x1 = 0;
    if (const auto shape = parabolaThrough(m_points[0], m_points[1], cursor, x0, x1, ctx.doc.absoluteTolerance())) {
        if (auto c = parabolaCurve(*shape, x0, x1)) pv.curves.push_back(shared(std::move(c)));
        pv.dots.push_back(shape->vertex);
    }
    return pv;
}

// ---- Hyperbola

HyperbolaCommand::HyperbolaCommand() : m_bothSides(s_bothSides) {}

Prompt HyperbolaCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Center: p.text = "Center of hyperbola"; break;
    case Stage::Focus: p.text = "Focus"; p.orthoFrom = m_center; break;
    case Stage::Vertex: p.text = "Vertex (on the axis, between the center and the focus), or a"; break;
    case Stage::A: p.text = "a: from the center to the vertex"; break;
    case Stage::B: p.text = "b"; break;
    case Stage::Direction: p.text = "Direction of the axis"; p.orthoFrom = m_center; break;
    case Stage::Length: p.text = "End of hyperbola, or its half length"; break;
    case Stage::Focus1: p.text = "First focus"; break;
    case Stage::Focus2: p.text = "Second focus"; p.orthoFrom = m_focus; break;
    case Stage::Apex: p.text = "Vertex of hyperbola"; break;
    case Stage::ApexFocus: p.text = "Focus (beyond the vertex, on the axis)"; p.orthoFrom = m_apex; break;
    case Stage::ApexCenter: p.text = "Center (behind the vertex, on the axis), or a"; break;
    }
    if (m_stage == firstStage()) {
        if (m_way == Way::Center) p.options.push_back({"FromCoefficients", yesNo(m_coefficients)});
        p.options.push_back({"FromFoci", yesNo(m_way == Way::Foci)});
        p.options.push_back({"FromVertex", yesNo(m_way == Way::Vertex)});
    }
    p.options.push_back({"BothSides", yesNo(m_bothSides)});
    return p;
}

bool HyperbolaCommand::option(const std::string& typed)
{
    if (m_stage == Stage::Center && m_way == Way::Center && isOption(typed, "fromcoefficients")) m_coefficients = !m_coefficients;
    else if (m_stage == firstStage() && isOption(typed, "fromfoci")) {
        m_way = m_way == Way::Foci ? Way::Center : Way::Foci;
        m_coefficients = false;
        m_stage = firstStage();
    } else if (m_stage == firstStage() && isOption(typed, "fromvertex")) {
        m_way = m_way == Way::Vertex ? Way::Center : Way::Vertex;
        m_coefficients = false;
        m_stage = firstStage();
    } else if (isOption(typed, "bothsides")) m_bothSides = !m_bothSides;
    else return false;
    return true;
}

Step HyperbolaCommand::start(CommandContext&, const std::string& args)
{
    // The menu's options: "Center, Focus", "Center, Coefficient", "From Foci", "Vertex, Focus".
    const std::string a = lower(args);
    if (a.find("coefficient") != std::string::npos) m_coefficients = true;
    else if (a.find("foci") != std::string::npos) m_way = Way::Foci;
    else if (a.find("vertex") != std::string::npos) m_way = Way::Vertex;
    m_stage = firstStage();
    return cont(prompt());
}

ON_Plane HyperbolaCommand::planeAlong(const CommandContext& ctx, ON_3dVector dir) const
{
    ON_3dVector x = across(dir, ctx.cplane.zaxis);
    if (!x.Unitize()) {
        x = dir;
        x.Unitize();
    }
    ON_3dVector y = ON_CrossProduct(ctx.cplane.zaxis, x);
    if (!y.Unitize()) y = ctx.cplane.yaxis;
    return ON_Plane(m_center, x, y);
}

std::optional<HyperbolaShape> HyperbolaCommand::shape(const CommandContext& ctx, const ON_3dPoint* vertex,
                                                      const ON_3dPoint* direction) const
{
    const double tol = ctx.doc.absoluteTolerance();
    if (m_coefficients) {
        if (!direction) return m_shape;
        const ON_3dVector d = *direction - m_center;
        if (across(d, ctx.cplane.zaxis).Length() <= tol) return std::nullopt;
        return HyperbolaShape{planeAlong(ctx, d), m_a, m_b};
    }
    const ON_Plane pl = planeAlong(ctx, m_focus - m_center);
    const double c = (m_focus - m_center) * pl.xaxis;
    double a = m_a;
    if (vertex) a = std::abs((*vertex - m_center) * pl.xaxis);
    if (!(a > tol && a < c - tol)) return std::nullopt;
    return HyperbolaShape{pl, a, std::sqrt(c * c - a * a)};
}

double HyperbolaCommand::halfLength(const HyperbolaShape& h, const ON_3dPoint& p) const
{
    return std::abs((p - h.plane.origin) * h.plane.yaxis);
}

Step HyperbolaCommand::finish(CommandContext& ctx, const HyperbolaShape& h, double half)
{
    if (!(half > ctx.doc.absoluteTolerance())) return cont(prompt(), "The hyperbola needs some length.");
    const auto one = hyperbolaBranch(h, half, false);
    if (!one) return cont(prompt(), "Could not make that hyperbola.");
    ctx.doc.add(*one);
    if (m_bothSides)
        if (const auto two = hyperbolaBranch(h, half, true)) ctx.doc.add(*two);
    s_bothSides = m_bothSides;
    char buf[160];
    std::snprintf(buf, sizeof buf, "Hyperbola: a %s, b %s.", lengthText(ctx.doc, h.a, 4).c_str(), lengthText(ctx.doc, h.b, 4).c_str());
    return done(buf);
}

Step HyperbolaCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
    if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt());
    const double tol = ctx.doc.absoluteTolerance();
    // Numbers where the step takes one.
    if (in.kind == Input::Kind::Text) {
        if (const auto v = parseNumber(in.text)) {
            switch (m_stage) {
            case Stage::Vertex: {
                const double c = (m_focus - m_center).Length();
                if (!(*v > tol && *v < c - tol)) return cont(prompt(), "a must be more than zero and less than the distance to the focus.");
                m_a = *v;
                m_shape = shape(ctx);
                m_stage = Stage::Length;
                return cont(prompt());
            }
            case Stage::A:
            case Stage::B:
                if (!(*v > tol)) return cont(prompt(), "Type a length more than zero.");
                (m_stage == Stage::A ? m_a : m_b) = *v;
                m_stage = m_stage == Stage::A ? Stage::B : Stage::Direction;
                return cont(prompt());
            case Stage::Length:
                return finish(ctx, *m_shape, *v);
            case Stage::ApexCenter:
                if (!(*v > tol)) return cont(prompt(), "a must be more than zero.");
                return apexCenter(ctx, *v);
            default: break;
            }
        }
    }
    if (m_stage == Stage::A || m_stage == Stage::B) return cont(prompt(), "Type a length.");
    std::string why;
    const auto p = pointOf(ctx, in, why);
    if (!p) return cont(prompt(), why);
    switch (m_stage) {
    case Stage::Center:
        m_center = *p;
        m_stage = m_coefficients ? Stage::A : Stage::Focus;
        return cont(prompt());
    case Stage::Focus:
        if (across(*p - m_center, ctx.cplane.zaxis).Length() <= tol)
            return cont(prompt(), "The focus must be away from the center, in the construction plane.");
        m_focus = *p;
        m_stage = Stage::Vertex;
        return cont(prompt());
    case Stage::Vertex: {
        auto h = shape(ctx, &*p);
        if (!h) return cont(prompt(), "The vertex must lie between the center and the focus.");
        m_a = h->a;
        m_shape = h;
        m_stage = Stage::Length;
        return cont(prompt());
    }
    case Stage::Direction: {
        auto h = shape(ctx, nullptr, &*p);
        if (!h) return cont(prompt(), "Pick a direction away from the center.");
        m_shape = h;
        m_stage = Stage::Length;
        return cont(prompt());
    }
    case Stage::Length: return finish(ctx, *m_shape, halfLength(*m_shape, *p));
    case Stage::Focus1:
        m_focus = *p;  // kept as the first focus until the second is given
        m_stage = Stage::Focus2;
        return cont(prompt());
    case Stage::Focus2: {
        if (across(*p - m_focus, ctx.cplane.zaxis).Length() <= 2 * tol)
            return cont(prompt(), "The foci must be apart, in the construction plane.");
        m_center = 0.5 * (m_focus + *p);
        m_focus = *p;
        m_stage = Stage::Vertex;
        return cont(prompt());
    }
    case Stage::Apex:
        m_apex = *p;
        m_stage = Stage::ApexFocus;
        return cont(prompt());
    case Stage::ApexFocus:
        if (across(*p - m_apex, ctx.cplane.zaxis).Length() <= tol)
            return cont(prompt(), "The focus must be away from the vertex, in the construction plane.");
        m_focus = *p;
        m_stage = Stage::ApexCenter;
        return cont(prompt());
    case Stage::ApexCenter: {
        ON_3dVector dir = across(m_focus - m_apex, ctx.cplane.zaxis);
        dir.Unitize();
        return apexCenter(ctx, (m_apex - *p) * dir);
    }
    default: return cont(prompt());
    }
}

// Vertex, Focus: the centre `a` behind the vertex, on the axis from the focus through the vertex.
Step HyperbolaCommand::apexCenter(CommandContext& ctx, double a)
{
    if (!(a > ctx.doc.absoluteTolerance())) return cont(prompt(), "The center must lie behind the vertex, away from the focus.");
    ON_3dVector dir = across(m_focus - m_apex, ctx.cplane.zaxis);
    dir.Unitize();
    m_center = m_apex - a * dir;
    m_a = a;
    m_shape = shape(ctx);
    if (!m_shape) return cont(prompt(), "Could not make that hyperbola.");
    m_stage = Stage::Length;
    return cont(prompt());
}

Preview HyperbolaCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::Center || m_stage == Stage::Focus1 || m_stage == Stage::Apex || !cursor.IsValid()) return pv;
    if (m_stage == Stage::Focus2 || m_stage == Stage::ApexFocus || m_stage == Stage::ApexCenter) {
        const ON_3dPoint from = m_stage == Stage::Focus2 ? m_focus : m_apex;
        pv.markers.push_back(from);
        if (m_stage == Stage::ApexCenter) pv.markers.push_back(m_focus);
        pv.guides.push_back({from, cursor});
        return pv;
    }
    pv.markers.push_back(m_center);
    if (!m_coefficients && m_stage != Stage::Focus) pv.markers.push_back(m_focus);
    std::optional<HyperbolaShape> h;
    double half = 0;
    switch (m_stage) {
    case Stage::Focus:
    case Stage::Direction: pv.guides.push_back({m_center, cursor}); break;
    case Stage::Vertex:
        pv.guides.push_back({m_center, m_focus});
        h = shape(ctx, &cursor);
        if (h) half = 2 * h->b;
        break;
    case Stage::Length:
        h = m_shape;
        if (h) half = halfLength(*h, cursor);
        break;
    default: break;
    }
    if (!h || !(half > 0)) return pv;
    for (int side = 0; side < (m_bothSides ? 2 : 1); ++side)
        if (auto c = hyperbolaBranch(*h, half, side == 1)) pv.curves.push_back(shared(std::move(c)));
    // The asymptotes and the foci.
    const ON_Plane& pl = h->plane;
    const double r = std::max(half, h->b) * std::sqrt(1 + (h->a * h->a) / (h->b * h->b));
    for (double s : {-1.0, 1.0}) {
        ON_3dVector d = h->a * pl.xaxis + s * h->b * pl.yaxis;
        d.Unitize();
        pv.guides.push_back({pl.origin - r * d, pl.origin + r * d});
    }
    pv.dots.push_back(pl.origin + h->c() * pl.xaxis);
    if (m_bothSides) pv.dots.push_back(pl.origin - h->c() * pl.xaxis);
    pv.readout = "a " + lengthText(ctx.doc, h->a) + "  b " + lengthText(ctx.doc, h->b);
    return pv;
}

// ---- Conic

ConicCommand::ConicCommand() : m_rho(s_rho) {}

Prompt ConicCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Start:
        p.text = "Start of conic";
        p.options = {{"Perpendicular", {}}, {"Tangent", {}}};
        return p;
    case Stage::StartCurve:
        p.text = m_way == Way::Tangent ? "Start of conic on a curve (tangent to it there)"
                                       : "Start of conic on a curve (square to it there)";
        p.pickCurve = true;
        return p;
    case Stage::End:
        p.text = "End of conic";
        if (m_way != Way::Point) p.options = {{"Tangent", {}}};
        return p;
    case Stage::EndCurve:
        p.text = "End of conic on a curve (tangent to it there)";
        p.pickCurve = true;
        return p;
    case Stage::Apex:
        p.text = "Where the end tangents meet";
        if (m_way != Way::Point) {
            p.text += " (on the start's direction)";
            p.constrainTo = ON_Line(m_start, m_start + m_dir);
        }
        return p;
    case Stage::Rho: {
        char buf[120];
        std::snprintf(buf, sizeof buf, "Rho (between 0 and 1), or a point the conic passes through <%.4g>", m_rho);
        p.text = buf;
        return p;
    }
    }
    return p;
}

Step ConicCommand::start(CommandContext& ctx, const std::string& args)
{
    // The buttons' arguments: "Perpendicular", "Tangent at start", "Tangent at start and end".
    const std::string a = lower(args);
    if (a.find("perpendicular") != std::string::npos) m_way = Way::Perpendicular;
    else if (a.find("tangent") != std::string::npos) m_way = Way::Tangent;
    m_endTangent = m_way == Way::Tangent && a.find("end") != std::string::npos;
    m_stage = m_way == Way::Point ? Stage::Start : Stage::StartCurve;
    if (m_way != Way::Point) ctx.doc.clearSelection();
    return cont(prompt());
}

Step ConicCommand::finish(CommandContext& ctx, double rho)
{
    const auto c = conicArc(m_points[0], m_points[1], m_points[2], rho);
    if (!c) return cont(prompt(), "Could not make that conic.");
    ctx.doc.add(*c);
    s_rho = rho;
    char buf[120];
    std::snprintf(buf, sizeof buf, "Conic: rho %.4g (%s).", rho,
                  std::abs(rho - 0.5) < 1e-12 ? "parabola" : rho < 0.5 ? "ellipse arc" : "hyperbola");
    return done(buf);
}

ON_3dVector ConicCommand::startDirection(const ON_3dPoint& end) const
{
    if (m_way == Way::Tangent) return m_startTangent;
    // Perpendicular: square to the curve, in the plane of its tangent and the end.
    ON_3dVector d = across(end - m_start, m_startTangent);
    if (!d.Unitize()) return ON_3dVector::UnsetVector;
    return d;
}

ON_3dPoint ConicCommand::onStartLine(const ON_3dPoint& p) const { return m_start + ((p - m_start) * m_dir) * m_dir; }

Step ConicCommand::pickedStart(CommandContext& ctx, const Input& in)
{
    const Object* o = in.kind == Input::Kind::Curve ? ctx.doc.find(in.object) : nullptr;
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) return cont(prompt(), "Pick a curve where the conic starts.");
    const double t = closestParameter(*c, in.point);
    m_start = c->PointAt(t);
    m_startTangent = c->TangentAt(t);
    if (!m_startTangent.Unitize()) return cont(prompt(), "The curve has no direction there; pick another point.");
    ctx.lastPoint = m_start;
    m_stage = m_endTangent ? Stage::EndCurve : Stage::End;
    return cont(prompt());
}

Step ConicCommand::pickedEnd(CommandContext& ctx, const Input& in)
{
    const Object* o = in.kind == Input::Kind::Curve ? ctx.doc.find(in.object) : nullptr;
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) return cont(prompt(), "Pick a curve where the conic ends.");
    const double tol = ctx.doc.absoluteTolerance();
    const double t = closestParameter(*c, in.point);
    const ON_3dPoint end = c->PointAt(t);
    ON_3dVector endDir = c->TangentAt(t);
    if (!endDir.Unitize()) return cont(prompt(), "The curve has no direction there; pick another point.");
    if (end.DistanceTo(m_start) <= tol) return cont(prompt(), "The end must differ from the start.");
    const ON_3dVector dir = startDirection(end);
    if (!dir.IsValid()) return cont(prompt(), "The end lies on the start's tangent; pick another.");
    // A conic is flat: the start, the end and both tangents must lie in one plane.
    ON_3dVector n = ON_CrossProduct(dir, end - m_start);
    if (!n.Unitize()) return cont(prompt(), "The start's direction points straight at the end; pick another end.");
    if (std::abs(endDir * n) > 1e-9) return cont(prompt(), "The two tangents do not lie in one plane, so no conic fits; pick another end.");
    // Where the two tangent lines meet, in that plane.
    const ON_3dVector cr = ON_CrossProduct(dir, endDir);
    if (cr.Length() <= 1e-9) return cont(prompt(), "The two tangents are parallel and never meet, so no conic fits; pick another end.");
    const ON_3dVector w = end - m_start;
    const double a = (ON_CrossProduct(w, endDir) * cr) / (cr * cr);
    const ON_3dPoint apex = m_start + a * dir;
    if (apex.DistanceTo(m_start) <= tol || apex.DistanceTo(end) <= tol || !conicArc(m_start, apex, end, 0.5))
        return cont(prompt(), "The tangents meet at an end, so no conic fits; pick another end.");
    m_end = end;
    m_dir = dir;
    ctx.lastPoint = end;
    m_points = {m_start, apex, end};
    m_stage = Stage::Rho;
    return cont(prompt());
}

Step ConicCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return cancelled();
    if (in.kind == Input::Kind::Enter) return m_stage == Stage::Rho ? finish(ctx, m_rho) : cancelled();
    if (in.kind == Input::Kind::Text) {
        if (m_stage == Stage::Start && isOption(in.text, "perpendicular")) {
            m_way = Way::Perpendicular;
            m_stage = Stage::StartCurve;
            return cont(prompt());
        }
        if (m_stage == Stage::Start && isOption(in.text, "tangent")) {
            m_way = Way::Tangent;
            m_stage = Stage::StartCurve;
            return cont(prompt());
        }
        if (m_stage == Stage::End && m_way != Way::Point && isOption(in.text, "tangent")) {
            m_endTangent = true;
            m_stage = Stage::EndCurve;
            return cont(prompt());
        }
        if (m_stage == Stage::Rho)
            if (const auto v = parseNumber(in.text)) {
                if (!(*v > 0 && *v < 1)) return cont(prompt(), "Rho must be more than 0 and less than 1.");
                return finish(ctx, *v);
            }
    }
    if (m_stage == Stage::StartCurve) return pickedStart(ctx, in);
    if (m_stage == Stage::EndCurve) return pickedEnd(ctx, in);
    std::string why;
    const auto p = pointOf(ctx, in, why);
    if (!p) return cont(prompt(), why);
    const double tol = ctx.doc.absoluteTolerance();
    if (m_stage == Stage::Rho) {
        const auto rho = conicRhoThrough(m_points[0], m_points[1], m_points[2], *p);
        if (!rho) return cont(prompt(), "No conic with these ends and tangents passes there; pick a point inside the triangle.");
        return finish(ctx, *rho);
    }
    if (m_way == Way::Point) {
        // Start, where the tangents meet, end.
        for (const auto& q : m_points)
            if (p->DistanceTo(q) <= tol) return cont(prompt(), "That point repeats one already given; pick another.");
        if (m_points.size() == 2 && !conicArc(m_points[0], m_points[1], *p, 0.5))
            return cont(prompt(), "The three points lie on one line; pick another end.");
        m_points.push_back(*p);
        m_stage = m_points.size() == 1 ? Stage::Apex : m_points.size() == 2 ? Stage::End : Stage::Rho;
        return cont(prompt());
    }
    if (m_stage == Stage::End) {
        if (p->DistanceTo(m_start) <= tol) return cont(prompt(), "The end must differ from the start.");
        const ON_3dVector dir = startDirection(*p);
        if (!dir.IsValid() || ON_CrossProduct(dir, *p - m_start).Length() <= tol * (*p - m_start).Length())
            return cont(prompt(), "The end lies on the start's tangent; pick another.");
        m_end = *p;
        m_dir = dir;
        m_stage = Stage::Apex;
        return cont(prompt());
    }
    // Apex: on the start's line.
    const ON_3dPoint apex = onStartLine(*p);
    if (apex.DistanceTo(m_start) <= tol) return cont(prompt(), "That point is the start; pick a point along the start's direction.");
    if (!conicArc(m_start, apex, m_end, 0.5)) return cont(prompt(), "That point lies on the line to the end; pick another.");
    m_points = {m_start, apex, m_end};
    m_stage = Stage::Rho;
    return cont(prompt());
}

Preview ConicCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::Rho) {
        pv.markers = m_points;
        pv.guides.push_back({m_points[0], m_points[1], m_points[2]});
        const auto through = cursor.IsValid() ? conicRhoThrough(m_points[0], m_points[1], m_points[2], cursor) : std::nullopt;
        const double rho = through ? *through : m_rho;
        if (auto c = conicArc(m_points[0], m_points[1], m_points[2], rho)) pv.curves.push_back(shared(std::move(c)));
        pv.dots.push_back(m_points[1]);
        char buf[48];
        std::snprintf(buf, sizeof buf, "rho %.4f", rho);
        pv.readout = buf;
        return pv;
    }
    if (m_way != Way::Point) {
        if (m_stage == Stage::StartCurve) return pv;
        pv.markers.push_back(m_start);
        if (!cursor.IsValid()) return pv;
        if (m_stage == Stage::End || m_stage == Stage::EndCurve) {
            const ON_3dVector d = startDirection(cursor);
            if (d.IsValid()) {
                const double len = std::max(cursor.DistanceTo(m_start), 1e-6);
                pv.guides.push_back({m_start - len * d, m_start + len * d});
            }
            pv.guides.push_back({m_start, cursor});
            return pv;
        }
        // Apex.
        pv.markers.push_back(m_end);
        const ON_3dPoint apex = onStartLine(cursor);
        pv.guides.push_back({m_start, apex, m_end});
        if (auto c = conicArc(m_start, apex, m_end, m_rho)) pv.curves.push_back(shared(std::move(c)));
        return pv;
    }
    pv.markers = m_points;
    if (m_points.empty() || !cursor.IsValid()) return pv;
    pv.guides.push_back({m_points.back(), cursor});
    if (m_points.size() == 2) {
        pv.guides.insert(pv.guides.begin(), {m_points[0], m_points[1]});
        if (auto c = conicArc(m_points[0], m_points[1], cursor, m_rho)) pv.curves.push_back(shared(std::move(c)));
    }
    return pv;
}

}  // namespace dn

DN_COMMAND("Parabola", dn::ParabolaCommand())
DN_COMMAND("Parabola3Pt", dn::Parabola3PtCommand())
DN_COMMAND("Hyperbola", dn::HyperbolaCommand())
DN_COMMAND("Conic", dn::ConicCommand())
