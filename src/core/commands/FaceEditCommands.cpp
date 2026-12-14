// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FaceEditCommands.h"
#include "core/commands/PickedParts.h"  // card 37E

#include <algorithm>

#include "core/FaceEdit.h"
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

const char* FaceEditCommand::name() const
{
    switch (m_kind) {
    case Kind::DeleteFaces: return "DeleteFaces";
    case Kind::UnjoinEdge: return "UnjoinEdge";
    case Kind::MergeTwo: return "MergeCoplanarFace";
    case Kind::SplitFace: return "SplitFace";
    }
    return "";
}

Prompt FaceEditCommand::prompt() const
{
    Prompt p;
    switch (m_kind) {
    case Kind::DeleteFaces:
        p.text = m_parts.empty() ? "Faces to delete (click, or drag a box)"
                                 : "More faces of the same object (a face again takes it out). Press Enter when done";
        p.pickFaces = true;
        break;
    case Kind::UnjoinEdge:
        p.text = m_parts.empty() ? "Edges to unjoin (click, or drag a box)"
                                 : "More edges of the same object (an edge again takes it out). Press Enter when done";
        p.pickEdges = true;
        break;
    case Kind::MergeTwo:
        p.text = m_parts.empty() ? "First face to merge" : "Second face, next to it in the same plane";
        p.pickFaces = true;
        break;
    case Kind::SplitFace:
        if (m_parts.empty()) {
            p.text = "Planar face to split";
            p.pickFaces = true;
        } else {
            p.text = m_points.empty() ? "Start of the splitting line, on the face" : "End of the splitting line, on the face";
            if (!m_points.empty()) p.orthoFrom = m_points[0];
            // The points on the face itself (where it is under the cursor in any view), not on the construction plane.
            p.hoverFace = std::make_pair(std::uint64_t(m_object), m_parts[0]);
        }
        break;
    }
    return p;
}

Step FaceEditCommand::start(CommandContext& ctx, const std::string&)
{
    // Card 37E: faces (edges for UnjoinEdge) picked before it (select_parts, Ctrl+Shift click) are taken as if clicked.
    const bool edges = m_kind == Kind::UnjoinEdge;
    const bool box = m_kind == Kind::UnjoinEdge || m_kind == Kind::DeleteFaces;
    const std::size_t most = m_kind == Kind::MergeTwo ? 2 : m_kind == Kind::SplitFace ? 1 : std::numeric_limits<std::size_t>::max();
    Step last = cont(prompt());
    for (const Input& in : pickedPartInputs(ctx, edges, box, most)) {
        last = input(ctx, in);
        if (last.state != Step::State::Continue) break;
    }
    return last;
}

Step FaceEditCommand::apply(CommandContext& ctx)
{
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, {}};
    const double tol = ctx.doc.absoluteTolerance();
    FaceEditResult r;
    switch (m_kind) {
    case Kind::DeleteFaces: r = deleteFaces(*b, m_parts); break;
    case Kind::UnjoinEdge: r = unjoinEdges(*b, m_parts, tol); break;
    case Kind::MergeTwo: r = mergeTwoFaces(*b, m_parts[0], m_parts[1], tol); break;
    case Kind::SplitFace: r = splitPlanarFace(*b, m_parts[0], m_points[0], m_points[1], tol); break;
    }
    if (r.breps.empty()) {
        // Start again from picking (the object is as it was).
        m_parts.clear();
        m_points.clear();
        m_object = 0;
        return cont(prompt(), r.why);
    }
    const Object* o = ctx.doc.find(m_object);
    const int layer = o ? o->layer : ctx.doc.currentLayer();
    ctx.doc.replace(m_object, *r.breps[0]);
    for (size_t i = 1; i < r.breps.size(); ++i) ctx.doc.add(*r.breps[i], layer);
    std::string msg;
    switch (m_kind) {
    case Kind::DeleteFaces: msg = std::to_string(m_parts.size()) + (m_parts.size() == 1 ? " face deleted." : " faces deleted."); break;
    case Kind::UnjoinEdge:
        msg = std::to_string(m_parts.size()) + (m_parts.size() == 1 ? " edge unjoined." : " edges unjoined.");
        if (r.breps.size() > 1) msg += " The object came apart into " + std::to_string(r.breps.size()) + " pieces.";
        break;
    case Kind::MergeTwo: msg = "Faces merged."; break;
    case Kind::SplitFace: msg = "Face split in two."; break;
    }
    return {Step::State::Done, {}, msg};
}

Step FaceEditCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    const bool picking = m_kind != Kind::SplitFace || m_parts.empty();
    if (picking) {
        if (in.kind == Input::Kind::Enter) {
            if (m_parts.empty()) return {Step::State::Cancelled, {}, {}};
            if (m_kind == Kind::DeleteFaces || m_kind == Kind::UnjoinEdge) return apply(ctx);
            return cont(prompt(), m_kind == Kind::MergeTwo ? "Pick the second face." : std::string());
        }
        // A box (DeleteFaces: faces, UnjoinEdge: edges): what it takes in is added, from one object only.
        if ((m_kind == Kind::DeleteFaces && in.kind == Input::Kind::Faces) || (m_kind == Kind::UnjoinEdge && in.kind == Input::Kind::Edges)) {
            int added = 0;
            bool others = false;
            for (const auto& [id, part] : in.parts) {
                const ON_Brep* b = brepOf(ctx, id);
                if (!b) continue;
                if (m_object && ObjectId(id) != m_object) {
                    others = true;
                    continue;
                }
                m_object = id;
                if (std::find(m_parts.begin(), m_parts.end(), part) == m_parts.end()) {
                    m_parts.push_back(part);
                    ++added;
                }
            }
            std::string msg;
            if (!added) msg = m_kind == Kind::DeleteFaces ? "The box took in no faces." : "The box took in no edges.";
            if (others) msg += std::string(msg.empty() ? "" : " ") + "Only parts of one object are taken; the others were left.";
            return cont(prompt(), msg);
        }
        const bool wantEdge = m_kind == Kind::UnjoinEdge;
        const bool right = wantEdge ? in.kind == Input::Kind::Edge : in.kind == Input::Kind::Face;
        const ON_Brep* b = right ? brepOf(ctx, in.object) : nullptr;
        if (!b || in.part < 0) return cont(prompt(), wantEdge ? "Click an edge of a surface or polysurface." : "Click a face.");
        if (m_object && in.object != m_object) return cont(prompt(), "Pick from the same object.");
        m_object = in.object;
        auto it = std::find(m_parts.begin(), m_parts.end(), in.part);
        if (it != m_parts.end()) {
            m_parts.erase(it);
            if (m_parts.empty()) m_object = 0;
            return cont(prompt());
        }
        m_parts.push_back(in.part);
        if (m_kind == Kind::MergeTwo && m_parts.size() == 2) return apply(ctx);
        return cont(prompt());
    }
    // SplitFace: the two points.
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) return cont(prompt(), "Pick a point.");
    ctx.lastPoint = p;
    m_points.push_back(*p);
    if (m_points.size() == 2) return apply(ctx);
    return cont(prompt());
}

Preview FaceEditCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return pv;
    pv.highlight = true;
    if (m_kind == Kind::UnjoinEdge) {
        for (int e : m_parts)
            if (e >= 0 && e < b->m_E.Count())
                pv.curves.push_back(std::shared_ptr<const ON_Curve>(b->m_E[e].DuplicateCurve()));
        return pv;
    }
    for (int f : m_parts)
        if (f >= 0 && f < b->m_F.Count())
            if (std::unique_ptr<ON_Brep> one(b->DuplicateFace(f, false)); one)
                for (auto& piece : wireframe(*one)) pv.shapes.push_back(std::move(piece));
    if (m_kind == Kind::SplitFace && m_points.size() == 1 && cursor.IsValid()) {
        pv.guides = {{m_points[0], cursor}};
        pv.markers = {m_points[0]};
    }
    return pv;
}

}  // namespace dn
