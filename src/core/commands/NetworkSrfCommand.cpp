// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "NetworkSrfCommand.h"

#include <cstdio>

#include "core/History.h"
#include "core/NetworkSrf.h"

namespace dn {

namespace {

// History (docs/commands/history.md): the surface again from the network's curves as they are now.
std::vector<std::unique_ptr<ON_Geometry>> networkAgain(const HistoryRecord&, const std::vector<const ON_Geometry*>& parents, double tol,
                                                       std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    std::vector<const ON_Curve*> cs;
    for (const ON_Geometry* g : parents)
        if (const auto* c = ON_Curve::Cast(g)) cs.push_back(c);
    if (cs.size() != parents.size()) {
        why = "a parent is no longer a curve";
        return out;
    }
    NetworkResult r = networkSurface(cs, tol);
    if (!r.brep) {
        why = r.why;
        return out;
    }
    out.push_back(std::move(r.brep));
    return out;
}

}  // namespace

Prompt NetworkSrfCommand::prompt() const
{
    Prompt p;
    p.text = "Select the network's curves (both directions). Press Enter when done";
    p.selectObjects = true;
    return p;
}

Step NetworkSrfCommand::start(CommandContext& ctx, const std::string&)
{
    if (ctx.doc.selected().size() >= 4) return make(ctx, ctx.doc.selected());
    return {Step::State::Continue, prompt(), {}};
}

Step NetworkSrfCommand::make(CommandContext& ctx, const std::vector<ObjectId>& ids)
{
    std::vector<ObjectId> used;
    std::vector<const ON_Curve*> curves;
    for (ObjectId id : ids)
        if (const Object* o = ctx.doc.find(id))
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
                used.push_back(id);
                curves.push_back(c);
            }
    if (curves.size() < 4) return {Step::State::Cancelled, {}, "A network needs at least four curves (two in each direction)."};
    NetworkResult r = networkSurface(curves, ctx.doc.absoluteTolerance());
    if (!r.brep) {
        // Show the curves that spoil it.
        std::vector<ObjectId> bad;
        for (size_t k : r.bad) bad.push_back(used[k]);
        ctx.doc.setSelection(bad);
        return {Step::State::Cancelled, {}, r.why + (bad.empty() ? "" : " The curves in question are selected.")};
    }
    const ObjectId id = ctx.doc.add(*r.brep);
    if (!id) return {Step::State::Cancelled, {}, "The surface is not valid."};
    ctx.doc.setSelection({id});
    HistoryRecord h;  // docs/commands/history.md
    h.command = "NetworkSrf";
    const std::string recorded = recordHistory(ctx.doc, {id}, used, h) ? " History recorded." : "";
    return {Step::State::Done, {}, "Surface made. The curves lie within " + lengthText(ctx.doc, r.deviation, 4) + " of it." + recorded};
}

Step NetworkSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) return make(ctx, ctx.doc.selected());
    return {Step::State::Continue, prompt(), "Select curves in a viewport, then press Enter."};
}

}  // namespace dn

DN_HISTORY("NetworkSrf", dn::networkAgain)
