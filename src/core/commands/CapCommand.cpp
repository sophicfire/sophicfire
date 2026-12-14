// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CapCommand.h"

#include "core/SolidOrientation.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

Prompt selectPrompt()
{
    Prompt p;
    p.text = "Select surfaces or polysurfaces to cap. Press Enter when done";
    p.selectObjects = true;
    return p;
}

std::string count(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

Step CapCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return run(ctx);
    return {Step::State::Continue, selectPrompt(), {}};
}

Step CapCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return run(ctx);
    }
    return {Step::State::Continue, selectPrompt(), "Select surfaces in a viewport, then press Enter."};
}

Step CapCommand::run(CommandContext& ctx)
{
    int surfaces = 0, capped = 0, nonPlanar = 0, openings = 0, solids = 0, combined = 0;
    std::vector<SolidOrientation> oriented;  // card 35L-B: each solid made, turned outward when it came out inward
    bool curves = false;
    std::vector<ObjectId> ids;
    std::vector<const ON_Brep*> breps;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
            ids.push_back(id);
            breps.push_back(b);
        } else {
            curves = curves || ON_Curve::Cast(o->geometry.get());
        }
    }
    surfaces = int(ids.size());
    // Objects whose openings nest in one plane are capped together, as one object (the first keeps its
    // identity; the others become part of it).
    for (const std::vector<size_t>& group : capGroups(breps, ctx.doc.absoluteTolerance())) {
        ON_Brep together(*breps[group[0]]);
        for (size_t k = 1; k < group.size(); ++k) together.Append(*breps[group[k]]);
        CapResult r = capPlanarHoles(together, ctx.doc.absoluteTolerance());
        openings += r.openings;
        nonPlanar += r.nonPlanar;
        if (!r.brep) continue;
        capped += r.capped;
        if (r.brep->IsSolid()) ++solids;
        oriented.push_back(orientSolidOutward(*r.brep));
        const ObjectId keep = ids[group[0]];
        ctx.doc.replace(keep, *r.brep);
        for (size_t k = 1; k < group.size(); ++k) ctx.doc.remove(ids[group[k]]);
        if (group.size() > 1) combined += int(group.size());
    }
    if (!surfaces) return {Step::State::Done, {}, curves ? "Cap works on surfaces and polysurfaces, not curves." : "No surfaces selected."};
    if (!openings) return {Step::State::Done, {}, "No openings to cap."};
    std::string msg = capped ? count(capped, "opening", "openings") + " capped." : "No openings capped.";
    if (solids) msg += " " + count(solids, "solid", "solids") + " made." + orientationNote(oriented);
    if (combined) msg += " " + count(combined, "object was", "objects were") + " joined where their openings nest.";
    if (nonPlanar) msg += " " + count(nonPlanar, "opening is", "openings are") + " not planar.";
    const int left = openings - capped - nonPlanar;
    if (left > 0) msg += " " + count(left, "opening", "openings") + " left open.";
    return {Step::State::Done, {}, msg};
}

}  // namespace dn
