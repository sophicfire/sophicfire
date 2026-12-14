// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MoveEdgeCommand.h"
#include "core/commands/PickedParts.h"  // card 37E

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>

#include "core/FilletDrag.h"
#include "core/MoveEdge.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

Prompt MoveEdgeCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Edges:
        p.text = m_edges.empty() ? "Edges to move (click, or drag a box)" : "More edges of the same solid (an edge again takes it out). Press Enter when done";
        p.pickEdges = true;
        break;
    case Stage::Base:
        p.text = m_arrows.empty() ? "Point to move from" : "Point to move from, or drag an arrow";
        for (size_t i = 0; i < m_arrows.size(); ++i) {
            const Arrow& a = m_arrows[i];
            const double off = int(i) == m_dragArrow ? m_dragged : 0;
            p.moreHandles.push_back({a.base + off * a.dir, a.base + (off + m_arrowLength) * a.dir, a.dir, {std::uint64_t(m_object)}});
        }
        break;
    case Stage::Target:
        p.text = "Point to move to";
        p.orthoFrom = m_base;
        p.dragThrough = m_base;
        break;
    }
    return p;
}

Step MoveEdgeCommand::start(CommandContext& ctx, const std::string&)
{
    // Card 37E: edges picked before it (select_parts, Ctrl+Shift click) are taken as if clicked.
    Step last = cont(prompt());
    for (const Input& in : pickedPartInputs(ctx, true, true)) {
        last = input(ctx, in);
        if (last.state != Step::State::Continue) break;
    }
    return last;
}

void MoveEdgeCommand::makeArrows(const CommandContext& ctx)
{
    m_arrows.clear();
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b || m_edges.empty()) return;
    const int ei = m_edges.back();
    if (ei < 0 || ei >= b->m_E.Count()) return;
    const EdgeHandle h = edgeHandle(*b, ei);
    if (!h.valid()) return;
    const ON_BrepEdge& e = b->m_E[ei];
    // Long enough to grab, short against the solid: a quarter of the edge, at most a tenth of the solid's size.
    const double size = b->BoundingBox().Diagonal().Length();
    m_arrowLength = std::max(std::min(0.25 * e.PointAtStart().DistanceTo(e.PointAtEnd()), 0.1 * size), 0.02 * size);
    ON_3dVector out = h.convex ? -h.dir : h.dir;
    if (out.Unitize()) m_arrows.push_back({h.base, out});
    ON_3dPoint at;
    ON_3dVector in[2];
    if (edgeFaceDirections(*b, ei, 0.5, at, in))
        for (ON_3dVector d : in)
            if (d.Unitize()) m_arrows.push_back({at, d});
}

Step MoveEdgeCommand::finish(CommandContext& ctx, const ON_3dVector& move)
{
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, {}};
    MoveEdgesResult r = moveEdges(*b, m_edges, move, ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(), r.why);
    ctx.doc.replace(m_object, *r.brep);
    return {Step::State::Done, {}, std::to_string(m_edges.size()) + (m_edges.size() == 1 ? " edge moved." : " edges moved.")};
}

Step MoveEdgeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    switch (m_stage) {
    case Stage::Edges: {
        if (in.kind == Input::Kind::Enter) {
            if (m_edges.empty()) return {Step::State::Cancelled, {}, {}};
            m_stage = Stage::Base;
            makeArrows(ctx);
            return cont(prompt());
        }
        auto add = [&](ObjectId id, int part) -> std::string {
            const ON_Brep* b = brepOf(ctx, id);
            if (!b || part < 0 || part >= b->m_E.Count()) return "Click an edge of a solid.";
            if (!b->IsSolid()) return "MoveEdge works on closed solids.";
            if (m_object && id != m_object) return "The edges must be of the same solid.";
            m_object = id;
            return {};
        };
        if (in.kind == Input::Kind::Edges) {  // a box: the edges it takes in, of one solid
            std::string msg;
            for (const auto& [id, part] : in.parts) {
                std::string why = add(id, part);
                if (!why.empty()) {
                    if (msg.empty()) msg = why;
                    continue;
                }
                if (std::find(m_edges.begin(), m_edges.end(), part) == m_edges.end()) m_edges.push_back(part);
            }
            if (m_edges.empty()) m_object = 0;
            return cont(prompt(), msg);
        }
        if (in.kind != Input::Kind::Edge) return cont(prompt(), "Click an edge of a solid.");
        if (std::string why = add(in.object, in.part); !why.empty()) return cont(prompt(), why);
        auto it = std::find(m_edges.begin(), m_edges.end(), in.part);
        if (it != m_edges.end()) m_edges.erase(it);
        else m_edges.push_back(in.part);
        if (m_edges.empty()) m_object = 0;
        return cont(prompt());
    }
    case Stage::Base:
    case Stage::Target: {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Drag && m_stage == Stage::Base && !m_arrows.empty()) {
            if (in.part == 0) {
                int n = -1;
                if (in.text.rfind("arrow ", 0) == 0) n = std::atoi(in.text.c_str() + 6);
                if (n < 0 || n >= int(m_arrows.size()) || !ctx.cursorRay) return cont(prompt());
                m_dragArrow = n;
                m_dragged = 0;
                m_grabAlong = alongHandle({m_arrows[size_t(n)].base, m_arrows[size_t(n)].dir, true}, *ctx.cursorRay);
                return cont(prompt());
            }
            if (m_dragArrow < 0) return cont(prompt());
            const Arrow& a = m_arrows[size_t(m_dragArrow)];
            if (in.point.IsValid()) m_dragged = (in.point - a.base) * a.dir;  // a snap: as far as it along the arrow
            else if (ctx.cursorRay) m_dragged = alongHandle({a.base, a.dir, true}, *ctx.cursorRay) - m_grabAlong;
            if (in.part != 2) return cont(prompt());
            const ON_3dVector move = m_dragged * a.dir;
            m_dragArrow = -1;
            m_dragged = 0;
            if (move.Length() <= ctx.doc.absoluteTolerance()) return cont(prompt());
            Step s = finish(ctx, move);
            return s;
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Pick a point, or type one.");
        ctx.lastPoint = p;
        if (m_stage == Stage::Base) {
            m_base = *p;
            m_stage = Stage::Target;
            return cont(prompt());
        }
        return finish(ctx, *p - m_base);
    }
    }
    return cont(prompt());
}

Preview MoveEdgeCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return pv;
    pv.highlight = true;
    if (m_stage == Stage::Base && !m_arrows.empty()) {
        // The arrows, and while one is dragged the solid as it would be.
        const Arrow* held = m_dragArrow >= 0 ? &m_arrows[size_t(m_dragArrow)] : nullptr;
        for (size_t i = 0; i < m_arrows.size(); ++i) {
            const Arrow& a = m_arrows[i];
            const double off = int(i) == m_dragArrow ? m_dragged : 0;
            Preview::Handle h;
            h.base = a.base + off * a.dir;
            h.tip = a.base + (off + m_arrowLength) * a.dir;
            h.active = int(i) == m_dragArrow;
            char buf[48];
            std::snprintf(buf, sizeof buf, "%.2f", off);
            h.text = int(i) == m_dragArrow ? std::string(buf) : std::string();  // the distance while dragged, else no label
            pv.moreHandles.push_back(std::move(h));
        }
        if (held && std::abs(m_dragged) > ctx.doc.absoluteTolerance()) {
            MoveEdgesResult r = moveEdges(*b, m_edges, m_dragged * held->dir, ctx.doc.absoluteTolerance());
            if (!r.brep) {
                pv.readout = r.why;
                pv.moreHandles[size_t(m_dragArrow)].bad = true;
            } else {
                for (int i = 0; i < r.brep->m_E.Count(); ++i) pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.brep->m_E[i].DuplicateCurve()));
                return pv;
            }
        }
    }
    if (m_stage != Stage::Target || !cursor.IsValid()) {
        for (int e : m_edges)
            if (e >= 0 && e < b->m_E.Count()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(b->m_E[e].DuplicateCurve()));
        return pv;
    }
    MoveEdgesResult r = moveEdges(*b, m_edges, cursor - m_base, ctx.doc.absoluteTolerance());
    if (!r.brep) {
        pv.readout = r.why;
        return pv;
    }
    for (int i = 0; i < r.brep->m_E.Count(); ++i) pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.brep->m_E[i].DuplicateCurve()));
    pv.markers = {m_base};
    return pv;
}

// ---------------------------------------------------------------- MoveUntrimmedFace

Prompt MoveUntrimmedFaceCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Faces:
        p.text = m_faces.empty() ? "Faces to move with their corners" : "More faces of the same solid (a face again takes it out). Press Enter when done";
        p.pickFaces = true;
        break;
    case Stage::Base: p.text = "Point to move from"; break;
    case Stage::Target:
        p.text = "Point to move to (or a distance along the face's normal)";
        p.orthoFrom = m_base;
        p.dragThrough = m_base;
        break;
    }
    return p;
}

Step MoveUntrimmedFaceCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step MoveUntrimmedFaceCommand::finish(CommandContext& ctx, const ON_3dVector& move)
{
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, {}};
    MoveEdgesResult r = moveFaceCorners(*b, m_faces, move, ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(), r.why);
    ctx.doc.replace(m_object, *r.brep);
    return {Step::State::Done, {}, std::to_string(m_faces.size()) + (m_faces.size() == 1 ? " face moved." : " faces moved.")};
}

Step MoveUntrimmedFaceCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Faces) {
        if (in.kind == Input::Kind::Enter) {
            if (m_faces.empty()) return {Step::State::Cancelled, {}, {}};
            m_stage = Stage::Base;
            return cont(prompt());
        }
        const ON_Brep* b = in.kind == Input::Kind::Face ? brepOf(ctx, in.object) : nullptr;
        if (!b || in.part < 0 || in.part >= b->m_F.Count()) return cont(prompt(), "Click a face of a solid.");
        if (m_object && in.object != m_object) return cont(prompt(), "The faces must be of the same solid.");
        if (std::string why; !flatSolid(*b, ctx.doc.absoluteTolerance(), &why)) return cont(prompt(), why);
        m_object = in.object;
        auto it = std::find(m_faces.begin(), m_faces.end(), in.part);
        if (it != m_faces.end()) m_faces.erase(it);
        else m_faces.push_back(in.part);
        if (m_faces.empty()) m_object = 0;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Target && in.kind == Input::Kind::Text)
        if (auto d = parseNumber(in.text)) {  // a distance alone: along the first face's outward normal
            const ON_Brep* b = brepOf(ctx, m_object);
            ON_Plane pl;
            if (b && b->m_F[m_faces[0]].SurfaceOf()->IsPlanar(&pl, ctx.doc.absoluteTolerance())) {
                if (b->m_F[m_faces[0]].m_bRev) pl.Flip();
                return finish(ctx, *d * pl.zaxis);
            }
            return cont(prompt(), "The first face is not flat: pick two points.");
        }
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) return cont(prompt(), "Pick a point, or type one.");
    ctx.lastPoint = p;
    if (m_stage == Stage::Base) {
        m_base = *p;
        m_stage = Stage::Target;
        return cont(prompt());
    }
    return finish(ctx, *p - m_base);
}

Preview MoveUntrimmedFaceCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return pv;
    pv.highlight = true;
    if (m_stage != Stage::Target || !cursor.IsValid()) {
        for (int f : m_faces) {
            if (f < 0 || f >= b->m_F.Count()) continue;
            const ON_BrepFace& face = b->m_F[f];
            for (int li = 0; li < face.LoopCount(); ++li)
                for (int t = 0; t < face.Loop(li)->TrimCount(); ++t)
                    if (const ON_BrepEdge* e = face.Loop(li)->Trim(t)->Edge()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(e->DuplicateCurve()));
        }
        return pv;
    }
    MoveEdgesResult r = moveFaceCorners(*b, m_faces, cursor - m_base, ctx.doc.absoluteTolerance());
    if (!r.brep) {
        pv.readout = r.why;
        return pv;
    }
    for (int i = 0; i < r.brep->m_E.Count(); ++i) pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.brep->m_E[i].DuplicateCurve()));
    pv.markers = {m_base};
    return pv;
}

}  // namespace dn
