// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FlowAlongSrfCommand.h"

#include <algorithm>
#include <cctype>

#include "core/ControlPoints.h"
#include "core/Deform.h"
#include "core/commands/DeformCommand.h"
#include "core/commands/TransformCommand.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

const ON_BrepFace* faceOf(const CommandContext& ctx, ObjectId id, int face)
{
    const Object* o = ctx.doc.find(id);
    const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    return b && face >= 0 && face < b->m_F.Count() ? &b->m_F[face] : nullptr;
}

ON_3dPoint cornerPoint(const ON_Surface& s, int c)
{
    return s.PointAt((c & 1) ? s.Domain(0).Max() : s.Domain(0).Min(), (c & 2) ? s.Domain(1).Max() : s.Domain(1).Min());
}

}  // namespace

Prompt FlowAlongSrfCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Select) {
        p.text = "Select objects to flow. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    p.text = m_stage == Stage::Base ? "Base surface: click near a corner" : "Target surface: click near the matching corner";
    p.pickFaces = true;
    p.options = {{"Copy", m_copy ? "Yes" : "No"}, {"Rigid", m_rigid ? "Yes" : "No"}, {"Constrain", m_constrain ? "Yes" : "No"}};
    return p;
}

Step FlowAlongSrfCommand::start(CommandContext& ctx, const std::string&)
{
    m_objects = transformTargets(ctx.doc);
    m_stage = m_objects.empty() ? Stage::Select : Stage::Base;
    return cont(prompt());
}

Step FlowAlongSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) {
            m_objects = ctx.doc.selected();
            if (m_objects.empty()) return {Step::State::Cancelled, {}, {}};
            m_stage = Stage::Base;
            return cont(prompt());
        }
        return cont(prompt(), "Select objects in a viewport, then press Enter.");
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        bool* toggle = isOption(in.text, "copy") ? &m_copy : isOption(in.text, "rigid") ? &m_rigid : isOption(in.text, "constrain") ? &m_constrain : nullptr;
        if (!toggle) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        *toggle = !*toggle;
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Face || !in.object) return cont(prompt(), "Click a surface near one of its corners.");
    const ON_BrepFace* face = faceOf(ctx, in.object, in.part);
    if (!face || !face->SurfaceOf()) return cont(prompt(), "Click a surface near one of its corners.");
    const ON_3dPoint at = in.point.IsValid() ? in.point : face->SurfaceOf()->PointAt(face->Domain(0).Mid(), face->Domain(1).Mid());
    if (m_stage == Stage::Base) {
        m_baseObject = in.object;
        m_baseFace = in.part;
        m_baseCorner = SurfaceFlow::cornerNear(*face->SurfaceOf(), at);
        m_stage = Stage::Target;
        return cont(prompt());
    }
    if (ON_Brep::Cast(ctx.doc.find(in.object)->geometry.get())->m_F.Count() != 1)
        return cont(prompt(), "The target has to be a single surface: Explode the polysurface first.");
    const ON_BrepFace* base = faceOf(ctx, m_baseObject, m_baseFace);
    if (!base) return {Step::State::Cancelled, {}, {}};
    const SurfaceFlow flow(*base->SurfaceOf(), m_baseCorner, *face->SurfaceOf(), SurfaceFlow::cornerNear(*face->SurfaceOf(), at), m_constrain,
                           base->m_bRev, face->m_bRev);
    std::vector<ObjectId> copies;
    std::string problem;
    int added = 0;
    if (m_rigid) {
        for (ObjectId id : m_objects) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            const std::string p = applyTransform(ctx.doc, {id}, flow.rigid(o->geometry->BoundingBox().Center()), m_copy, copies);
            if (!p.empty()) problem = p;
        }
    } else {
        problem = applyMorph(ctx.doc, m_objects, flow.morph(), m_copy, copies, added);
    }
    if (m_copy) ctx.doc.setSelection(copies);
    std::string msg = added > 0 ? std::to_string(added) + " control points added to follow the shape." : "";
    if (!problem.empty()) msg += (msg.empty() ? "" : " ") + problem;
    return {Step::State::Done, {}, msg};
}

Preview FlowAlongSrfCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (m_stage != Stage::Target) return pv;
    if (const ON_BrepFace* base = faceOf(ctx, m_baseObject, m_baseFace))
        pv.markers.push_back(cornerPoint(*base->SurfaceOf(), m_baseCorner));  // the corner to match
    return pv;
}

}  // namespace dn
