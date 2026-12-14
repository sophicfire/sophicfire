// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DupCommands.h"
#include "core/commands/PickedParts.h"  // card 37E

#include <algorithm>

#include "core/DupEdge.h"

namespace dn {

namespace {

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}
// Adds the curves on the current layer and selects them.
Step finish(CommandContext& ctx, const std::vector<std::unique_ptr<ON_Curve>>& curves, const char* none)
{
    std::vector<ObjectId> ids;
    for (const auto& c : curves)
        if (ObjectId id = ctx.doc.add(*c, ctx.doc.currentLayer())) ids.push_back(id);
    if (ids.empty()) return {Step::State::Cancelled, {}, none};
    ctx.doc.setSelection(ids);
    return {Step::State::Done, {}, count(ids.size(), "curve", "curves") + " made."};
}
// Toggles (id, index) in the list.
void toggle(std::vector<std::pair<ObjectId, int>>& list, ObjectId id, int index)
{
    const auto key = std::make_pair(id, index);
    auto it = std::find(list.begin(), list.end(), key);
    if (it == list.end()) list.push_back(key);
    else list.erase(it);
}

}  // namespace

// ---- DupEdge

Step DupEdgeCommand::start(CommandContext& ctx, const std::string&)
{
    // Card 37E: edges picked before it (select_parts, Ctrl+Shift click) are its first edges.
    const std::vector<Input> picked = pickedPartInputs(ctx, true, true);
    ctx.doc.clearSelection();
    Prompt p;
    p.text = "Select edges to duplicate. Press Enter when done";
    p.pickEdges = true;
    for (const Input& in : picked) input(ctx, in);
    return {Step::State::Continue, p, picked.empty() ? std::string() : std::to_string(m_edges.size()) + " picked edge(s) taken; press Enter to duplicate them."};
}

Step DupEdgeCommand::input(CommandContext& ctx, const Input& in)
{
    Prompt p;
    p.text = "Select edges to duplicate. Press Enter when done";
    p.pickEdges = true;
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Edge) {
        if (in.object && brepOf(ctx, in.object)) toggle(m_edges, in.object, in.part);
        return {Step::State::Continue, p, {}};
    }
    if (in.kind == Input::Kind::Edges) {
        // A box: its edges are added (none dropped).
        for (const auto& [id, ei] : in.parts) {
            const auto key = std::make_pair(ObjectId(id), ei);
            if (brepOf(ctx, id) && std::find(m_edges.begin(), m_edges.end(), key) == m_edges.end()) m_edges.push_back(key);
        }
        return {Step::State::Continue, p, {}};
    }
    if (in.kind != Input::Kind::Enter) return {Step::State::Continue, p, "Click edges of surfaces, then press Enter."};
    if (m_edges.empty()) return {Step::State::Cancelled, {}, {}};
    std::vector<std::unique_ptr<ON_Curve>> curves;
    for (const auto& [id, ei] : m_edges)
        if (const ON_Brep* b = brepOf(ctx, id); b && ei >= 0 && ei < b->m_E.Count())
            if (ON_Curve* c = b->m_E[ei].DuplicateCurve()) curves.push_back(std::unique_ptr<ON_Curve>(c));
    return finish(ctx, curves, "No edges to duplicate.");
}

Preview DupEdgeCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    for (const auto& [id, ei] : m_edges)
        if (const ON_Brep* b = brepOf(ctx, id); b && ei >= 0 && ei < b->m_E.Count())
            if (ON_Curve* c = b->m_E[ei].DuplicateCurve()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c));
    pv.highlight = true;  // the chosen edges stand out
    return pv;
}

// ---- DupBorder

Step DupBorderCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return make(ctx);
    Prompt p;
    p.text = "Select surfaces and polysurfaces. Press Enter when done";
    p.selectObjects = true;
    return {Step::State::Continue, p, {}};
}

Step DupBorderCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter) {
        Prompt p;
        p.text = "Select surfaces and polysurfaces. Press Enter when done";
        p.selectObjects = true;
        return {Step::State::Continue, p, "Select objects in a viewport, then press Enter."};
    }
    return make(ctx);
}

Step DupBorderCommand::make(CommandContext& ctx)
{
    std::vector<std::unique_ptr<ON_Curve>> curves;
    for (ObjectId id : ctx.doc.selected())
        if (const ON_Brep* b = brepOf(ctx, id))
            for (auto& c : borderCurves(*b, ctx.doc.absoluteTolerance())) curves.push_back(std::move(c));
    return finish(ctx, curves, "No naked edges: closed solids have no border.");
}

// ---- DupFaceBorder

Step DupFaceBorderCommand::start(CommandContext& ctx, const std::string&)
{
    // Single surfaces chosen first: their one face each.
    for (ObjectId id : ctx.doc.selected())
        if (const ON_Brep* b = brepOf(ctx, id); b && b->m_F.Count() == 1) m_faces.push_back({id, 0});
    if (!m_faces.empty()) return make(ctx);
    ctx.doc.clearSelection();
    Prompt p;
    p.text = "Select faces. Press Enter when done";
    p.pickFaces = true;
    return {Step::State::Continue, p, {}};
}

Step DupFaceBorderCommand::input(CommandContext& ctx, const Input& in)
{
    Prompt p;
    p.text = "Select faces. Press Enter when done";
    p.pickFaces = true;
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Face) {
        if (in.object && brepOf(ctx, in.object)) toggle(m_faces, in.object, in.part);
        return {Step::State::Continue, p, {}};
    }
    if (in.kind != Input::Kind::Enter) return {Step::State::Continue, p, "Click faces of surfaces, then press Enter."};
    if (m_faces.empty()) return {Step::State::Cancelled, {}, {}};
    return make(ctx);
}

Step DupFaceBorderCommand::make(CommandContext& ctx)
{
    std::vector<std::unique_ptr<ON_Curve>> curves;
    for (const auto& [id, fi] : m_faces)
        if (const ON_Brep* b = brepOf(ctx, id))
            for (auto& c : faceBorderCurves(*b, fi, ctx.doc.absoluteTolerance())) curves.push_back(std::move(c));
    return finish(ctx, curves, "No face borders.");
}

Preview DupFaceBorderCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    for (const auto& [id, fi] : m_faces)
        if (const ON_Brep* b = brepOf(ctx, id))
            for (auto& c : faceBorderCurves(*b, fi, ctx.doc.absoluteTolerance())) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
    pv.highlight = true;
    return pv;
}

}  // namespace dn
