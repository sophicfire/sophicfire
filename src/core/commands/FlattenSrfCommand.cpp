// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FlattenSrfCommand.h"

#include <algorithm>
#include <cstdio>
#include <string>

#include "core/FlattenSrf.h"
#include "core/PointInput.h"

namespace dn {

namespace {

double s_spacing = 0;  // the last spacing used (0: none yet)

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

std::string number(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

}  // namespace

Prompt FlattenSrfCommand::prompt() const
{
    Prompt p;
    if (m_edges.size() < 2) {
        p.pickEdges = true;
        p.text = m_edges.empty() ? "Select a surface edge" : "Select another edge";
    } else
        p.text = "Spacing of the points along the edges <" + number(m_spacing) + ">";
    return p;
}

Step FlattenSrfCommand::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.clearSelection();
    return cont(prompt());
}

Step FlattenSrfCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_edges.size() < 2) {
        if (in.kind != Input::Kind::Edge) return cont(prompt(), "Click an edge of a surface.");
        const ON_Brep* b = brepOf(ctx, in.object);
        if (!b || in.part < 0 || in.part >= b->m_E.Count()) return cont(prompt(), "Click an edge of a surface.");
        if (b->m_E.Count() < 2)
            return cont(prompt(), "That surface has only one edge (its seam): FlattenSrf needs two edges of a strip. "
                                  "UnrollSrf or Squish lay out a closed surface.");
        const auto picked = std::make_pair(ObjectId(in.object), in.part);
        if (!m_edges.empty() && m_edges[0] == picked) return cont(prompt(), "Select two different edges.");
        m_edges.push_back(picked);
        if (m_edges.size() == 2) {
            const ON_Brep* a = brepOf(ctx, m_edges[0].first);
            m_spacing = s_spacing > 0 ? s_spacing : defaultFlattenSpacing(*a, m_edges[0].second, *b, m_edges[1].second);
        }
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Text) {
        const auto v = parseNumber(in.text);
        if (!v || !(*v > 0)) return cont(prompt(), "Type a spacing more than 0, or press Enter.");
        m_spacing = *v;
        return run(ctx);
    }
    if (in.kind == Input::Kind::Enter) return run(ctx);
    return cont(prompt(), "Type a spacing, or press Enter.");
}

Preview FlattenSrfCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    for (const auto& [id, ei] : m_edges)
        if (const ON_Brep* b = brepOf(ctx, id); b && ei >= 0 && ei < b->m_E.Count())
            if (ON_Curve* c = b->m_E[ei].DuplicateCurve()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c));
    pv.highlight = true;
    return pv;
}

Step FlattenSrfCommand::run(CommandContext& ctx)
{
    const Object* oa = ctx.doc.find(m_edges[0].first);
    const Object* ob = ctx.doc.find(m_edges[1].first);
    const ON_Brep* a = oa ? ON_Brep::Cast(oa->geometry.get()) : nullptr;
    const ON_Brep* b = ob ? ON_Brep::Cast(ob->geometry.get()) : nullptr;
    if (!a || !b) return {Step::State::Cancelled, {}, "The surfaces are gone."};
    const double tol = ctx.doc.absoluteTolerance();
    FlattenResult r = flattenEdges(*a, m_edges[0].second, *b, m_edges[1].second, m_spacing, tol);
    if (!r.outline) return {Step::State::Cancelled, {}, r.why};
    // Beside the objects, on the construction plane.
    const ON_Plane& cp = ctx.cplane;
    ON_BoundingBox all;
    for (const ON_Brep* br : {a, b}) {
        ON_3dPoint c[8];
        br->BoundingBox().GetCorners(c);
        for (const auto& p : c) {
            double x = 0, y = 0;
            cp.ClosestPointTo(p, &x, &y);
            all.Set(ON_3dPoint(x, y, 0), true);
        }
    }
    const ON_BoundingBox bb = r.outline->BoundingBox();
    const double gap = 0.1 * std::max(all.m_max.x - all.m_min.x, all.m_max.y - all.m_min.y);
    ON_Xform toPlane;
    toPlane.ChangeBasis(cp, ON_xy_plane);
    r.outline->Transform(toPlane * ON_Xform::TranslationTransformation(all.m_max.x + gap - bb.m_min.x, all.m_min.y - bb.m_min.y, 0));
    const ObjectId made = ctx.doc.add(*r.outline, oa->layer);
    ctx.doc.setSelection({made});
    s_spacing = m_spacing;
    char buf[300];
    std::snprintf(buf, sizeof buf, "Flattened 2 edges: %d samples, outline %.6g x %.6g.", r.samples, bb.m_max.x - bb.m_min.x,
                  bb.m_max.y - bb.m_min.y);
    std::string said = buf;
    if (r.acrossFace) {
        std::snprintf(buf, sizeof buf, " Across the strip the flat shape is shorter than the surface by at most %.2f %%.", 100 * r.across);
        said += buf;
        if (r.across > 0.01) said += " The surface is not developable there: UnrollSrf or Squish lay it out better.";
    } else
        said += " The edges are not opposite sides of one face: points were paired by length, so the outline is approximate.";
    return {Step::State::Done, {}, said};
}

}  // namespace dn
