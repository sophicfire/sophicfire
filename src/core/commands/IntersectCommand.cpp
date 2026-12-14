// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "IntersectCommand.h"

#include "core/CurveMath.h"
#include "core/MoreIntersect.h"
#include "core/SurfaceIntersect.h"

#include <algorithm>

namespace dn {

namespace {

Prompt selectPrompt()
{
    Prompt p;
    p.text = "Select objects to intersect. Press Enter when done";
    p.selectObjects = true;
    return p;
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

Step IntersectCommand::start(CommandContext& ctx, const std::string&)
{
    if (ctx.doc.selected().size() >= 2) return run(ctx);
    return {Step::State::Continue, selectPrompt(), {}};
}

Step IntersectCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        if (ctx.doc.selected().size() < 2) return {Step::State::Continue, selectPrompt(), "Select at least two objects."};
        return run(ctx);
    }
    return {Step::State::Continue, selectPrompt(), "Select objects in a viewport, then press Enter."};
}

Step IntersectCommand::run(CommandContext& ctx)
{
    // Every pair of the selected curves, surfaces, polysurfaces and meshes (docs/commands/draw_partials_finish.md adds
    // meshes, and the points where curves meet as point objects).
    const double tol = ctx.doc.absoluteTolerance();
    std::vector<const ON_Geometry*> geo;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const ON_Geometry* g = o->geometry.get();
        if (ON_Brep::Cast(g) || ON_Curve::Cast(g) || ON_Mesh::Cast(g)) geo.push_back(g);
    }
    std::vector<std::unique_ptr<ON_Curve>> made;
    std::vector<ON_3dPoint> points;
    bool tangent = false;
    for (size_t i = 0; i < geo.size(); ++i)
        for (size_t j = i + 1; j < geo.size(); ++j) {
            ObjectHits h = intersectObjects(*geo[i], *geo[j], tol);
            tangent = tangent || !h.warning.empty();
            for (auto& c : h.curves) made.push_back(std::move(c));
            for (const ON_3dPoint& p : h.points)
                if (std::none_of(points.begin(), points.end(), [&](const ON_3dPoint& q) { return q.DistanceTo(p) <= tol; }))
                    points.push_back(p);
        }

    std::vector<ObjectId> ids;
    for (const auto& c : made)
        if (ObjectId id = ctx.doc.add(*c, ctx.doc.currentLayer())) ids.push_back(id);
    size_t pointObjects = 0;
    for (const ON_3dPoint& p : points)
        if (ObjectId id = ctx.doc.add(ON_Point(p), ctx.doc.currentLayer())) ids.push_back(id), ++pointObjects;
    if (!ids.empty()) {
        ctx.doc.clearSelection();
        ctx.doc.selectBatch(ids);
    }
    std::string msg;
    if (!made.empty()) msg = count(made.size(), "intersection curve", "intersection curves") + " made.";
    if (pointObjects) msg += (msg.empty() ? "" : " ") + count(pointObjects, "intersection point", "intersection points") + " made.";
    if (msg.empty()) msg = "No intersections.";
    if (tangent) msg += " Some surfaces touch tangentially; that part could not be traced reliably.";
    return {Step::State::Done, {}, msg};
}

}  // namespace dn
