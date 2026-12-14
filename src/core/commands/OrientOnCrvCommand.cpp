// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OrientOnCrvCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/ControlPoints.h"
#include "core/OrientOnCrv.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/commands/TransformCommand.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

}  // namespace

Prompt OrientOnCrvCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select objects to set on a curve. Press Enter when done";
        p.selectObjects = true;
        break;
    case Stage::Base: p.text = "Base point (the point of the objects that goes onto the curve)"; break;
    case Stage::Place:
        p.text = m_copies.empty() ? "Point on a curve or edge" : "Point on a curve or edge. Press Enter when done";
        p.curveUnderCursor = true;
        for (ObjectId id : m_objects) p.notUnderCursor.push_back(id);
        for (ObjectId id : m_copies) p.notUnderCursor.push_back(id);
        p.options = {{"Copy", m_copy ? "Yes" : "No"},
                     {"Perpendicular", m_perpendicular ? "Yes" : "No"},
                     {"Flip", m_flip ? "Yes" : "No"},
                     {"Angle", number(m_angle)}};
        break;
    case Stage::Angle: p.text = "Angle about the curve's direction, in degrees <" + number(m_angle) + ">"; break;
    }
    return p;
}

Step OrientOnCrvCommand::take(CommandContext& ctx)
{
    m_objects = transformTargets(ctx.doc);
    if (m_objects.empty()) return {Step::State::Cancelled, {}, {}};
    m_stage = Stage::Base;
    return cont(prompt());
}

Step OrientOnCrvCommand::start(CommandContext& ctx, const std::string&)
{
    if (!transformTargets(ctx.doc).empty()) return take(ctx);
    return cont(prompt());
}

ON_Xform OrientOnCrvCommand::moveTo(const CommandContext& ctx, ObjectId object, int edge, const ON_3dPoint& p) const
{
    if (std::find(m_objects.begin(), m_objects.end(), object) != m_objects.end()) return ON_Xform::Nan;
    if (std::find(m_copies.begin(), m_copies.end(), object) != m_copies.end()) return ON_Xform::Nan;
    const Object* o = ctx.doc.find(object);
    if (!o) return ON_Xform::Nan;
    const ON_Curve* c = nullptr;
    if (edge < 0) c = ON_Curve::Cast(o->geometry.get());
    else if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && edge < b->m_E.Count()) c = &b->m_E[edge];
    if (!c) return ON_Xform::Nan;
    return orientOnCurve(m_from, *c, p, m_perpendicular, m_flip, m_angle);
}

Step OrientOnCrvCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    switch (m_stage) {
    case Stage::Select:
        if (in.kind == Input::Kind::Enter) return take(ctx);
        return cont(prompt(), "Select objects, then press Enter.");
    case Stage::Base: {
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return in.kind == Input::Kind::Enter ? Step{Step::State::Cancelled, {}, {}} : cont(prompt(), "Pick the base point.");
        m_base = *p;
        m_from = ctx.cplane;
        m_from.SetOrigin(m_base);
        ctx.lastPoint = p;
        m_stage = Stage::Place;
        return cont(prompt());
    }
    case Stage::Angle: {
        if (in.kind == Input::Kind::Text)
            if (auto n = parseNumber(in.text)) m_angle = *n;
        m_stage = Stage::Place;
        return cont(prompt());
    }
    case Stage::Place: {
        if (in.kind == Input::Kind::Enter) {
            if (m_copies.empty()) return {Step::State::Cancelled, {}, {}};
            ctx.doc.setSelection(m_copies);
            return {Step::State::Done, {}, std::to_string(m_copies.size()) + (m_copies.size() == 1 ? " object set." : " objects set.")};
        }
        if (in.kind == Input::Kind::Text) {
            const std::string w = lower(in.text);
            if (w == "copy") return m_copy = !m_copy, cont(prompt());
            if (w == "perpendicular") return m_perpendicular = !m_perpendicular, cont(prompt());
            if (w == "flip") return m_flip = !m_flip, cont(prompt());
            if (w == "angle") return m_stage = Stage::Angle, cont(prompt());
            return cont(prompt(), "Click a point on a curve.");
        }
        if (in.kind != Input::Kind::Edge && in.kind != Input::Kind::Curve) return cont(prompt(), "Click a point on a curve or edge.");
        const ON_Xform xf = moveTo(ctx, in.object, in.kind == Input::Kind::Curve ? -1 : in.part, in.point);
        if (!xf.IsValid()) return cont(prompt(), "Click a point on another curve (not on the objects being set).");
        std::vector<ObjectId> made;
        const std::string problem = applyTransform(ctx.doc, m_objects, xf, m_copy, made);
        if (!m_copy) {
            ctx.doc.setSelection(m_objects);
            return {Step::State::Done, {}, problem.empty() ? std::string("Objects set on the curve.") : problem};
        }
        for (ObjectId id : made) m_copies.push_back(id);
        return cont(prompt(), problem);
    }
    }
    return cont(prompt());
}

Preview OrientOnCrvCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage != Stage::Place || !cursor.IsValid() || !ctx.curveUnderCursor) return pv;
    const ON_Xform xf = moveTo(ctx, ctx.curveUnderCursor->first, ctx.curveUnderCursor->second, cursor);
    if (!xf.IsValid()) return pv;
    pv.highlight = true;
    for (ObjectId id : m_objects)
        if (auto g = transformedTarget(ctx.doc, id, xf))
            for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
    pv.markers.push_back(cursor);
    return pv;
}

}  // namespace dn
