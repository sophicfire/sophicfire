// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ShrinkSrfCommand.h"

#include "core/ShrinkSrf.h"

namespace dn {

namespace {

Prompt selecting()
{
    Prompt p;
    p.text = "Select surfaces and polysurfaces to shrink. Press Enter when done";
    p.selectObjects = true;
    return p;
}

}  // namespace

Step ShrinkSrfCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return run(ctx);
    return {Step::State::Continue, selecting(), {}};
}

Step ShrinkSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter) return {Step::State::Continue, selecting(), "Select surfaces, then press Enter."};
    return run(ctx);
}

Step ShrinkSrfCommand::run(CommandContext& ctx)
{
    int faces = 0, before = 0, after = 0, breps = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) continue;
        ++breps;
        ShrinkResult r = shrinkTrimmedFaces(*b, m_toEdge);
        if (!r.brep) continue;
        ctx.doc.replace(id, *r.brep);
        faces += r.faces, before += r.before, after += r.after;
    }
    if (!breps) return {Step::State::Cancelled, {}, "No surfaces selected."};
    if (!faces) return {Step::State::Cancelled, {}, "Nothing to shrink."};
    return {Step::State::Done, {},
            std::to_string(faces) + (faces == 1 ? " face shrunk" : " faces shrunk") + " (control points " + std::to_string(before) + " -> " +
                std::to_string(after) + ")."};
}

}  // namespace dn
