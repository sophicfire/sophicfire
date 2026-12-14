// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CylinderCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/PointInput.h"
#include "core/commands/LastHeight.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

}  // namespace

CylinderCommand::CylinderCommand()
{
    m_base.setBaseOnly();
    m_base.setAxisOption();  // batch 29B: Axis=X|Y|Z
}

Prompt CylinderCommand::heightPrompt() const
{
    Prompt p;
    p.text = heightPromptText(name(), "Height", "diameter");
    if (m_free) {
        // Batch 34B (DirectionConstraint=None): a point is the other end of the axis, in any direction (a barrel
        // vault lying along two points); a number is still a height along the base circle's normal.
        p.text = "End of cylinder (a point: the axis runs to it; a number: the height)";
        p.orthoFrom = m_circle.Center();
        p.options = {{"BothSides", m_bothSides ? "Yes" : "No"}, {"DirectionConstraint", "None"}};
        return p;
    }
    // The height line starts at the base point given last (on the circle, usually): in a view looking
    // down the height, the cursor's distance from it is the height.
    ON_3dPoint from = m_circle.PointAt(0);
    if (m_lastBasePoint) {
        const ON_3dVector n = m_circle.Normal();
        from = *m_lastBasePoint - ((*m_lastBasePoint - m_circle.Center()) * n) * n;
    }
    p.constrainTo = ON_Line(from, from + m_circle.Normal());
    p.orthoFrom = m_circle.Center();
    p.options = {{"BothSides", m_bothSides ? "Yes" : "No"}, {"DirectionConstraint", "Vertical"}};
    return p;
}

// Batch 34B: the base circle turned about its centre to face `end`, and the cylinder made that long.
Step CylinderCommand::makeTo(CommandContext& ctx, const ON_3dPoint& end)
{
    const ON_3dVector axis = end - m_circle.Center();
    if (axis.Length() <= ctx.doc.absoluteTolerance()) return cont(heightPrompt(), "The end must not be the centre of the base.");
    ON_Plane pl(m_circle.Center(), axis);
    // The seam stays on the side it was, as near as the new plane allows.
    ON_3dVector x = m_circle.plane.xaxis - (m_circle.plane.xaxis * pl.zaxis) * pl.zaxis;
    if (x.Unitize()) pl = ON_Plane(m_circle.Center(), x, ON_CrossProduct(pl.zaxis, x));
    m_circle = ON_Circle(pl, m_circle.Radius());
    return make(ctx, axis.Length());
}

Step CylinderCommand::start(CommandContext& ctx, const std::string& args) { return baseStep(ctx, m_base.start(ctx, args)); }

Step CylinderCommand::baseStep(const CommandContext& ctx, Step s)
{
    if (s.state != Step::State::Done) return s;
    if (!m_base.base()) return {Step::State::Cancelled, {}, {}};
    m_circle = *m_base.base();
    // Up is the construction plane's side (a circle through three points may face either way).
    if (m_circle.Normal() * ctx.cplane.zaxis < -1e-12) m_circle.plane.Flip();
    m_circleSet = m_circle;
    return cont(heightPrompt());
}

ON_Circle CylinderCommand::bottomFor(double h) const
{
    ON_Circle c = m_circle;
    if (m_bothSides) c.Translate(-h * m_circle.Normal());
    return c;
}

ON_3dVector CylinderCommand::extentFor(double h) const { return (m_bothSides ? 2 : 1) * h * m_circle.Normal(); }

Step CylinderCommand::make(CommandContext& ctx, double h)
{
    const double tol = ctx.doc.absoluteTolerance();
    if (std::abs(h) <= tol) return cont(heightPrompt(), "The height must not be zero.");
    if (m_sink) {
        PrimitiveShape s;
        s.kind = PrimitiveShape::Kind::Cylinder;
        s.circle = bottomFor(h);
        s.height = extentFor(h) * m_circle.Normal();
        return sendShape(ctx, m_sink, s);
    }
    std::string why;
    auto b = extrudeCurve(ON_ArcCurve(bottomFor(h)), extentFor(h), true, tol, why);
    if (!b || !b->IsSolid())
        return {Step::State::Cancelled, {}, "The cylinder could not be made." + (why.empty() ? std::string() : " " + why)};
    rememberHeight(name(), h);
    if (const ObjectId id = ctx.doc.add(*b)) {
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
    }
    return {Step::State::Done, {}, {}};
}

Step CylinderCommand::input(CommandContext& ctx, const Input& in)
{
    if (!m_circleSet) {
        if (in.kind == Input::Kind::Point) m_lastBasePoint = in.point;
        else if (in.kind == Input::Kind::Text)
            if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) m_lastBasePoint = p;
        return baseStep(ctx, m_base.input(ctx, in));
    }
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {  // batch 27B: the last height, the first time the diameter
        const double side = (m_cursor && heightTo(*m_cursor) < 0) ? -1 : 1;
        return make(ctx, side * enterHeight(name(), 2 * m_circle.Radius()));
    }
    if (in.kind == Input::Kind::Point) return m_free ? makeTo(ctx, in.point) : make(ctx, heightTo(in.point));
    if (in.kind != Input::Kind::Text) return cont(heightPrompt());
    if (isOption(in.text, "bothsides")) {
        m_bothSides = !m_bothSides;
        return cont(heightPrompt());
    }
    if (in.text.size() >= 3 && isOption(in.text, "directionconstraint")) {
        m_free = !m_free;
        return cont(heightPrompt());
    }
    if (auto n = parseNumber(in.text)) {
        // A typed height goes to the side the cursor is on (a negative one to the other side).
        const double side = (m_cursor && heightTo(*m_cursor) < 0) ? -1 : 1;
        return make(ctx, side * *n);
    }
    if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
        // Card 39J3: a typed point is the axis's other end in either mode (DirectionConstraint holds what the cursor
        // does, not a point given exactly): 'Cylinder 0,0,0 5 40,0,0' lies along x, 40 long, with no stop for a
        // height. A point straight above the centre is the same as its height.
        ctx.lastPoint = p;
        return makeTo(ctx, *p);
    }
    return cont(heightPrompt(), "Unknown input: \"" + in.text + "\"");
}

Preview CylinderCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (!m_circleSet) return m_base.preview(ctx, cursor);
    Preview pv;
    if (!cursor.IsValid()) return pv;
    m_cursor = cursor;
    double h = heightTo(cursor);
    ON_Circle bottom = bottomFor(h);
    ON_3dVector up = extentFor(h);
    if (m_free && cursor.DistanceTo(m_circle.Center()) > ON_ZERO_TOLERANCE) {
        // DirectionConstraint=None: towards the cursor.
        const ON_3dVector axis = cursor - m_circle.Center();
        h = axis.Length();
        bottom = ON_Circle(ON_Plane(m_circle.Center(), axis), m_circle.Radius());
        if (m_bothSides) bottom.Translate(-axis);
        up = (m_bothSides ? 2 : 1) * axis;
    }
    ON_Circle top = bottom;
    top.Translate(up);
    pv.shapes.push_back(circleGuide(bottom.Center(), bottom.Normal(), bottom.Plane().xaxis, bottom.Radius()));
    pv.shapes.push_back(circleGuide(top.Center(), top.Normal(), top.Plane().xaxis, top.Radius()));
    for (int k = 0; k < 4; ++k) {
        const ON_3dPoint p = bottom.PointAt(k * ON_PI / 2);
        pv.shapes.push_back({p, p + up});
    }
    pv.readout = lengthText(ctx.doc, m_bothSides ? 2 * std::abs(h) : std::abs(h));
    return pv;
}

}  // namespace dn
