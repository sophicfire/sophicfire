// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "EdgeSrfCommand.h"

#include "core/EdgeSrf.h"
#include "core/History.h"

namespace dn {

namespace {

Prompt selectPrompt()
{
    Prompt p;
    p.text = "Select 2, 3 or 4 edge curves. Press Enter when done";
    p.selectObjects = true;
    return p;
}

std::vector<const ON_Curve*> selectedCurves(const CommandContext& ctx, std::vector<ObjectId>* ids = nullptr)
{
    std::vector<const ON_Curve*> out;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id))
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
                out.push_back(c);
                if (ids) ids->push_back(id);
            }
    return out;
}

// History (docs/commands/history.md): the surface again from its edge curves as they are now.
std::vector<std::unique_ptr<ON_Geometry>> edgeSrfAgain(const HistoryRecord&, const std::vector<const ON_Geometry*>& parents, double tol,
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
    EdgeSrfResult r = edgeSurface(cs, tol);
    if (!r.brep) {
        why = r.error;
        return out;
    }
    out.push_back(std::move(r.brep));
    return out;
}

}  // namespace

Step EdgeSrfCommand::start(CommandContext& ctx, const std::string&)
{
    const auto cs = selectedCurves(ctx);
    if (cs.size() >= 2 && cs.size() <= 4) return make(ctx);
    return {Step::State::Continue, selectPrompt(), {}};
}

Step EdgeSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter) return {Step::State::Continue, selectPrompt(), "Select curves in a viewport, then press Enter."};
    if (selectedCurves(ctx).empty()) return {Step::State::Cancelled, {}, {}};
    return make(ctx);
}

Step EdgeSrfCommand::make(CommandContext& ctx)
{
    std::vector<ObjectId> ids;
    const auto cs = selectedCurves(ctx, &ids);
    if (cs.size() < 2 || cs.size() > 4) return {Step::State::Continue, selectPrompt(), "Select 2, 3 or 4 curves."};
    EdgeSrfResult r = edgeSurface(cs, ctx.doc.absoluteTolerance());
    if (!r.brep) return {Step::State::Continue, selectPrompt(), r.error};
    const ObjectId id = ctx.doc.add(*r.brep);
    if (!id) return {Step::State::Cancelled, {}, "The surface came out invalid."};
    HistoryRecord h;  // docs/commands/history.md
    h.command = "EdgeSrf";
    return {Step::State::Done, {}, recordHistory(ctx.doc, {id}, ids, h) ? "History recorded." : ""};
}

}  // namespace dn

DN_HISTORY("EdgeSrf", dn::edgeSrfAgain)
