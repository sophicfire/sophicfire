// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FinRibbonCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/CurveMath.h"
#include "core/FinRibbon.h"
#include "core/PointInput.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

double s_finDistance = 1, s_ribbonDistance = 1;
bool s_bothSides = false, s_flip = false;
OffsetCorner s_corner = OffsetCorner::Sharp;

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

// The face's normal (its outward side) at its point nearest p.
ON_3dVector normalAt(const ON_Brep& b, int face, const ON_3dPoint& p)
{
    const int f = face >= 0 && face < b.m_F.Count() ? face : 0;
    const ON_Surface* s = b.m_F[f].SurfaceOf();
    if (!s) return ON_3dVector::ZAxis;
    double u = 0, v = 0;
    nearestOnSurface(*s, p, u, v);
    ON_3dVector n = s->NormalAt(u, v);
    if (b.m_F[f].m_bRev) n = -n;
    return n;
}

}  // namespace

// ---- Fin

const ON_Curve* FinCommand::curve(const CommandContext& ctx) const
{
    const Object* o = ctx.doc.find(m_curveObject);
    if (!o) return nullptr;
    if (m_edge < 0) return ON_Curve::Cast(o->geometry.get());
    const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
    return b && m_edge < b->m_E.Count() ? &b->m_E[m_edge] : nullptr;
}

Prompt FinCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Curve) {
        p.text = "Select a curve on a surface, or an edge";
        p.curveUnderCursor = true;
    } else if (m_stage == Stage::Surface) {
        p.text = "Select the surface the curve lies on";
        p.faceUnderCursor = true;
    } else {
        p.text = "Distance <" + number(s_finDistance) + ">";
    }
    p.options = {{"BothSides", m_bothSides ? "Yes" : "No"}, {"Flip", m_flip ? "Yes" : "No"}};
    return p;
}

Step FinCommand::start(CommandContext&, const std::string&)
{
    m_bothSides = s_bothSides, m_flip = s_flip;
    return cont(prompt());
}

Step FinCommand::make(CommandContext& ctx, double d)
{
    const ON_Curve* c = curve(ctx);
    const ON_Brep* b = brepOf(ctx, m_srfObject);
    if (!c || !b) return {Step::State::Cancelled, {}, "The curve or surface is gone."};
    StripResult r = finSurface(*c, *b, m_face, d, m_bothSides, m_flip, ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(), r.why);
    s_finDistance = d, s_bothSides = m_bothSides, s_flip = m_flip;
    ctx.doc.setSelection({ctx.doc.add(*r.brep)});
    return {Step::State::Done, {}, r.why.empty() ? "Fin made." : "Fin made. " + r.why};
}

Step FinCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        ctx.doc.clearSelection();
        return {Step::State::Cancelled, {}, {}};
    }
    if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "bothsides")) m_bothSides = !m_bothSides;
        else if (isOption(in.text, "flip")) m_flip = !m_flip;
        else if (m_stage == Stage::Distance) {
            const auto d = parseNumber(in.text);
            if (!d || !(*d > 0)) return cont(prompt(), "The distance is a number greater than 0.");
            return make(ctx, *d);
        } else {
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        return cont(prompt());
    }
    if (m_stage == Stage::Curve) {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Edge && in.kind != Input::Kind::Curve) return cont(prompt(), "Click a curve or an edge.");
        m_curveObject = in.object;
        m_edge = in.kind == Input::Kind::Edge ? in.part : -1;
        if (!curve(ctx)) return cont(prompt(), "Click a curve or an edge.");
        ctx.doc.setSelection({m_curveObject});  // shown picked
        if (m_edge >= 0) {
            // An edge: the face it bounds (the first one, when two share it).
            const ON_Brep* b = brepOf(ctx, m_curveObject);
            const ON_BrepEdge& e = b->m_E[m_edge];
            m_srfObject = m_curveObject;
            m_face = e.m_ti.Count() ? b->m_T[e.m_ti[0]].FaceIndexOf() : -1;
            m_stage = Stage::Distance;
        } else {
            m_stage = Stage::Surface;
        }
        return cont(prompt());
    }
    if (m_stage == Stage::Surface) {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Face || !brepOf(ctx, in.object)) return cont(prompt(), "Click the surface.");
        m_srfObject = in.object;
        m_face = in.part;
        m_stage = Stage::Distance;
        ctx.doc.setSelection({m_curveObject, m_srfObject});  // both shown picked
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return make(ctx, s_finDistance);
    if (in.kind == Input::Kind::Point) {
        const ON_Curve* c = curve(ctx);
        if (!c) return {Step::State::Cancelled, {}, "The curve is gone."};
        const ON_3dPoint foot = c->PointAt(closestParameter(*c, in.point));
        const double d = in.point.DistanceTo(foot);
        if (!(d > ctx.doc.absoluteTolerance())) return cont(prompt(), "Click away from the curve.");
        // The side clicked on decides the way it grows (the face's outward side, or the other).
        if (const ON_Brep* b = brepOf(ctx, m_srfObject)) m_flip = (in.point - foot) * normalAt(*b, m_face, foot) < 0;
        return make(ctx, d);
    }
    return cont(prompt());
}

Preview FinCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    const ON_Curve* c = curve(ctx);
    if (m_stage == Stage::Surface && c) {
        // The picked curve (an edge has no selection of its own) shown while the surface is asked for.
        pv.curves.push_back(std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
        pv.highlight = true;
        return pv;
    }
    if (m_stage != Stage::Distance) return pv;
    const ON_Brep* b = brepOf(ctx, m_srfObject);
    if (!c || !b) return pv;
    double d = s_finDistance;
    bool flip = m_flip;
    if (cursor.IsValid()) {
        const ON_3dPoint foot = c->PointAt(closestParameter(*c, cursor));
        d = cursor.DistanceTo(foot);
        flip = (cursor - foot) * normalAt(*b, m_face, foot) < 0;
    }
    pv.curves.push_back(std::shared_ptr<const ON_Curve>(c->DuplicateCurve()));
    // A few lines standing on the surface where the fin would be.
    for (int i = 0; i <= 16; ++i) {
        const ON_3dPoint p = c->PointAt(c->Domain().ParameterAt(i / 16.0));
        ON_3dVector n = normalAt(*b, m_face, p);
        if (flip) n = -n;
        n.Unitize();
        pv.shapes.push_back({m_bothSides ? p - d * n : p, p + d * n});
    }
    pv.highlight = true;
    pv.readout = number(d);
    return pv;
}

// ---- Ribbon

Prompt RibbonCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Curve) {
        p.text = "Select a planar curve for the ribbon";
        p.pickCurve = true;
        return p;
    }
    if (m_stage == Stage::Distance) {
        p.text = "Ribbon width <" + number(s_ribbonDistance) + ">";
        return p;
    }
    p.text = "Side for the ribbon";
    p.options = {{"Distance", number(s_ribbonDistance)}, {"Corner", m_corner == OffsetCorner::Sharp ? "Sharp" : "Round"}};
    return p;
}

Step RibbonCommand::start(CommandContext&, const std::string&)
{
    m_corner = s_corner;
    return cont(prompt());
}

Step RibbonCommand::input(CommandContext& ctx, const Input& typed)
{
    // Typed coordinates for the side are a point (a plain number is the width).
    Input in = typed;
    if (m_stage == Stage::Side && in.kind == Input::Kind::Text && !parseNumber(in.text))
        if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) in = Input::picked(*p);
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Distance) {
            m_stage = Stage::Side;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Distance) {
        m_stage = Stage::Side;
        if (in.kind == Input::Kind::Enter) return cont(prompt());
        const auto d = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!d || !(*d > 0)) {
            m_stage = Stage::Distance;
            return cont(prompt(), "The width is a number greater than 0.");
        }
        s_ribbonDistance = *d;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        if (m_stage == Stage::Side) {
            if (isOption(in.text, "distance")) {
                m_stage = Stage::Distance;
                return cont(prompt());
            }
            if (isOption(in.text, "corner")) {
                m_corner = m_corner == OffsetCorner::Sharp ? OffsetCorner::Round : OffsetCorner::Sharp;
                return cont(prompt());
            }
            if (const auto d = parseNumber(in.text); d && *d > 0) {
                s_ribbonDistance = *d;
                return cont(prompt());
            }
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Curve) {
        const Object* o = in.kind == Input::Kind::Curve ? ctx.doc.find(in.object) : nullptr;
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cont(prompt(), "Click a curve.");
        if (!offsetPlane(*c, ctx.cplane, ctx.doc.absoluteTolerance(), m_plane)) return cont(prompt(), "The curve does not lie in a plane.");
        m_curve = in.object;
        m_stage = Stage::Side;
        ctx.doc.setSelection({m_curve});
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Point) return cont(prompt(), "Click the side for the ribbon.");
    const Object* o = ctx.doc.find(m_curve);
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) return {Step::State::Cancelled, {}, "The curve is gone."};
    const OffsetSide side = offsetSideOf(*c, m_plane, in.point);
    StripResult r = ribbonSurface(*c, side.side * s_ribbonDistance, m_corner, ctx.cplane, ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(), r.why);
    s_corner = m_corner;
    const ON_Plane frame = o->frame;
    ctx.doc.setSelection({ctx.doc.add(*r.brep, o->layer, &frame)});
    return {Step::State::Done, {}, "Ribbon made."};
}

Preview RibbonCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage != Stage::Side || !cursor.IsValid()) return pv;
    const Object* o = ctx.doc.find(m_curve);
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) return pv;
    const OffsetSide side = offsetSideOf(*c, m_plane, cursor);
    OffsetResult off = offsetCurve(*c, m_plane, side.side * s_ribbonDistance, m_corner, ctx.doc.absoluteTolerance());
    for (auto& k : off.curves) pv.curves.push_back(std::shared_ptr<const ON_Curve>(k.release()));
    pv.highlight = true;
    return pv;
}

}  // namespace dn
