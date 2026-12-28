// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointsCommands.h"

#include "core/Cage.h"
#include "core/ControlPoints.h"
#include "core/DimPoints.h"
#include "core/MoveEdge.h"

namespace dn {

namespace {
Prompt selectPrompt()
{
    Prompt p;
    p.text = "Select curves or surfaces to show control points for. Press Enter when done";
    p.selectObjects = true;
    return p;
}
}  // namespace

Step PointsOnCommand::turnOn(CommandContext& ctx)
{
    size_t curves = 0, surfaces = 0, poly = 0, meshes = 0, clouds = 0, subds = 0, cages = 0, clips = 0, dims = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        if (ON_Curve::Cast(o->geometry.get())) {
            ctx.doc.setPointsOn(id, true);
            ++curves;
        } else if (ON_PointCloud::Cast(o->geometry.get())) {
            // A point cloud's points (docs/commands/toolbar_variants_1.md).
            ctx.doc.setPointsOn(id, true);
            ++clouds;
        } else if (ON_SubD::Cast(o->geometry.get())) {
            // A SubD's control net (docs/commands/subd_basics.md).
            ctx.doc.setPointsOn(id, true);
            ++subds;
        } else if (isCage(*o->geometry)) {
            // A cage's points (docs/commands/cage_edit.md; the user, 2026-11-14: the toolbar's points button skipped it).
            ctx.doc.setPointsOn(id, true);
            ++cages;
        } else if (ON_ClippingPlaneSurface::Cast(o->geometry.get())) {
            // A clipping plane's four corners (docs/commands/clipping_planes.md; the user, 2026-11-15).
            ctx.doc.setPointsOn(id, true);
            ++clips;
        } else if (const auto* a = ON_Annotation::Cast(o->geometry.get()); a && !dimensionPoints(*a).empty()) {
            // A dimension's points, line and number; a leader's points (docs/commands/dim_linear.md, section 8).
            ctx.doc.setPointsOn(id, true);
            ++dims;
        } else if (ON_Mesh::Cast(o->geometry.get())) {
            // A mesh's vertices, one per place (docs/commands/mesh_primitives.md, 修正 of 2026-11-13).
            ctx.doc.setPointsOn(id, true);
            ++meshes;
        } else if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
            if (b->m_F.Count() == 1) {
                ctx.doc.setPointsOn(id, true);
                ++surfaces;
            } else {
                // Batch 19 (docs/commands/points_on.md 第 13 节): a polysurface's faces' control points (a flat-faced
                // solid's corners, as SolidPtOn shows them).
                ctx.doc.setPointsOn(id, true);
                ++poly;
            }
        }
    }
    ctx.doc.clearSelection();  // with points on, you pick points next
    std::string msg;
    auto add = [&](const std::string& t) { msg += (msg.empty() ? "" : " ") + t; };
    auto many = [](size_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); };
    if (curves || surfaces || poly || meshes || clouds || subds || cages || clips || dims) {
        std::string what;
        if (curves) what = many(curves, "curve", "curves");
        if (surfaces) what += (what.empty() ? "" : " and ") + many(surfaces, "surface", "surfaces");
        if (poly) what += (what.empty() ? "" : " and ") + many(poly, "polysurface", "polysurfaces");
        if (meshes) what += (what.empty() ? "" : " and ") + many(meshes, "mesh", "meshes");
        if (clouds) what += (what.empty() ? "" : " and ") + many(clouds, "point cloud", "point clouds");
        if (subds) what += (what.empty() ? "" : " and ") + many(subds, "SubD object", "SubD objects");
        if (cages) what += (what.empty() ? "" : " and ") + many(cages, "cage", "cages");
        if (clips) what += (what.empty() ? "" : " and ") + many(clips, "clipping plane", "clipping planes");
        if (dims) what += (what.empty() ? "" : " and ") + many(dims, "dimension", "dimensions");
        add("Control points on for " + what + ".");
    }
    if (msg.empty()) msg = "No curves, surfaces or meshes selected.";
    return {Step::State::Done, {}, msg};
}

Step PointsOnCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return turnOn(ctx);
    return {Step::State::Continue, selectPrompt(), {}};
}

Step PointsOnCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return turnOn(ctx);
    }
    return {Step::State::Continue, selectPrompt(), "Select curves or surfaces in a viewport, then press Enter."};
}

Step SolidPtOnCommand::turnOn(CommandContext& ctx)
{
    size_t on = 0, other = 0;
    std::string why;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        std::string w;
        if (b && flatSolid(*b, ctx.doc.absoluteTolerance(), &w)) {
            ctx.doc.setPointsOn(id, true);
            ++on;
        } else {
            ++other;
            if (why.empty()) why = b ? w : "Only solids made of flat faces have corners to show.";
        }
    }
    ctx.doc.clearSelection();
    std::string msg;
    if (on) msg = "Corners on for " + std::to_string(on) + (on == 1 ? " solid." : " solids.");
    if (other) msg += std::string(msg.empty() ? "" : " ") + std::to_string(other) + (other == 1 ? " object" : " objects") + " skipped: " + why;
    return {Step::State::Done, {}, msg};
}

Step SolidPtOnCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return turnOn(ctx);
    Prompt p;
    p.text = "Select solids to show corners for. Press Enter when done";
    p.selectObjects = true;
    return {Step::State::Continue, p, {}};
}

Step SolidPtOnCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return turnOn(ctx);
    }
    Prompt p;
    p.text = "Select solids to show corners for. Press Enter when done";
    p.selectObjects = true;
    return {Step::State::Continue, p, "Select solids in a viewport, then press Enter."};
}

Step PointsOffCommand::start(CommandContext& ctx, const std::string&)
{
    const size_t n = ctx.doc.objectsWithPointsOn().size();  // card 39M2a: said, so the answer is not empty
    ctx.doc.allPointsOff();
    return {Step::State::Done, {}, n ? "Control points off on " + std::to_string(n) + (n == 1 ? " object." : " objects.")
                                     : std::string("No object had its control points on.")};
}

Step SelectPointLinesCommand::start(CommandContext& ctx, const std::string&)
{
    const auto chosen = ctx.doc.selectedPoints();
    if (chosen.empty()) return {Step::State::Done, {}, "Select a control point first."};
    int tips = 0;
    for (const auto& [id, idx] : chosen)
        if (const Object* o = ctx.doc.find(id))
            for (int k : controlPointsInLine(*o->geometry, idx, m_u, m_v, tips)) ctx.doc.selectPoint(id, k);
    std::string msg;
    if (tips) msg = "A point where a surface closes to a tip does not lie on one line; left as it is.";
    return {Step::State::Done, {}, msg};
}

}  // namespace dn
