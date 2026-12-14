// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ControlPointEditCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/ControlPointEdit.h"
#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/KnotEdit.h"
#include "core/PointInput.h"

namespace dn {

namespace {

const char* const kDirections[3] = {"U", "V", "Both"};
int s_direction = 0;  // InsertControlPoint on surfaces; kept once a run finishes

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string count(const ON_NurbsCurve& c) { return std::to_string(c.CVCount()) + " control points."; }
std::string count(const ON_NurbsSurface& s)
{
    return std::to_string(s.CVCount(0)) + " x " + std::to_string(s.CVCount(1)) + " control points.";
}

// The control point of `c` nearest `at`.
int nearestControlPoint(const ON_NurbsCurve& c, const ON_3dPoint& at)
{
    int best = 0;
    double d = 1e300;
    for (int i = 0; i < c.CVCount(); ++i) {
        ON_3dPoint p;
        c.GetCV(i, p);
        if (p.DistanceTo(at) < d) d = p.DistanceTo(at), best = i;
    }
    return best;
}

}  // namespace

ControlPointEditCommand::ControlPointEditCommand(Kind kind) : m_kind(kind), m_direction(s_direction) {}

const char* ControlPointEditCommand::name() const
{
    switch (m_kind) {
    case Kind::InsertControlPoint: return "InsertControlPoint";
    case Kind::RemoveControlPoint: return "RemoveControlPoint";
    case Kind::InsertEditPoint: return "InsertEditPoint";
    case Kind::InsertKink: return "InsertKink";
    }
    return "";
}

Prompt ControlPointEditCommand::prompt() const
{
    Prompt p;
    const bool surfaces = m_kind == Kind::InsertControlPoint;
    if (!m_object) {
        p.text = surfaces ? "Select a curve or surface to add control points to" : "Select a curve";
        p.pickCurve = true;
        p.pickFaces = surfaces;
        return p;
    }
    switch (m_kind) {
    case Kind::InsertControlPoint:
        p.text = m_isCurve ? "Click on the control polygon where to add a control point. Press Enter when done"
                           : "Click on the control net where to add a row of control points. Press Enter when done";
        break;
    case Kind::RemoveControlPoint: p.text = "Click the control points to remove. Press Enter when done"; break;
    case Kind::InsertEditPoint: p.text = "Click on the curve where to add an edit point. Press Enter when done"; break;
    case Kind::InsertKink: p.text = "Click on the curve where to add a kink. Press Enter when done"; break;
    }
    p.pickCurve = m_kind == Kind::InsertEditPoint || m_kind == Kind::InsertKink;
    if (!m_isCurve) p.options = {{"Direction", kDirections[m_direction]}};
    return p;
}

Step ControlPointEditCommand::start(CommandContext& ctx, const std::string&)
{
    const auto selected = ctx.doc.selected();
    ctx.doc.clearSelection();
    if (selected.size() == 1) return take(ctx, selected[0]);
    return cont(prompt());
}

void ControlPointEditCommand::refresh(const CommandContext& ctx)
{
    m_polygons.clear();
    if (const Object* o = ctx.doc.find(m_object)) m_polygons = controlPolygons(*o->geometry);
}

Step ControlPointEditCommand::take(CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    if (!o) return cont(prompt());
    const bool curve = ON_Curve::Cast(o->geometry.get()) != nullptr;
    if (!curve && m_kind != Kind::InsertControlPoint) return cont(prompt(), "Select a curve.");
    if (!curve && !ON_Brep::Cast(o->geometry.get())) return cont(prompt(), "Select a curve or a surface.");
    const std::string why = knotEditRefusal(*o->geometry);
    if (!why.empty()) return cont(prompt(), why);
    m_object = id;
    m_isCurve = curve;
    // Show the control points at once (and keep them shown afterwards), so the next clicks can see them.
    m_pointsWereOn = ctx.doc.pointsOn(id);
    ctx.doc.setPointsOn(id, true);
    refresh(ctx);
    return cont(prompt());
}

Step ControlPointEditCommand::click(CommandContext& ctx, const ON_3dPoint& at)
{
    const Object* o = ctx.doc.find(m_object);
    if (!o) return {Step::State::Cancelled, {}, {}};
    std::string why, msg;
    if (m_isCurve) {
        auto c = curveForm(*ON_Curve::Cast(o->geometry.get()));
        if (!c) return cont(prompt(), "The curve could not be changed.");
        switch (m_kind) {
        case Kind::InsertControlPoint: {
            int index = 0;
            if (!insertControlPoint(*c, at, index, why)) return cont(prompt(), why);
            msg = "Added a control point.";
            break;
        }
        case Kind::RemoveControlPoint: {
            const auto r = deleteControlPoints(*c, {nearestControlPoint(*c, at)}, ctx.doc.absoluteTolerance());
            const auto* n = ON_NurbsCurve::Cast(r.geometry.get());
            if (!n) return cont(prompt(), r.why.empty() ? "That control point cannot be removed." : r.why);
            *c = *n;
            msg = "Removed a control point. Maximum deviation " + lengthText(ctx.doc, r.deviation, 4) + ".";
            break;
        }
        case Kind::InsertEditPoint:
            if (!insertEditPoint(*c, closestParameter(*c, at), why)) return cont(prompt(), why);
            msg = "Added an edit point.";
            break;
        case Kind::InsertKink:
            if (!insertKink(*c, closestParameter(*c, at), why)) return cont(prompt(), why);
            msg = "Added a kink.";
            break;
        }
        msg += " " + count(*c);
        ctx.doc.replace(m_object, *c);
    } else {
        const auto* b = ON_Brep::Cast(o->geometry.get());
        ON_NurbsSurface n;
        if (!b || !surfaceForm(*b, n)) return cont(prompt(), "The surface could not be changed.");
        for (int dir = 0; dir < 2; ++dir)
            if (m_direction == 2 || m_direction == dir)
                if (!insertControlRow(n, dir, at, why)) return cont(prompt(), why);
        auto out = brepWithForm(*b, n, ctx.doc.absoluteTolerance());
        if (!out) return cont(prompt(), "The surface could not be changed.");
        ctx.doc.replace(m_object, *out);
        msg = std::string(m_direction == 2 ? "Added a row of control points each way." : "Added a row of control points.") + " " + count(n);
    }
    ctx.doc.setPointsOn(m_object, true);
    m_changed = true;
    ++m_done;
    refresh(ctx);
    return cont(prompt(), msg);
}

Step ControlPointEditCommand::end(CommandContext& ctx, bool keep)
{
    if (!keep || !m_changed) {
        // Nothing kept: the control points shown as they were before.
        if (m_object && !m_pointsWereOn) ctx.doc.setPointsOn(m_object, false);
        return {Step::State::Cancelled, {}, {}};
    }
    if (!m_isCurve) s_direction = m_direction;
    return {Step::State::Done, {}, {}};
}

Step ControlPointEditCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return end(ctx, false);
    if (in.kind == Input::Kind::Enter) return end(ctx, true);
    if (!m_object) {
        if ((in.kind == Input::Kind::Curve || in.kind == Input::Kind::Face) && in.object) return take(ctx, in.object);
        return cont(prompt(), m_kind == Kind::InsertControlPoint ? "Click a curve or a surface." : "Click a curve.");
    }
    if (in.kind == Input::Kind::Text) {
        if (!m_isCurve && isOption(in.text, "direction")) {
            m_direction = (m_direction + 1) % 3;
            return cont(prompt());
        }
        if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return click(ctx, *p);
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind == Input::Kind::Curve) {
        if (in.object && in.object != m_object) return cont(prompt(), "Click on the curve being changed.");
        return click(ctx, in.point);
    }
    if (in.kind == Input::Kind::Point && in.point.IsValid()) return click(ctx, in.point);
    return cont(prompt());
}

Preview ControlPointEditCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_object || !cursor.IsValid()) return pv;
    const Object* o = ctx.doc.find(m_object);
    if (!o) return pv;
    if (!m_isCurve) {
        // The rows that would be added: the knot lines through the place on the net nearest the cursor.
        const auto* b = ON_Brep::Cast(o->geometry.get());
        ON_NurbsSurface n;
        if (!b || !surfaceForm(*b, n)) return pv;
        ON_NurbsSurface after = n;
        std::string why;
        for (int dir = 0; dir < 2; ++dir) {
            if (m_direction != 2 && m_direction != dir) continue;
            insertControlRow(after, dir, cursor, why);
        }
        if (const std::unique_ptr<ON_Brep> net(after.BrepForm()); net) pv.guides = controlPolygons(*net);
        pv.highlight = true;
        return pv;
    }
    const auto c = curveForm(*ON_Curve::Cast(o->geometry.get()));
    if (!c) return pv;
    switch (m_kind) {
    case Kind::InsertControlPoint: {
        int side = 0;
        double along = 0;
        if (nearestPolygonSide(*c, cursor, side, along)) {
            ON_3dPoint a, b;
            c->GetCV(side - 1, a);
            c->GetCV(side, b);
            pv.markers.push_back(a + along * (b - a));
            ON_NurbsCurve after = *c;
            int index = 0;
            std::string why;
            if (insertControlPoint(after, cursor, index, why)) pv.guides = controlPolygons(after);
        }
        break;
    }
    case Kind::RemoveControlPoint: {
        ON_3dPoint p;
        c->GetCV(nearestControlPoint(*c, cursor), p);
        pv.markers.push_back(p);
        break;
    }
    case Kind::InsertEditPoint:
    case Kind::InsertKink: pv.markers.push_back(c->PointAt(closestParameter(*c, cursor))); break;
    }
    return pv;
}

}  // namespace dn

DN_COMMAND("InsertControlPoint", dn::ControlPointEditCommand(dn::ControlPointEditCommand::Kind::InsertControlPoint))
DN_COMMAND("RemoveControlPoint", dn::ControlPointEditCommand(dn::ControlPointEditCommand::Kind::RemoveControlPoint))
DN_COMMAND("InsertEditPoint", dn::ControlPointEditCommand(dn::ControlPointEditCommand::Kind::InsertEditPoint))
DN_COMMAND("InsertKink", dn::ControlPointEditCommand(dn::ControlPointEditCommand::Kind::InsertKink))
