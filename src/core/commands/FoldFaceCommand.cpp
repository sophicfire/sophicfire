// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FoldFaceCommand.h"
#include "core/commands/PickedParts.h"  // card 37E

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>

#include "core/FilletDrag.h"
#include "core/FoldFace.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

}  // namespace

Prompt FoldFaceCommand::prompt() const
{
    Prompt p;
    if (m_stage != Stage::Face) p.hoverFace = std::make_pair(std::uint64_t(m_object), m_face);
    switch (m_stage) {
    case Stage::Face:
        p.text = "Flat face to fold";
        p.pickFaces = true;
        break;
    case Stage::Start: p.text = "Start of the fold line"; break;
    case Stage::End:
        p.text = "End of the fold line";
        p.orthoFrom = m_a;
        break;
    case Stage::Side:
        p.text = "Click the side that folds";
        p.noSnap = true;
        break;
    case Stage::Angle:
        p.text = "Fold angle in degrees (positive: out, negative: in)";
        p.options = {{"BothSides", m_bothSides ? "Yes" : "No"}};
        p.hoverFace.reset();  // the angle is shown by the cursor's height above the face
        if (m_handleBase.IsValid()) {
            p.text = "Fold angle in degrees (positive: out, negative: in), a point, or drag the arrow";
            p.dragHandle = Prompt::DragHandle{m_handleBase + m_dragged * m_handleDir,
                                              m_handleBase + (m_dragged + m_handleLength) * m_handleDir, m_handleDir,
                                              {std::uint64_t(m_object)}};
        }
        break;
    }
    return p;
}

Step FoldFaceCommand::start(CommandContext& ctx, const std::string&)
{
    // Card 37E: a face picked before it (select_parts, Ctrl+Shift click) are taken as if clicked.
    Step last = cont(prompt());
    for (const Input& in : pickedPartInputs(ctx, false, false, 1)) {
        last = input(ctx, in);
        if (last.state != Step::State::Continue) break;
    }
    return last;
}

void FoldFaceCommand::makeHandle(const CommandContext& ctx)
{
    m_handleBase = ON_3dPoint::UnsetPoint;
    const ON_Brep* b = brepOf(ctx, m_object);
    ON_Plane pl;
    if (!b || m_face < 0 || m_face >= b->m_F.Count() || !b->m_F[m_face].SurfaceOf()->IsPlanar(&pl, 1e-6)) return;
    if (b->m_F[m_face].m_bRev) pl.Flip();
    // On the face where the side was clicked, square to it, outwards; a quarter of its way from the fold line long.
    const ON_3dPoint base = pl.ClosestPointTo(m_side);
    const ON_Line line(pl.ClosestPointTo(m_a), pl.ClosestPointTo(m_z));
    double t = 0;
    line.ClosestPointTo(base, &t);
    const double away = base.DistanceTo(line.PointAt(t));
    if (!(away > ctx.doc.absoluteTolerance())) return;
    m_handleBase = base;
    m_handleDir = pl.zaxis;
    m_handleLength = std::max(0.35 * away, 0.02 * b->BoundingBox().Diagonal().Length());
    m_dragged = 0;
    m_dragging = false;
}

double FoldFaceCommand::draggedDegrees(const CommandContext& ctx) const
{
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b || !m_handleBase.IsValid()) return 0;
    // The arrow's foot dragged along the face's normal: the side turns so that it passes through it.
    return foldAngleAt(*b, m_face, m_a, m_z, m_side, m_handleBase + m_dragged * m_handleDir);
}

Step FoldFaceCommand::finish(CommandContext& ctx, double degrees)
{
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, {}};
    FoldResult r = foldFace(*b, m_face, m_a, m_z, m_side, degrees, m_bothSides, ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(), r.why);
    ctx.doc.replace(m_object, *r.brep);
    char buf[64];
    std::snprintf(buf, sizeof buf, "Face folded %g degrees.", degrees);
    return {Step::State::Done, {}, buf};
}

Step FoldFaceCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Face) {
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        const ON_Brep* b = in.kind == Input::Kind::Face ? brepOf(ctx, in.object) : nullptr;
        if (!b || in.part < 0 || in.part >= b->m_F.Count()) return cont(prompt(), "Click a flat face of a solid.");
        if (!b->m_F[in.part].SurfaceOf()->IsPlanar(nullptr, ctx.doc.absoluteTolerance())) return cont(prompt(), "That face is not flat.");
        m_object = in.object;
        m_face = in.part;
        m_stage = Stage::Start;
        return cont(prompt());
    }
    if (m_stage == Stage::Angle) {
        if (in.kind == Input::Kind::Drag && m_handleBase.IsValid()) {
            if (in.part == 0) {
                if (!ctx.cursorRay) return cont(prompt());
                m_dragging = true;
                m_grabAlong = alongHandle({m_handleBase + m_dragged * m_handleDir, m_handleDir, true}, *ctx.cursorRay) - m_dragged;
                return cont(prompt());
            }
            if (!m_dragging) return cont(prompt());
            if (ctx.cursorRay) m_dragged = alongHandle({m_handleBase, m_handleDir, true}, *ctx.cursorRay) - m_grabAlong;
            if (in.part != 2) return cont(prompt());
            m_dragging = false;
            const double deg = draggedDegrees(ctx);
            if (std::abs(deg) < 1e-6) return cont(prompt());
            Step s = finish(ctx, deg);
            if (s.state == Step::State::Continue) m_dragged = 0;  // refused: the arrow goes back
            return s;
        }
        if (in.kind == Input::Kind::Text && lower(in.text) == "bothsides") {
            m_bothSides = !m_bothSides;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text)
            if (auto n = parseNumber(in.text)) return finish(ctx, *n);
        if (in.kind == Input::Kind::Point) {
            const ON_Brep* b = brepOf(ctx, m_object);
            if (b) return finish(ctx, foldAngleAt(*b, m_face, m_a, m_z, m_side, in.point));
        }
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        return cont(prompt(), "Type an angle, or pick a point.");
    }
    // Points on the face.
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) return cont(prompt(), "Pick a point on the face.");
    if (m_stage == Stage::Start) {
        ctx.lastPoint = p;
        m_a = *p;
        m_stage = Stage::End;
    } else if (m_stage == Stage::End) {
        if (p->DistanceTo(m_a) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "Pick a point away from the first.");
        ctx.lastPoint = p;
        m_z = *p;
        m_stage = Stage::Side;
    } else {
        m_side = *p;
        m_stage = Stage::Angle;
        makeHandle(ctx);
    }
    return cont(prompt());
}

Preview FoldFaceCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return pv;
    pv.highlight = true;
    // The face picked: its edges, highlighted, until the fold is made.
    if (m_stage != Stage::Angle && m_face >= 0 && m_face < b->m_F.Count()) {
        const ON_BrepFace& f = b->m_F[m_face];
        for (int li = 0; li < f.LoopCount(); ++li)
            for (int t = 0; t < f.Loop(li)->TrimCount(); ++t)
                if (const ON_BrepEdge* e = f.Loop(li)->Trim(t)->Edge()) pv.curves.push_back(std::shared_ptr<const ON_Curve>(e->DuplicateCurve()));
    }
    if (!cursor.IsValid() && !(m_stage == Stage::Angle && m_handleBase.IsValid())) return pv;
    if (m_stage == Stage::End) pv.shapes.push_back({m_a, cursor});
    if (m_stage == Stage::Side) pv.shapes.push_back({m_a, m_z});
    if (m_stage != Stage::Angle) return pv;
    if (m_handleBase.IsValid()) {
        Preview::Handle h;
        h.base = m_handleBase + m_dragged * m_handleDir;
        h.tip = m_handleBase + (m_dragged + m_handleLength) * m_handleDir;
        h.active = m_dragging;
        pv.handle = h;
    }
    if (!m_dragging && !cursor.IsValid()) return pv;  // the arrow alone
    // While the arrow is dragged, the angle it sets; else the cursor's.
    const double deg = m_dragging ? draggedDegrees(ctx) : foldAngleAt(*b, m_face, m_a, m_z, m_side, cursor);
    if (m_dragging) {
        char t[32];
        std::snprintf(t, sizeof t, "%.1f°", deg);
        if (pv.handle) pv.handle->text = t;
    }
    FoldResult r = foldFace(*b, m_face, m_a, m_z, m_side, deg, m_bothSides, ctx.doc.absoluteTolerance());
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f°", deg);
    pv.readout = r.brep ? std::string(buf) : r.why;
    if (r.brep)
        for (int i = 0; i < r.brep->m_E.Count(); ++i) pv.curves.push_back(std::shared_ptr<const ON_Curve>(r.brep->m_E[i].DuplicateCurve()));
    return pv;
}

}  // namespace dn
