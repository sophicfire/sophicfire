// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OrientOnSrfCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/ControlPoints.h"
#include "core/OrientOnSrf.h"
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

Prompt OrientOnSrfCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select objects to set on a surface. Press Enter when done";
        p.selectObjects = true;
        break;
    case Stage::Base: p.text = "Base point (the point of the objects that goes onto the surface)"; break;
    case Stage::Place:
        p.text = m_copies.empty() ? "Point on a surface or face" : "Point on a surface or face. Press Enter when done";
        p.faceUnderCursor = true;
        p.options = {{"Copy", m_copy ? "Yes" : "No"}, {"Flip", m_flip ? "Yes" : "No"}, {"Angle", number(m_angle)}};
        break;
    case Stage::Angle: p.text = "Angle about the surface's normal, in degrees <" + number(m_angle) + ">"; break;
    }
    return p;
}

Step OrientOnSrfCommand::take(CommandContext& ctx)
{
    m_objects = transformTargets(ctx.doc);
    if (m_objects.empty()) return {Step::State::Cancelled, {}, {}};
    m_stage = Stage::Base;
    return cont(prompt());
}

Step OrientOnSrfCommand::start(CommandContext& ctx, const std::string&)
{
    if (!transformTargets(ctx.doc).empty()) return take(ctx);
    return cont(prompt());
}

ON_Xform OrientOnSrfCommand::moveTo(const CommandContext& ctx, ObjectId object, int face, const ON_3dPoint& p) const
{
    if (std::find(m_objects.begin(), m_objects.end(), object) != m_objects.end()) return ON_Xform::Nan;
    if (std::find(m_copies.begin(), m_copies.end(), object) != m_copies.end()) return ON_Xform::Nan;
    const Object* o = ctx.doc.find(object);
    const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b || face < 0 || face >= b->m_F.Count()) return ON_Xform::Nan;
    return orientOnFace(m_from, b->m_F[face], p, m_flip, m_angle);
}

Step OrientOnSrfCommand::input(CommandContext& ctx, const Input& in)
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
            if (w == "flip") return m_flip = !m_flip, cont(prompt());
            if (w == "angle") return m_stage = Stage::Angle, cont(prompt());
            return cont(prompt(), "Click a point on a surface.");
        }
        if (in.kind != Input::Kind::Face) return cont(prompt(), "Click a point on a surface or face.");
        const ON_Xform xf = moveTo(ctx, in.object, in.part, in.point);
        if (!xf.IsValid()) return cont(prompt(), "Click a point on another surface (not on the objects being set).");
        std::vector<ObjectId> made;
        const std::string problem = applyTransform(ctx.doc, m_objects, xf, m_copy, made);
        if (!m_copy) {
            ctx.doc.setSelection(m_objects);
            return {Step::State::Done, {}, problem.empty() ? std::string("Objects set on the surface.") : problem};
        }
        for (ObjectId id : made) m_copies.push_back(id);
        return cont(prompt(), problem);
    }
    }
    return cont(prompt());
}

Preview OrientOnSrfCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage != Stage::Place || !cursor.IsValid() || !ctx.faceUnderCursor) return pv;
    const ON_Xform xf = moveTo(ctx, ctx.faceUnderCursor->first, ctx.faceUnderCursor->second, cursor);
    if (!xf.IsValid()) return pv;
    pv.highlight = true;
    for (ObjectId id : m_objects)
        if (auto g = transformedTarget(ctx.doc, id, xf))
            for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
    pv.markers.push_back(cursor);
    return pv;
}

}  // namespace dn
