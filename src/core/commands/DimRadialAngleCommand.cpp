// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DimRadialAngleCommand.h"

#include <algorithm>
#include <cctype>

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

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

// The straight piece of a curve nearest the click: a line, or a polyline's or polycurve's straight segment.
std::optional<ON_Line> lineAt(const ON_Curve& c, const ON_3dPoint& at, double tol)
{
    if (const auto* l = ON_LineCurve::Cast(&c)) return l->m_line;
    std::optional<ON_Line> best;
    double bestD = ON_DBL_MAX;
    for (const auto& seg : explodeCurve(c, tol)) {
        if (!seg->IsLinear(tol)) continue;
        const double d = seg->PointAt(closestParameter(*seg, at)).DistanceTo(at);
        if (d < bestD) bestD = d, best = ON_Line(seg->PointAtStart(), seg->PointAtEnd());
    }
    return best;
}

void addDrawing(Preview& pv, const ON_Geometry& g)
{
    const DimDrawing dr = anyDimensionDrawing(g, defaultDimStyle());
    for (const auto& l : dr.lines) pv.shapes.push_back(l);
    for (const auto& a : dr.arrows) pv.shapes.push_back({a[0], a[1], a[2], a[0]});
    pv.readout = dr.text;
}

Step finish(CommandContext& ctx, const ON_Geometry& g)
{
    if (ObjectId id = ctx.doc.add(g)) {
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
    }
    return {Step::State::Done, {}, {}};
}

}  // namespace

// ---------------------------------------------------------------- DimRadius, DimDiameter

Prompt DimRadiusCommand::prompt() const
{
    Prompt p;
    if (!m_circle) {
        p.text = "Select a circle, arc or curve to dimension";
        p.pickCurve = true;
    } else {
        p.text = "Dimension location";
    }
    return p;
}

Step DimRadiusCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step DimRadiusCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (!m_circle) {
        const Object* o = ctx.doc.find(in.object);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cont(prompt(), "Pick a curve.");
        ON_Circle circle;
        if (!circleAt(*c, in.point, circle)) return cont(prompt(), "The curve is straight there; pick where it bends.");
        m_circle = circle;
        return cont(prompt());
    }
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) return cont(prompt(), "Pick where the dimension goes.");
    auto d = makeRadialDimension(m_diameter, *m_circle, *p);
    if (!d) return cont(prompt(), "No dimension there.");
    return finish(ctx, *d);
}

Preview DimRadiusCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_circle || !cursor.IsValid()) return pv;
    if (auto d = makeRadialDimension(m_diameter, *m_circle, cursor)) addDrawing(pv, *d);
    return pv;
}

// ---------------------------------------------------------------- DimAngle

Prompt DimAngleCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::First: p.text = "Select first line, or an arc"; p.pickCurve = true; break;
    case Stage::Second: p.text = "Select second line"; p.pickCurve = true; break;
    case Stage::Arc: p.text = "Dimension arc location (the side it is on is the angle measured)"; p.noSnap = false; break;
    case Stage::Vertex: p.text = "Angle vertex"; break;
    case Stage::Point1: p.text = "First point on the angle's side"; p.orthoFrom = m_vertex; break;
    case Stage::Point2: p.text = "Second point on the angle's side"; p.orthoFrom = m_vertex; break;
    }
    return p;
}

Step DimAngleCommand::start(CommandContext&, const std::string& args)
{
    m_fromPoints = lower(args).find("point") != std::string::npos;
    m_stage = m_fromPoints ? Stage::Vertex : Stage::First;
    return cont(prompt());
}

std::unique_ptr<ON_DimAngular> DimAngleCommand::dimWith(const ON_3dPoint& arcPoint) const
{
    if (m_arc) return makeArcAngleDimension(*m_arc, arcPoint);
    if (m_fromPoints) return makePointsAngleDimension(m_vertex, m_p1, m_p2, arcPoint);
    return makeAngleDimension(m_l1, m_on1, m_l2, m_on2, arcPoint);
}

Step DimAngleCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    const double tol = ctx.doc.absoluteTolerance();
    if (m_stage == Stage::First || m_stage == Stage::Second) {
        const Object* o = ctx.doc.find(in.object);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cont(prompt(), "Pick a line.");
        ON_Arc arc;
        if (m_stage == Stage::First && !ON_LineCurve::Cast(c) && c->IsArc(nullptr, &arc, tol) && !arc.IsCircle()) {
            m_arc = arc;
            m_stage = Stage::Arc;
            return cont(prompt());
        }
        const auto line = lineAt(*c, in.point, tol);
        if (!line) return cont(prompt(), "Pick a straight line (or a straight segment).");
        if (m_stage == Stage::First) {
            m_l1 = *line;
            m_on1 = in.point;
            m_stage = Stage::Second;
            return cont(prompt());
        }
        ON_3dVector a = m_l1.Direction(), b = line->Direction();
        a.Unitize();
        b.Unitize();
        if (ON_CrossProduct(a, b).Length() < 1e-9) return cont(prompt(), "The lines are parallel: there is no angle between them.");
        m_l2 = *line;
        m_on2 = in.point;
        m_stage = Stage::Arc;
        return cont(prompt());
    }
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) return cont(prompt(), "Pick a point.");
    ctx.lastPoint = p;
    switch (m_stage) {
    case Stage::Vertex: m_vertex = *p; m_stage = Stage::Point1; return cont(prompt());
    case Stage::Point1:
        if (p->DistanceTo(m_vertex) <= tol) return cont(prompt(), "The point must differ from the vertex.");
        m_p1 = *p;
        m_stage = Stage::Point2;
        return cont(prompt());
    case Stage::Point2: {
        ON_3dVector a = m_p1 - m_vertex, b = *p - m_vertex;
        if (b.Length() <= tol || ON_CrossProduct(a, b).Length() <= tol * a.Length()) return cont(prompt(), "The three points lie in a line.");
        m_p2 = *p;
        m_stage = Stage::Arc;
        return cont(prompt());
    }
    case Stage::Arc: {
        auto d = dimWith(*p);
        if (!d) return cont(prompt(), "No angle to dimension there.");
        return finish(ctx, *d);
    }
    default: break;
    }
    return cont(prompt());
}

Preview DimAngleCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!cursor.IsValid()) return pv;
    if (m_stage == Stage::Point1 || m_stage == Stage::Point2) {
        pv.markers.push_back(m_vertex);
        if (m_p1.IsValid() && m_stage == Stage::Point2) pv.guides.push_back({m_vertex, m_p1});
        pv.guides.push_back({m_vertex, cursor});
        return pv;
    }
    if (m_stage != Stage::Arc) return pv;
    if (auto d = dimWith(cursor)) addDrawing(pv, *d);
    return pv;
}

}  // namespace dn
