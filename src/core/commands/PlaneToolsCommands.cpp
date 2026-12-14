// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PlaneToolsCommands.h"

#include <cstdio>

#include "core/PlaneTools.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

ON_BoundingBox selectionBox(const CommandContext& ctx)
{
    ON_BoundingBox box;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id)) o->geometry->GetBoundingBox(box, true);
    return box;
}

}  // namespace

// ---- CutPlane

Prompt CutPlaneCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Select) {
        p.text = "Select objects for the cutting plane. Press Enter when done";
        p.selectObjects = true;
    } else if (m_stage == Stage::Start) {
        p.text = "Start of the cutting line";
    } else {
        p.text = "End of the cutting line";
        p.orthoFrom = m_start;
    }
    return p;
}

Step CutPlaneCommand::start(CommandContext& ctx, const std::string&)
{
    m_box = selectionBox(ctx);
    if (m_box.IsValid()) m_stage = Stage::Start;
    return cont(prompt());
}

Step CutPlaneCommand::input(CommandContext& ctx, const Input& typed)
{
    // Typed coordinates for the line are points.
    Input in = typed;
    if (m_stage != Stage::Select && in.kind == Input::Kind::Text)
        if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) in = Input::picked(*p);
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects, then press Enter.");
        m_box = selectionBox(ctx);
        if (!m_box.IsValid()) return {Step::State::Cancelled, {}, "Select the objects to cut first: they set the plane's size."};
        m_stage = Stage::Start;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Point) return cont(prompt(), "Click a point.");
    if (m_stage == Stage::Start) {
        m_start = in.point;
        ctx.lastPoint = m_start;
        m_stage = Stage::End;
        return cont(prompt());
    }
    std::string why;
    auto b = cutPlane(m_box, m_start, in.point, ctx.cplane, why);
    if (!b) return cont(prompt(), why);
    ctx.doc.setSelection({ctx.doc.add(*b)});
    return {Step::State::Done, {}, "Cutting plane made."};
}

Preview CutPlaneCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage != Stage::End || !cursor.IsValid()) return pv;
    pv.markers = {m_start};
    pv.guides.push_back({m_start, cursor});
    std::string why;
    if (auto b = cutPlane(m_box, m_start, cursor, ctx.cplane, why)) {
        for (int e = 0; e < b->m_E.Count(); ++e) pv.curves.push_back(std::shared_ptr<const ON_Curve>(b->m_E[e].DuplicateCurve()));
        pv.highlight = true;
    }
    return pv;
}

// ---- PlaneThroughPt

Step PlaneThroughPtCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) return run(ctx);
    Prompt p;
    p.text = "Select points, point clouds, curves or meshes for the plane. Press Enter when done";
    p.selectObjects = true;
    return cont(p);
}

Step PlaneThroughPtCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind != Input::Kind::Enter) {
        Prompt p;
        p.text = "Select points, point clouds, curves or meshes for the plane. Press Enter when done";
        p.selectObjects = true;
        return cont(p, "Select objects, then press Enter.");
    }
    return run(ctx);
}

Step PlaneThroughPtCommand::run(CommandContext& ctx)
{
    std::vector<ON_3dPoint> pts;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const ON_Geometry* g = o->geometry.get();
        if (const auto* p = ON_Point::Cast(g)) pts.push_back(p->point);
        else if (const auto* pc = ON_PointCloud::Cast(g))
            for (int i = 0; i < pc->m_P.Count(); ++i) pts.push_back(pc->m_P[i]);
        else if (const auto* m = ON_Mesh::Cast(g))
            for (int i = 0; i < m->VertexCount(); ++i) pts.push_back(ON_3dPoint(m->m_V[i]));
        else if (const auto* c = ON_Curve::Cast(g)) {
            ON_NurbsCurve n;
            if (c->GetNurbForm(n)) {
                const int count = n.IsPeriodic() ? n.CVCount() - n.Degree() : n.CVCount() - (c->IsClosed() ? 1 : 0);
                for (int i = 0; i < count; ++i) {
                    ON_3dPoint p;
                    n.GetCV(i, p);
                    pts.push_back(p);
                }
            }
        }
    }
    if (pts.empty()) return {Step::State::Cancelled, {}, "No points, point clouds, curves or meshes selected."};
    PlaneFit f = planeThroughPoints(pts, ctx.cplane.zaxis);
    if (!f.brep) return {Step::State::Cancelled, {}, f.why};
    ctx.doc.setSelection({ctx.doc.add(*f.brep)});
    char buf[160];
    std::snprintf(buf, sizeof buf, "Plane through %d points: farthest %.3g off it (average %.3g).", f.count, f.farthest, f.average);
    return {Step::State::Done, {}, buf};
}

}  // namespace dn
