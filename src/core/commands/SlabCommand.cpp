// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SlabCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Offset.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/Slab.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

// Kept while the program runs; unset (0): 200 and 3000 millimetres in the model's unit.
double& lastThickness()
{
    static double t = 0;
    return t;
}
double& lastHeight()
{
    static double h = 0;
    return h;
}
bool& lastBothSides()
{
    static bool b = false;
    return b;
}

double inUnits(const Document& doc, double mm) { return mm * ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units()); }
double thicknessFor(const Document& doc) { return lastThickness() > 0 ? lastThickness() : inUnits(doc, 200); }
double heightFor(const Document& doc) { return lastHeight() != 0 ? lastHeight() : inUnits(doc, 3000); }

}  // namespace

Prompt SlabCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Planar curve to make a slab of";
        p.pickCurve = true;
        break;
    case Stage::Thickness:
        p.text = "Thickness: pick the side, or type it (negative: the other side) <" + number(thicknessFor(ctx.doc)) + ">";
        p.options = {{"BothSides", m_bothSides ? "Yes" : "No"}};
        break;
    case Stage::Height:
        p.text = "Height <" + number(heightFor(ctx.doc)) + ">";
        p.constrainTo = ON_Line(m_base, m_base + ctx.cplane.zaxis);
        break;
    }
    return p;
}

Step SlabCommand::take(CommandContext& ctx, ObjectId id)
{
    const ON_Curve* c = curveOf(ctx, id);
    ON_Plane pl;
    if (!c || !offsetPlane(*c, ctx.cplane, ctx.doc.absoluteTolerance(), pl)) return cont(prompt(ctx), "Pick a planar curve.");
    m_curve = id;
    m_base = c->PointAtStart();
    ctx.doc.clearSelection();
    ctx.doc.select(id);
    m_stage = Stage::Thickness;
    return cont(prompt(ctx));
}

Step SlabCommand::start(CommandContext& ctx, const std::string&)
{
    m_bothSides = lastBothSides();
    for (ObjectId id : ctx.doc.selected())
        if (curveOf(ctx, id)) return take(ctx, id);
    return cont(prompt(ctx));
}

double SlabCommand::signedThickness(const CommandContext& ctx, const ON_3dPoint& p) const
{
    const ON_Curve* c = curveOf(ctx, m_curve);
    ON_Plane pl;
    if (!c || !offsetPlane(*c, ctx.cplane, ctx.doc.absoluteTolerance(), pl)) return 0;
    const OffsetSide s = offsetSideOf(*c, pl, p);
    return s.side * s.distance * (m_bothSides ? 2 : 1);  // both sides: the point marks one face of the slab
}

Step SlabCommand::finish(CommandContext& ctx, double height)
{
    const ON_Curve* c = curveOf(ctx, m_curve);
    if (!c) return {Step::State::Cancelled, {}, {}};
    SlabResult r = slab(*c, m_thickness, m_bothSides, height, ctx.cplane, ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(ctx), r.why);
    const Object* o = ctx.doc.find(m_curve);
    ctx.doc.add(*r.brep, o ? o->layer : ctx.doc.currentLayer());
    ctx.doc.select(m_curve, false);
    lastThickness() = std::abs(m_thickness);
    lastHeight() = height;
    lastBothSides() = m_bothSides;
    return {Step::State::Done, {}, "Slab made."};
}

Step SlabCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_curve) ctx.doc.select(m_curve, false);
        return {Step::State::Cancelled, {}, {}};
    }
    switch (m_stage) {
    case Stage::Select:
        if (in.kind != Input::Kind::Curve) return in.kind == Input::Kind::Enter ? Step{Step::State::Cancelled, {}, {}} : cont(prompt(ctx), "Pick a curve.");
        return take(ctx, in.object);
    case Stage::Thickness: {
        if (in.kind == Input::Kind::Text && lower(in.text) == "bothsides") {
            m_bothSides = !m_bothSides;
            return cont(prompt(ctx));
        }
        double t = 0;
        if (in.kind == Input::Kind::Enter) t = thicknessFor(ctx.doc);
        else if (in.kind == Input::Kind::Text) {
            auto n = parseNumber(in.text);
            if (n) t = *n;
            else if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) t = signedThickness(ctx, *p);
        } else if (in.kind == Input::Kind::Point) {
            t = signedThickness(ctx, in.point);
        }
        if (!(std::abs(t) > ctx.doc.absoluteTolerance())) return cont(prompt(ctx), "Pick the side, or type a thickness.");
        m_thickness = t;
        m_stage = Stage::Height;
        return cont(prompt(ctx));
    }
    case Stage::Height: {
        if (in.kind == Input::Kind::Enter) return finish(ctx, heightFor(ctx.doc));
        if (in.kind == Input::Kind::Text)
            if (auto n = parseNumber(in.text)) return finish(ctx, *n);
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(ctx), "Type a height, or pick a point.");
        return finish(ctx, (*p - m_base) * ctx.cplane.zaxis);
    }
    }
    return cont(prompt(ctx));
}

Preview SlabCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    const ON_Curve* c = curveOf(ctx, m_curve);
    if (!c || !cursor.IsValid()) return pv;
    const double tol = ctx.doc.absoluteTolerance();
    pv.highlight = true;
    if (m_stage == Stage::Thickness) {
        std::string why;
        for (auto& o : slabOutline(*c, signedThickness(ctx, cursor), m_bothSides, ctx.cplane, tol, why))
            pv.curves.push_back(std::shared_ptr<const ON_Curve>(o.release()));
        pv.readout = why.empty() ? lengthText(ctx.doc, std::abs(signedThickness(ctx, cursor))) : why;
    } else if (m_stage == Stage::Height) {
        const double h = (cursor - m_base) * ctx.cplane.zaxis;
        if (auto r = slab(*c, m_thickness, m_bothSides, h, ctx.cplane, tol); r.brep)
            for (auto& piece : wireframe(*r.brep)) pv.shapes.push_back(std::move(piece));
        pv.readout = lengthText(ctx.doc, h);
    }
    return pv;
}

}  // namespace dn
