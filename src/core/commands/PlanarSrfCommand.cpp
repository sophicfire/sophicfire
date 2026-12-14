// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PlanarSrfCommand.h"

#include "core/History.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

Prompt selectPrompt()
{
    Prompt p;
    p.text = "Select planar curves to make surfaces from. Press Enter when done";
    p.selectObjects = true;
    return p;
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// History (docs/commands/history.md): the flat surfaces again from the curves as they are now, in the order made.
std::vector<std::unique_ptr<ON_Geometry>> planarAgain(const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents, double tol,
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
    PlanarSurfaces p = planarSurfaces(cs, r.point("up") - ON_3dPoint::Origin, tol);
    if (p.breps.empty()) why = p.nonPlanar ? "a curve is no longer planar" : "no closed planar outline";
    for (auto& b : p.breps) out.push_back(std::move(b));
    return out;
}

}  // namespace

Step PlanarSrfCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return run(ctx);
    return {Step::State::Continue, selectPrompt(), {}};
}

Step PlanarSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return run(ctx);
    }
    return {Step::State::Continue, selectPrompt(), "Select curves in a viewport, then press Enter."};
}

Step PlanarSrfCommand::run(CommandContext& ctx)
{
    std::vector<ObjectId> ids;
    std::vector<const ON_Curve*> curves;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id))
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
                ids.push_back(id);
                curves.push_back(c);
            }
    if (curves.empty()) return {Step::State::Done, {}, "No curves selected."};

    PlanarSurfaces r = planarSurfaces(curves, ctx.cplane.zaxis, ctx.doc.absoluteTolerance());
    std::vector<ObjectId> made;
    for (size_t k = 0; k < r.breps.size(); ++k) {
        const Object* src = ctx.doc.find(ids[r.outer[k]]);  // the surface takes its outer curve's direction
        const ON_Plane frame = src->frame;
        made.push_back(ctx.doc.add(*r.breps[k], src->layer, &frame));
    }
    ctx.doc.setSelection({});

    std::string msg = r.breps.empty() ? "No surfaces made." : count(r.breps.size(), "surface", "surfaces") + " made.";
    HistoryRecord h;  // docs/commands/history.md
    h.command = "PlanarSrf";
    h.points["up"] = ON_3dPoint::Origin + ctx.cplane.zaxis;
    if (!made.empty() && recordHistory(ctx.doc, made, ids, h)) msg += " History recorded.";
    if (r.open) msg += " " + count(r.open, "curve is", "curves are") + " not closed and do not close up with others.";
    if (r.nonPlanar) msg += " " + count(r.nonPlanar, "curve is", "curves are") + " not planar.";
    if (r.selfCrossing) msg += " " + count(r.selfCrossing, "curve crosses itself", "curves cross themselves") + ".";
    if (!r.crossing.empty())  // N-G2: a hole over the outline's edge is no hole
        msg += " " + count(r.crossing.size(), "curve crosses another curve", "curves cross other curves") +
               ": a surface of its own, not a hole (cut a notch with CurveBoolean first).";
    return {Step::State::Done, {}, msg};
}

}  // namespace dn

DN_HISTORY("PlanarSrf", dn::planarAgain)
