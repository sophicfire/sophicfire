// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MergeFacesCommand.h"

#include "core/MergeFaces.h"

namespace dn {

namespace {
Prompt selectPrompt()
{
    Prompt p;
    p.text = "Select polysurfaces or solids to merge coplanar faces in. Press Enter when done";
    p.selectObjects = true;
    return p;
}
}  // namespace

Step MergeAllCoplanarFacesCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return run(ctx);
    return {Step::State::Continue, selectPrompt(), {}};
}

Step MergeAllCoplanarFacesCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return run(ctx);
    }
    return {Step::State::Continue, selectPrompt(), "Select objects in a viewport, then press Enter."};
}

Step MergeAllCoplanarFacesCommand::run(CommandContext& ctx)
{
    int merged = 0, failed = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b || b->m_F.Count() < 2) continue;
        MergeFacesResult r = mergeCoplanarFaces(*b, ctx.doc.absoluteTolerance());
        if (r.merged > 0 && !r.brep) {
            ++failed;
            continue;
        }
        if (!r.brep) continue;
        if (ctx.doc.replace(id, *r.brep)) merged += r.merged;
    }
    std::string msg;
    if (merged > 0) msg = std::to_string(merged) + (merged == 1 ? " face merged." : " faces merged.");
    else msg = "No coplanar faces to merge.";
    if (failed) msg += " " + std::to_string(failed) + (failed == 1 ? " object" : " objects") + " could not be merged.";
    return {Step::State::Done, {}, msg};
}

}  // namespace dn
