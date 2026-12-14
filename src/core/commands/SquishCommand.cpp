// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SquishCommand.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

bool flattenable(const ON_Object* g) { return ON_Brep::Cast(g) || ON_Mesh::Cast(g); }
bool takenAlong(const ON_Object* g) { return ON_Curve::Cast(g) || ON_Point::Cast(g); }

}  // namespace

Prompt SquishCommand::prompt() const
{
    Prompt p;
    p.selectObjects = true;
    if (m_stage == Stage::Objects)
        p.text = m_mode == SquishMode::Squish ? "Select surfaces, polysurfaces or meshes to squish flat. Press Enter when done"
                                              : "Select surfaces and polysurfaces to smash flat. Press Enter when done";
    else
        p.text = "Select curves and points on them to take along. Press Enter when done (none: Enter)";
    return p;
}

Step SquishCommand::start(CommandContext& ctx, const std::string&)
{
    // Chosen beforehand: the objects, and (Squish) any curves and points among them to take along.
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id)) {
            const ON_Object* g = o->geometry.get();
            if (m_mode == SquishMode::Smash ? ON_Brep::Cast(g) != nullptr : flattenable(g)) m_objects.push_back(id);
            else if (m_mode == SquishMode::Squish && takenAlong(g)) m_along.push_back(id);
        }
    if (!m_objects.empty()) return run(ctx);
    m_along.clear();
    return cont(prompt());
}

Step SquishCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects, then press Enter.");
    if (m_stage == Stage::Objects) {
        bool brep = false;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id)) {
                const ON_Object* g = o->geometry.get();
                if (m_mode == SquishMode::Smash ? ON_Brep::Cast(g) != nullptr : flattenable(g)) {
                    m_objects.push_back(id);
                    brep = brep || ON_Brep::Cast(g);
                }
            }
        if (m_objects.empty()) return {Step::State::Cancelled, {}, "No surfaces selected."};
        // Smash, or meshes only: nothing to take along.
        if (m_mode == SquishMode::Smash || !brep) return run(ctx);
        m_stage = Stage::Along;
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && takenAlong(o->geometry.get())) m_along.push_back(id);
    return run(ctx);
}

Step SquishCommand::run(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    const ON_Plane& cp = ctx.cplane;
    std::vector<const ON_Curve*> curves;
    std::vector<ON_3dPoint> points;
    for (ObjectId id : m_along)
        if (const Object* o = ctx.doc.find(id)) {
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) curves.push_back(c);
            else if (const auto* p = ON_Point::Cast(o->geometry.get())) points.push_back(p->point);
        }
    // Everything chosen, measured in the construction plane: the flat ones go to its right, in a row.
    ON_BoundingBox all;
    for (ObjectId id : m_objects)
        if (const Object* o = ctx.doc.find(id)) {
            ON_3dPoint c[8];
            o->geometry->BoundingBox().GetCorners(c);
            for (const auto& p : c) {
                double x = 0, y = 0;
                cp.ClosestPointTo(p, &x, &y);
                all.Set(ON_3dPoint(x, y, 0), true);
            }
        }
    if (!all.IsValid()) return {Step::State::Cancelled, {}, "No surfaces selected."};
    const double gap = 0.1 * std::max(all.m_max.x - all.m_min.x, all.m_max.y - all.m_min.y);
    double x = all.m_max.x + gap;
    int faces = 0, meshes = 0, laidCurves = 0, laidPoints = 0, skippedCurves = 0, skippedPoints = 0, folded = 0;
    double before = 0, after = 0, longer = 0, shorter = 0, average = 0;
    int measured = 0;
    std::string why;
    std::vector<ObjectId> made;
    ON_Xform toPlane;
    toPlane.ChangeBasis(cp, ON_xy_plane);
    for (ObjectId id : m_objects) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        SquishResult r;
        if (const ON_Brep* b = ON_Brep::Cast(o->geometry.get())) r = squishBrep(*b, curves, points, m_mode, tol);
        else if (const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get())) r = squishMesh(*m, tol);
        if (r.faces.empty() && !r.mesh) {
            if (!r.why.empty()) why = r.why;
            continue;
        }
        ON_BoundingBox bb;
        for (const auto& f : r.faces) bb.Union(f->BoundingBox());
        if (r.mesh) bb.Union(r.mesh->BoundingBox());
        const ON_Xform move = toPlane * ON_Xform::TranslationTransformation(x - bb.m_min.x, all.m_min.y - bb.m_min.y, 0);
        for (auto& f : r.faces) {
            f->Transform(move);
            made.push_back(ctx.doc.add(*f, o->layer));
            ++faces;
        }
        if (r.mesh) {
            r.mesh->Transform(move);
            made.push_back(ctx.doc.add(*r.mesh, o->layer));
            ++meshes;
        }
        for (auto& c : r.curves) {
            c->Transform(move);
            made.push_back(ctx.doc.add(*c, o->layer));
            ++laidCurves;
        }
        for (ON_3dPoint p : r.points) {
            p.Transform(move);
            made.push_back(ctx.doc.add(ON_Point(p), o->layer));
            ++laidPoints;
        }
        skippedCurves = r.curvesSkipped, skippedPoints = r.pointsSkipped;  // the same ones tried on each: the last says
        before += r.areaBefore, after += r.areaAfter, folded += r.folded;
        longer = std::max(longer, r.longer), shorter = std::max(shorter, r.shorter), average += r.average, ++measured;
        x += (bb.m_max.x - bb.m_min.x) + gap;
    }
    if (made.empty()) return {Step::State::Cancelled, {}, why.empty() ? "Nothing could be pressed flat." : why};
    ctx.doc.setSelection(made);
    char buf[400];
    std::string what;
    if (faces) what = std::to_string(faces) + (faces == 1 ? " face" : " faces");
    if (meshes) what += std::string(what.empty() ? "" : " and ") + std::to_string(meshes) + (meshes == 1 ? " mesh" : " meshes");
    const double change = before > 0 ? 100 * (after - before) / before : 0;
    std::snprintf(buf, sizeof buf, "%s %s: area %.6g -> %.6g (%+.2f %%); edges longer by at most %.3g %%, shorter by at most %.3g %% (on average changed %.3g %%).",
                  m_mode == SquishMode::Squish ? "Squished" : "Smashed", what.c_str(), before, after, change, 100 * longer,
                  100 * shorter, 100 * average / std::max(1, measured));
    std::string said = buf;
    if (laidCurves || laidPoints)
        said += " " + std::to_string(laidCurves) + (laidCurves == 1 ? " curve" : " curves") + " and " + std::to_string(laidPoints) +
                (laidPoints == 1 ? " point" : " points") + " taken along.";
    if (skippedCurves || skippedPoints)
        said += " " + std::to_string(skippedCurves + skippedPoints) + ((skippedCurves + skippedPoints) == 1 ? " is" : " are") +
                " not on the surfaces: left out.";
    if (folded) said += " " + std::to_string(folded) + " small triangles of it turned over: the flat shape overlaps itself there.";
    if (longer > 0.1 || shorter > 0.1) said += " That is a lot of stretch: the flat shape is far from the surface's.";
    return {Step::State::Done, {}, said};
}

}  // namespace dn
