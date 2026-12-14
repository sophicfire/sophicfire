// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MoveFaceCommand.h"
#include "core/commands/PickedParts.h"  // card 37E

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "core/MoveFace.h"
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

// A face's outer boundary as points (for showing the faces picked).
std::vector<ON_3dPoint> outline(const ON_Brep& b, int face)
{
    std::vector<ON_3dPoint> out;
    const ON_BrepLoop* loop = b.m_F[face].OuterLoop();
    if (!loop) return out;
    for (int t = 0; t < loop->TrimCount(); ++t)
        if (loop->Trim(t)->m_vi[0] >= 0) out.push_back(b.m_V[loop->Trim(t)->m_vi[0]].point);
    if (!out.empty()) out.push_back(out.front());
    return out;
}

// The first face's outward normal (a typed distance moves along it).
ON_3dVector normalOf(const ON_Brep& b, int face)
{
    return outwardNormal(b, face);  // a curved face's at its middle (batch 19)
}

}  // namespace

Prompt MoveFaceCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Faces:
        p.text = m_faces.empty() ? "Face to move" : "More faces of the same solid (a face again takes it out). Press Enter when done";
        p.pickFaces = true;
        break;
    case Stage::Boundary:
        p.text = "Boundary to move to (a surface, polysurface or solid). Press Enter when done";
        p.selectObjects = true;
        return p;
    case Stage::Base: p.text = "Point to move from"; break;
    case Stage::Target:
        p.text = "Point to move to (or a distance along the face's normal)";
        p.orthoFrom = m_base;
        p.dragThrough = m_base;
        break;
    }
    if (m_stage == Stage::Base || m_stage == Stage::Target) p.options = {{"Direction", m_free ? "Free" : "Normal"}};
    return p;
}

Step MoveFaceCommand::start(CommandContext& ctx, const std::string& args)
{
    m_toBoundary = lower(args).find("toboundary") != std::string::npos;
    // Card 37B: faces picked before the command (select_parts, Ctrl+Shift click) are its first faces, as if clicked.
    const auto picked = ctx.doc.faceParts();
    if (m_toBoundary || !picked.empty()) ctx.doc.clearSelection();
    Step last = cont(prompt());
    for (const auto& [id, f] : picked) {
        const ON_Brep* b = brepOf(ctx, id);
        const ON_3dPoint at = b && f >= 0 && f < b->m_F.Count() ? b->m_F[f].BoundingBox().Center() : ON_3dPoint::Origin;
        last = input(ctx, Input::pickedFace(id, f, at));
    }
    return last;
}

Step MoveFaceCommand::finishToBoundary(CommandContext& ctx, ObjectId boundary)
{
    const ON_Brep* b = brepOf(ctx, m_object);
    const ON_Brep* edge = brepOf(ctx, boundary);
    if (!b || !edge || boundary == m_object) return cont(prompt(), "Select a boundary other than the solid itself.");
    MoveFacesResult r = moveFacesToBoundary(*b, m_faces, *edge, ctx.doc.absoluteTolerance());
    ctx.doc.clearSelection();
    if (!r.brep) return {Step::State::Done, {}, r.why + " Nothing was changed."};
    ctx.doc.replace(m_object, *r.brep);
    return {Step::State::Done, {}, std::to_string(m_faces.size()) + (m_faces.size() == 1 ? " face moved to the boundary." : " faces moved to the boundary.")};
}

Step MoveFaceCommand::finish(CommandContext& ctx, const ON_3dVector& move)
{
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, {}};
    MoveFacesResult r = moveFaces(*b, m_faces, move, !m_free, ctx.doc.absoluteTolerance());
    // Batch 33C: Direction=Free refused for this solid (not bounded by planes) ends the command: another point would be
    // refused the same way (it stayed waiting at the same prompt).
    if (!r.brep && m_free) return {Step::State::Done, {}, r.why + " Nothing was changed."};
    if (!r.brep) return cont(prompt(), r.why);
    {
        PartHint hint;  // card 60A: the moved faces' names follow them
        for (int f : m_faces) hint.moved[f] = ON_Xform::TranslationTransformation(move);
        ctx.doc.notePartHint(m_object, hint);
    }
    ctx.doc.replace(m_object, *r.brep);
    return {Step::State::Done, {}, std::to_string(m_faces.size()) + (m_faces.size() == 1 ? " face moved." : " faces moved.")};
}

Step MoveFaceCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text && lower(in.text) == "direction") {
        m_free = !m_free;
        return cont(prompt());
    }
    switch (m_stage) {
    case Stage::Faces: {
        if (in.kind == Input::Kind::Enter) {
            if (m_faces.empty()) return {Step::State::Cancelled, {}, {}};
            m_stage = m_toBoundary ? Stage::Boundary : Stage::Base;
            return cont(prompt());
        }
        const ON_Brep* b = in.kind == Input::Kind::Face ? brepOf(ctx, in.object) : nullptr;
        if (!b || in.part < 0)
        return cont(prompt(), "Click a face of a solid to open it. (An open object's openings stay open by themselves: "
                              "select it and press Enter.)");
        if (m_object && in.object != m_object) return cont(prompt(), "The faces must be of the same solid.");
        if (!b->IsSolid()) return cont(prompt(), "MoveFace works on closed solids.");
        m_object = in.object;
        auto it = std::find(m_faces.begin(), m_faces.end(), in.part);
        if (it != m_faces.end()) m_faces.erase(it);
        else m_faces.push_back(in.part);
        if (m_faces.empty()) m_object = 0;
        return cont(prompt());
    }
    case Stage::Boundary: {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select the boundary in a viewport, then press Enter.");
        for (ObjectId id : ctx.doc.selected())
            if (id != m_object && brepOf(ctx, id)) return finishToBoundary(ctx, id);
        return {Step::State::Cancelled, {}, {}};
    }
    case Stage::Base:
    case Stage::Target: {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (m_stage == Stage::Target && in.kind == Input::Kind::Text) {
            // A number alone: that far along the first face's outward normal.
            char* end = nullptr;
            const double d = std::strtod(in.text.c_str(), &end);
            if (end != in.text.c_str() && *end == 0) {
                const ON_Brep* b = brepOf(ctx, m_object);
                if (b) return finish(ctx, normalOf(*b, m_faces[0]) * d);
            }
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Pick a point, or type one.");
        ctx.lastPoint = p;
        if (m_stage == Stage::Base) {
            m_base = *p;
            m_stage = Stage::Target;
            return cont(prompt());
        }
        return finish(ctx, *p - m_base);
    }
    }
    return cont(prompt());
}

Preview MoveFaceCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return pv;
    pv.highlight = true;
    if (m_stage != Stage::Target || !cursor.IsValid()) {
        for (int f : m_faces) pv.shapes.push_back(outline(*b, f));
        return pv;
    }
    // The solid as it would be: its edges.
    MoveFacesResult r = moveFaces(*b, m_faces, cursor - m_base, !m_free, ctx.doc.absoluteTolerance());
    if (!r.brep) {
        pv.readout = r.why;
        return pv;
    }
    for (int i = 0; i < r.brep->m_E.Count(); ++i)
        if (r.brep->m_E[i].m_edge_index >= 0)
            pv.shapes.push_back({r.brep->m_E[i].PointAtStart(), r.brep->m_E[i].PointAtEnd()});
    pv.markers = {m_base};
    return pv;
}

// ---------------------------------------------------------------- Shell

namespace {
double& shellThickness()
{
    static double t = 1;  // the last used, while the program runs
    return t;
}
}  // namespace

Prompt ShellCommand::prompt() const
{
    Prompt p;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", shellThickness());
    if (m_askThickness) {
        p.text = std::string("Wall thickness <") + buf + ">";
        return p;
    }
    p.text = m_faces.empty() ? "Faces to open (Enter with a solid selected and no face: a sealed hollow; an open one keeps its openings)"
                             : "More faces to open (a face again takes it out). Press Enter when done";
    p.pickFaces = true;
    p.options = {{"Thickness", buf}};
    return p;
}

Step ShellCommand::start(CommandContext& ctx, const std::string&)
{
    // Card 37E: faces to open picked before it (select_parts, Ctrl+Shift click) are taken as if clicked.
    Step last = cont(prompt());
    for (const Input& in : pickedPartInputs(ctx, false, false)) {
        last = input(ctx, in);
        if (last.state != Step::State::Continue) break;
    }
    return last;
}

Step ShellCommand::finish(CommandContext& ctx)
{
    // No face picked: the solid selected (before the command) is hollowed with no openings.
    if (!m_object)
        for (ObjectId id : ctx.doc.selected())
            if (brepOf(ctx, id)) {
                m_object = id;
                break;
            }
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, "Click a face of a solid first."};
    const bool wasOpen = !b->IsSolid();
    MoveFacesResult r = shellSolid(*b, m_faces, shellThickness(), ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(), r.why);
    {
        PartHint hint;  // card 60A: each face's inner twin is named after it
        hint.shell = shellThickness();
        ctx.doc.notePartHint(m_object, hint);
    }
    ctx.doc.replace(m_object, *r.brep);
    if (wasOpen) return {Step::State::Done, {}, "Shelled; its openings stay open."};
    if (m_faces.empty()) return {Step::State::Done, {}, "No openings: made a sealed hollow solid."};
    return {Step::State::Done, {}, "Shelled, " + std::to_string(m_faces.size()) + (m_faces.size() == 1 ? " opening." : " openings.")};
}

Step ShellCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_askThickness) {
        m_askThickness = false;
        if (in.kind == Input::Kind::Text) {
            char* end = nullptr;
            const double v = std::strtod(in.text.c_str(), &end);
            if (end == in.text.c_str() || !(v > 0)) return cont(prompt(), "Type a thickness more than 0.");
            shellThickness() = v;
        }
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text && lower(in.text) == "thickness") {
        m_askThickness = true;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        // A number typed while picking faces is the wall thickness (markup 20261111-232957: "2" typed was lost).
        char* end = nullptr;
        const double v = std::strtod(in.text.c_str(), &end);
        if (end != in.text.c_str() && *end == '\0' && v > 0) {
            shellThickness() = v;
            return cont(prompt(), "Wall thickness " + in.text + ".");
        }
    }
    if (in.kind == Input::Kind::Enter) return finish(ctx);
    const ON_Brep* b = in.kind == Input::Kind::Face ? brepOf(ctx, in.object) : nullptr;
    if (!b || in.part < 0) return cont(prompt(), "Click a face of a solid.");
    if (m_object && in.object != m_object) return cont(prompt(), "The faces must be of the same solid.");
    m_object = in.object;  // an open one too: its flat openings stay open (docs/commands/shell_curved.md)
    auto it = std::find(m_faces.begin(), m_faces.end(), in.part);
    if (it != m_faces.end()) m_faces.erase(it);
    else m_faces.push_back(in.part);
    return cont(prompt());
}

Preview ShellCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return pv;
    pv.highlight = true;
    for (int f : m_faces) pv.shapes.push_back(outline(*b, f));
    return pv;
}

}  // namespace dn
