// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointCurvatureCommands.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>

#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/PointCurvature.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

const ON_Color kMost(220, 30, 30), kLeast(31, 111, 235), kInk(43, 47, 54);

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string num(double v, const char* fmt = "%.4g")
{
    char buf[48];
    std::snprintf(buf, sizeof buf, fmt, v);
    return buf;
}

std::string pointText(const ON_3dPoint& p)
{
    return num(p.x, "%.3f") + ", " + num(p.y, "%.3f") + ", " + num(p.z, "%.3f");
}

// The curve picked: a curve object (edge -1) or a surface's edge, as its own curve.
std::unique_ptr<ON_Curve> curveOf(const Document& doc, ObjectId id, int edge)
{
    const Object* o = doc.find(id);
    if (!o) return nullptr;
    if (edge < 0) {
        const ON_Curve* c = ON_Curve::Cast(o->geometry.get());
        return c ? std::unique_ptr<ON_Curve>(c->DuplicateCurve()) : nullptr;
    }
    const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
    if (!b || edge >= b->m_E.Count()) return nullptr;
    return std::unique_ptr<ON_Curve>(b->m_E[edge].DuplicateCurve());
}

std::optional<CurveBend> bendOf(const Document& doc, ObjectId id, int edge, const ON_3dPoint& at)
{
    auto c = curveOf(doc, id, edge);
    if (!c || !at.IsValid()) return std::nullopt;
    const CurveBend b = curveBendAt(*c, closestParameter(*c, at), doc.absoluteTolerance());
    if (!b.ok) return std::nullopt;
    return b;
}

std::optional<SurfaceBend> surfaceBendOf(const Document& doc, ObjectId id, int face, const ON_3dPoint& at)
{
    const Object* o = doc.find(id);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    if (!b || face < 0 || face >= b->m_F.Count() || !at.IsValid()) return std::nullopt;
    const ON_BrepFace& f = b->m_F[face];
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return std::nullopt;
    double u = 0, v = 0;
    nearestOnSurface(*s, at, u, v);
    return surfaceBendAt(*s, u, v, f.m_bRev, b->BoundingBox().Diagonal().Length());
}

// The circle through `p` with centre `c`, in the plane of `p - c` and `along`.
std::shared_ptr<const ON_Curve> circle(const ON_3dPoint& c, const ON_3dPoint& p, const ON_3dVector& along)
{
    ON_3dVector x = p - c, y = along;
    const double r = x.Length();
    if (!(r > 0) || !x.Unitize()) return nullptr;
    y -= (y * x) * x;
    if (!y.Unitize()) return nullptr;
    return std::make_shared<ON_ArcCurve>(ON_Circle(ON_Plane(c, x, y), r));
}

void drawCurveBend(Preview& pv, const CurveBend& b)
{
    pv.markers.push_back(b.point);
    if (b.straight) return;
    PreviewMarks m{{}, {b.center}, kMost, 1.4f};
    if (auto c = circle(b.center, b.point, b.tangent)) m.curves.push_back(c);
    m.curves.push_back(std::make_shared<ON_LineCurve>(b.center, b.point));
    pv.marks.push_back(m);
}

}  // namespace

// ---------------------------------------------------------------- Radius, Diameter

Prompt RadiusCommand::prompt() const
{
    Prompt p;
    p.text = m_diameter ? "Curve for its diameter. Press Enter when done" : "Curve for its radius. Press Enter when done";
    p.curveUnderCursor = true;
    return p;
}

Step RadiusCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step RadiusCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Done, {}, {}};
    std::optional<CurveBend> b;
    if (in.kind == Input::Kind::Edge) b = bendOf(ctx.doc, in.object, in.part, in.point);
    else if (in.kind == Input::Kind::Curve) b = bendOf(ctx.doc, in.object, -1, in.point);
    if (!b) return cont(prompt(), "Click a curve or an edge.");
    if (b->straight) return cont(prompt(), "The curve is straight there.");
    const double v = m_diameter ? 2 * b->radius : b->radius;
    std::string msg = std::string(m_diameter ? "Diameter = " : "Radius = ") + lengthText(ctx.doc, v, 3);
    if (!b->isArc) msg += " at the picked point (not an arc: the curvature " + std::string(m_diameter ? "diameter" : "radius") + " there).";
    return cont(prompt(), msg);
}

Preview RadiusCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!ctx.curveUnderCursor) return pv;
    const auto b = bendOf(ctx.doc, ctx.curveUnderCursor->first, ctx.curveUnderCursor->second, cursor);
    if (!b) return pv;
    drawCurveBend(pv, *b);
    if (b->straight) pv.readout = "straight";
    else pv.readout = std::string(m_diameter ? "D " : "R ") + lengthText(ctx.doc, m_diameter ? 2 * b->radius : b->radius, 3) + (b->isArc ? "" : " here");
    return pv;
}

// ---------------------------------------------------------------- Curvature

Prompt CurvatureCommand::prompt() const
{
    Prompt p;
    p.text = "Point on a curve or surface. Press Enter when done";
    p.curveUnderCursor = true;
    p.faceUnderCursor = true;
    return p;
}

Step CurvatureCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step CurvatureCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Done, {}, {}};
    if (in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve) {
        const auto b = bendOf(ctx.doc, in.object, in.kind == Input::Kind::Curve ? -1 : in.part, in.point);
        if (!b) return cont(prompt(), "Click a point on a curve or surface.");
        if (b->straight) return cont(prompt(), "The curve is straight there.");
        return cont(prompt(), "Radius = " + lengthText(ctx.doc, b->radius, 3) + "  Center = " + pointText(b->center) +
                                  "  Curvature = " + num(b->curvature));
    }
    if (in.kind != Input::Kind::Face) return cont(prompt(), "Click a point on a curve or surface.");
    const auto s = surfaceBendOf(ctx.doc, in.object, in.part, in.point);
    if (!s || s->degenerate) return cont(prompt(), "The surface is degenerate there.");
    if (!s->ok) return cont(prompt(), "Click a point on a curve or surface.");
    auto radius = [&](bool flat, double k) { return flat ? std::string("flat") : lengthText(ctx.doc, 1 / k, 3); };
    return cont(prompt(), "Max radius = " + radius(s->flatLeast, s->kLeast) + "  Min radius = " + radius(s->flatMost, s->kMost) +
                              "  Gaussian = " + num(s->gauss) + "  Mean = " + num(s->mean));
}

Preview CurvatureCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (ctx.curveUnderCursor) {
        const auto b = bendOf(ctx.doc, ctx.curveUnderCursor->first, ctx.curveUnderCursor->second, cursor);
        if (!b) return pv;
        drawCurveBend(pv, *b);
        pv.readout = b->straight ? std::string("straight") : "R " + lengthText(ctx.doc, b->radius, 3);
        return pv;
    }
    if (!ctx.faceUnderCursor) return pv;
    const auto s = surfaceBendOf(ctx.doc, ctx.faceUnderCursor->first, ctx.faceUnderCursor->second, cursor);
    if (!s || !s->ok) return pv;
    pv.markers.push_back(s->point);
    const Object* o = ctx.doc.find(ctx.faceUnderCursor->first);
    const double size = o ? o->geometry->BoundingBox().Diagonal().Length() : 1;
    // The normal, a tenth of the object's size; a circle each way it bends (the most red, the least blue).
    pv.marks.push_back({{std::make_shared<ON_LineCurve>(s->point, s->point + s->normal * (0.1 * size))}, {}, kInk, 1.4f});
    if (!s->flatMost)
        if (auto c = circle(s->centerMost, s->point, s->most)) pv.marks.push_back({{c}, {s->centerMost}, kMost, 1.4f});
    if (!s->flatLeast)
        if (auto c = circle(s->centerLeast, s->point, s->least)) pv.marks.push_back({{c}, {s->centerLeast}, kLeast, 1.4f});
    auto r = [&](bool flat, double k) { return flat ? std::string("flat") : lengthText(ctx.doc, 1 / k, 3); };
    pv.readout = "R " + r(s->flatMost, s->kMost) + " / " + r(s->flatLeast, s->kLeast);
    return pv;
}

}  // namespace dn
