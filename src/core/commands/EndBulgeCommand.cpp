// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "EndBulgeCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>

#include "core/CurveMath.h"
#include "core/EndBulge.h"
#include "core/PointInput.h"

namespace dn {

namespace {

bool s_keepCurvature = true;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

}  // namespace

EndBulgeCommand::EndBulgeCommand() : m_keepCurvature(s_keepCurvature) {}

Prompt EndBulgeCommand::prompt() const
{
    Prompt p;
    if (!m_picked) {
        p.text = "Select a curve near the end to adjust, or a surface edge";
        p.curveUnderCursor = true;
    } else {
        p.text = "Drag the bulge point along the tangent, or type a ratio <1>";
        p.constrainTo = ON_Line(m_end, m_second);
        p.orthoFrom = m_end;
    }
    p.options = {{"Preserve", m_keepCurvature ? "Curvature" : "Tangency"}};
    return p;
}

Step EndBulgeCommand::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.clearSelection();
    return cont(prompt());
}

double EndBulgeCommand::ratioAt(const ON_3dPoint& p) const
{
    const ON_3dVector d = m_second - m_end;
    const double l2 = d * d;
    return l2 > 0 ? ((p - m_end) * d) / l2 : 1;
}

// Card 39M2d: the curve a point (clicked off the curve's line, or typed) is on or next to: the nearest shown curve
// within a little of it (a fiftieth of the curve's length, at least ten times the tolerance). 0: none.
static ObjectId curveNear(const Document& doc, const ON_3dPoint& p)
{
    ObjectId best = 0;
    double bestD = ON_DBL_MAX;
    for (const Object& o : doc.objects()) {
        const auto* c = ON_Curve::Cast(o.geometry.get());
        if (!c || !doc.isVisible(o)) continue;
        const double d = c->PointAt(closestParameter(*c, p)).DistanceTo(p);
        const double len = arcLength(*c, c->Domain().Min(), c->Domain().Max());
        if (d <= std::max(10 * doc.absoluteTolerance(), 0.02 * len) && d < bestD) bestD = d, best = o.id;
    }
    return best;
}

Step EndBulgeCommand::input(CommandContext& ctx, const Input& given)
{
    if (given.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    Input in = given;
    if (!m_picked) {
        // Card 39M2d: a curve picked whole (MCP object=), or a point on or next to a curve's end (a click that did not
        // land on the curve's line, or a typed x,y,z) are taken as a click on that curve there.
        if (in.kind == Input::Kind::Curve && in.object) in = Input::pickedEdge(in.object, -1, in.point);
        std::optional<ON_3dPoint> at;
        if (in.kind == Input::Kind::Point && in.point.IsValid()) at = in.point;
        if (in.kind == Input::Kind::Text) at = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (at)
            if (const ObjectId id = curveNear(ctx.doc, *at)) in = Input::pickedEdge(id, -1, *at);
    }
    if (in.kind == Input::Kind::Text) {
        const std::string t = lower(in.text);
        if (!t.empty() && std::string("preserve").rfind(t, 0) == 0) {
            m_keepCurvature = !m_keepCurvature;
            return cont(prompt());
        }
        if (t == "curvature" || t == "tangency") {
            m_keepCurvature = t == "curvature";
            return cont(prompt());
        }
        if (m_picked)
            if (const auto v = parseNumber(in.text)) return apply(ctx, *v);
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (!m_picked) {
        if (in.kind != Input::Kind::Edge || !in.object) return cont(prompt(), "Click a curve near its end, or a surface edge.");
        const Object* o = ctx.doc.find(in.object);
        if (!o) return cont(prompt());
        std::string why;
        bool ok = false;
        if (in.part < 0) {
            const auto* c = ON_Curve::Cast(o->geometry.get());
            if (!c) return cont(prompt(), "Click a curve near its end, or a surface edge.");
            m_atEnd = in.point.DistanceTo(c->PointAtEnd()) < in.point.DistanceTo(c->PointAtStart());
            ok = bulgeHandle(*c, m_atEnd, m_end, m_second, why);
        } else if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
            ok = bulgeHandle(*b, in.part, m_end, m_second, why);
        }
        if (!ok) return cont(prompt(), why);
        m_object = in.object, m_edge = in.part, m_picked = true;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Point) return apply(ctx, ratioAt(in.point));
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, "Nothing changed."};
    return cont(prompt(), "Drag the bulge point, or type a ratio.");
}

Preview EndBulgeCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_picked) return pv;
    const Object* o = ctx.doc.find(m_object);
    if (!o) return pv;
    const ON_3dVector d = m_second - m_end;
    pv.guides.push_back({m_end - 0.25 * d, m_end + 3.0 * d});
    if (!cursor.IsValid()) return pv;
    const double ratio = ratioAt(cursor);
    pv.markers.push_back(m_end + ratio * d);
    if (!(ratio > 0)) return pv;
    BulgeResult r;
    if (m_edge < 0) {
        if (const auto* c = ON_Curve::Cast(o->geometry.get())) r = bulgeCurveEnd(*c, m_atEnd, ratio, m_keepCurvature);
        if (auto* c = ON_Curve::Cast(r.geometry.get())) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
    } else if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
        r = bulgeSurfaceEdge(*b, m_edge, ratio, m_keepCurvature);
        if (const auto* nb = ON_Brep::Cast(r.geometry.get())) {
            // The changed face's lines both ways.
            for (int fi = 0; fi < nb->m_F.Count(); ++fi) {
                if (nb->m_F[fi].SurfaceOf() == b->m_F[fi].SurfaceOf()) continue;
                const ON_Surface* s = nb->m_F[fi].SurfaceOf();
                for (int dir = 0; dir < 2; ++dir)
                    for (int i = 0; i <= 8; ++i)
                        if (ON_Curve* c = s->IsoCurve(dir, s->Domain(1 - dir).ParameterAt(i / 8.0)))
                            pv.curves.push_back(std::shared_ptr<const ON_Curve>(c));
            }
        }
    }
    pv.highlight = true;
    return pv;
}

Step EndBulgeCommand::apply(CommandContext& ctx, double ratio)
{
    const Object* o = ctx.doc.find(m_object);
    if (!o) return {Step::State::Cancelled, {}, "The object is gone."};
    if (!(ratio > 0)) return cont(prompt(), m_edge < 0 ? "The bulge point must stay on the curve's side of the end."
                                                         : "The bulge point must stay on the surface's side of the edge.");
    BulgeResult r;
    if (m_edge < 0) {
        if (const auto* c = ON_Curve::Cast(o->geometry.get())) r = bulgeCurveEnd(*c, m_atEnd, ratio, m_keepCurvature);
    } else if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
        r = bulgeSurfaceEdge(*b, m_edge, ratio, m_keepCurvature);
    }
    if (!r.geometry) return {Step::State::Cancelled, {}, r.why};
    ctx.doc.replace(m_object, *r.geometry);
    ctx.doc.setSelection({m_object});
    s_keepCurvature = m_keepCurvature;
    char buf[200];
    std::snprintf(buf, sizeof buf, "End bulge x %.3g (tangent kept%s).", ratio,
                  r.curvatureKept ? ", curvature kept" : m_keepCurvature ? "; too few control points to keep the curvature too" : "");
    return {Step::State::Done, {}, buf};
}

}  // namespace dn

DN_COMMAND("EndBulge", dn::EndBulgeCommand())
