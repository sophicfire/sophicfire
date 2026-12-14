// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PushPullCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}
const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

Prompt PushPullCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Face:
        p.text = "Planar face to push or pull";
        p.pickFaces = true;
        p.options = {{"Curve", {}}};
        break;
    case Stage::Curve:
        p.text = "Closed curve drawn on a planar face of a solid";
        p.pickCurve = true;
        p.options = {{"Face", {}}};
        break;
    case Stage::Distance:
        p.text = "Distance (out positive, in negative)";
        p.constrainTo = ON_Line(m_base, m_base + m_region->normal);
        break;
    }
    return p;
}

Step PushPullCommand::takeCurve(CommandContext& ctx, ObjectId curve)
{
    const ON_Curve* c = curveOf(ctx, curve);
    if (!c) return cont(prompt(), "Pick a curve.");
    const double tol = ctx.doc.absoluteTolerance();
    std::string why;
    for (const Object& o : ctx.doc.objects()) {
        const ON_Brep* b = ON_Brep::Cast(o.geometry.get());
        if (!b || !b->IsSolid() || !ctx.doc.isSelectable(o)) continue;
        if (auto r = curveRegion(*b, *c, tol, why)) {
            m_solid = o.id;
            m_curve = curve;
            m_region = std::make_shared<PushPullRegion>(std::move(*r));
            m_base = c->BoundingBox().Center();
            m_stage = Stage::Distance;
            ctx.doc.clearSelection();
            ctx.doc.select(curve);
            return cont(prompt());
        }
    }
    return cont(prompt(), why.empty() ? "The curve does not lie on a planar face of a solid." : why);
}

Step PushPullCommand::start(CommandContext& ctx, const std::string&)
{
    // A closed curve selected beforehand: push or pull its area.
    for (ObjectId id : ctx.doc.selected())
        if (const ON_Curve* c = curveOf(ctx, id); c && c->IsClosed()) {
            m_stage = Stage::Curve;
            return takeCurve(ctx, id);
        }
    return cont(prompt());
}

Step PushPullCommand::finish(CommandContext& ctx, double distance)
{
    const ON_Brep* b = brepOf(ctx, m_solid);
    if (!b || !m_region) return {Step::State::Cancelled, {}, {}};
    PushPullResult r = pushPull(*b, *m_region, distance, ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(), r.why);
    ctx.doc.replace(m_solid, *r.brep);
    if (m_curve) ctx.doc.select(m_curve, false);
    return {Step::State::Done, {}, distance > 0 ? "Pulled out." : "Pushed in."};
}

Step PushPullCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || (in.kind == Input::Kind::Enter && m_stage != Stage::Distance)) {
        if (m_curve) ctx.doc.select(m_curve, false);
        return {Step::State::Cancelled, {}, {}};
    }
    const double tol = ctx.doc.absoluteTolerance();
    switch (m_stage) {
    case Stage::Face: {
        if (in.kind == Input::Kind::Text && lower(in.text) == "curve") {
            m_stage = Stage::Curve;
            return cont(prompt());
        }
        const ON_Brep* b = in.kind == Input::Kind::Face ? brepOf(ctx, in.object) : nullptr;
        if (!b || in.part < 0) return cont(prompt(), "Click a planar face of a solid.");
        std::string why;
        auto r = faceRegion(*b, in.part, tol, why);
        if (!r) return cont(prompt(), why);
        m_solid = in.object;
        m_region = std::make_shared<PushPullRegion>(std::move(*r));
        m_base = in.point;
        m_stage = Stage::Distance;
        return cont(prompt());
    }
    case Stage::Curve:
        if (in.kind == Input::Kind::Text && lower(in.text) == "face") {
            m_stage = Stage::Face;
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Curve) return cont(prompt(), "Pick a closed curve.");
        return takeCurve(ctx, in.object);
    case Stage::Distance: {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text)
            if (auto n = parseNumber(in.text)) return finish(ctx, *n);
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Type a distance, or pick a point.");
        return finish(ctx, (*p - m_base) * m_region->normal);
    }
    }
    return cont(prompt());
}

Preview PushPullCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage != Stage::Distance || !m_region || !cursor.IsValid()) return pv;
    const double d = (cursor - m_base) * m_region->normal;
    if (auto block = pushPullBlock(*m_region, d, ctx.doc.absoluteTolerance()))
        for (auto& piece : wireframe(*block)) pv.shapes.push_back(std::move(piece));
    pv.highlight = true;
    pv.guides = {{m_base, m_base + d * m_region->normal}};
    pv.readout = (d >= 0 ? "out " : "in ") + lengthText(ctx.doc, std::abs(d));
    return pv;
}

}  // namespace dn
