// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SelCurveKindsCommands.h"

#include <cstdio>
#include <optional>

#include "core/CurveKinds.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::optional<double> s_smallSize;  // SelSmall's size, remembered after a run; unset: 100 x the tolerance

// The selectable objects passing `keep` added to the selection; "3 lines added to the selection."
template <class F>
Step addWhere(CommandContext& ctx, F keep, const char* one, const char* many)
{
    Document& d = ctx.doc;
    std::vector<ObjectId> ids = d.selected();
    size_t added = 0;
    for (const Object& o : d.objects())
        if (d.isSelectable(o) && !d.isSelected(o.id) && keep(o)) ids.push_back(o.id), ++added;
    if (!added) return {Step::State::Done, {}, std::string("No ") + many + " to add to the selection."};
    d.setSelection(ids);
    return {Step::State::Done, {}, std::to_string(added) + " " + (added == 1 ? one : many) + " added to the selection."};
}

std::string number(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

}  // namespace

const char* SelCurveKindCommand::name() const
{
    switch (m_kind) {
    case Kind::Line: return "SelLine";
    case Kind::Polyline: return "SelPolyline";
    case Kind::Visible: return "SelVisible";
    case Kind::SelfIntersecting: return "SelSelfIntersectingCrv";
    }
    return "";
}

Step SelCurveKindCommand::start(CommandContext& ctx, const std::string&)
{
    const double tol = ctx.doc.absoluteTolerance();
    auto curve = [](const Object& o) { return ON_Curve::Cast(o.geometry.get()); };
    switch (m_kind) {
    case Kind::Line:
        return addWhere(ctx, [&](const Object& o) { const ON_Curve* c = curve(o); return c && isLineCurve(*c, tol); },
                        "line", "lines");
    case Kind::Polyline:
        return addWhere(ctx, [&](const Object& o) { const ON_Curve* c = curve(o); return c && isPolylineCurve(*c, tol); },
                        "polyline", "polylines");
    case Kind::SelfIntersecting:
        return addWhere(ctx, [&](const Object& o) { const ON_Curve* c = curve(o); return c && curveSelfIntersects(*c, tol); },
                        "self-intersecting curve", "self-intersecting curves");
    case Kind::Visible: {
        // Shown (not hidden, its layer on) and at least partly inside the active view.
        const std::optional<Make2DView> view = ctx.viewNamed ? ctx.viewNamed("") : std::nullopt;
        return addWhere(
            ctx,
            [&](const Object& o) { return ctx.doc.isVisible(o) && (!view || boxInView(*view, o.geometry->BoundingBox())); },
            "visible object", "visible objects");
    }
    }
    return {Step::State::Cancelled, {}, {}};
}

Prompt SelSmallCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    p.text = "Size (objects whose bounding box's diagonal is shorter) <" +
             number(s_smallSize ? *s_smallSize : 100 * ctx.doc.absoluteTolerance()) + ">";
    return p;
}

Step SelSmallCommand::select(CommandContext& ctx, double size)
{
    if (!(size > 0)) return {Step::State::Continue, prompt(ctx), "The size must be more than 0."};
    s_smallSize = size;
    return addWhere(
        ctx,
        [size](const Object& o) {
            const ON_BoundingBox b = o.geometry->BoundingBox();
            return b.IsValid() && b.Diagonal().Length() < size;
        },
        "small object", "small objects");
}

Step SelSmallCommand::start(CommandContext& ctx, const std::string& args)
{
    if (const auto n = parseNumber(args)) return select(ctx, *n);
    return {Step::State::Continue, prompt(ctx), {}};
}

Step SelSmallCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) return select(ctx, s_smallSize ? *s_smallSize : 100 * ctx.doc.absoluteTolerance());
    if (in.kind == Input::Kind::Text)
        if (const auto n = parseNumber(in.text)) return select(ctx, *n);
    return {Step::State::Continue, prompt(ctx), "Type a size."};
}

}  // namespace dn

DN_COMMAND("SelLine", dn::SelCurveKindCommand(dn::SelCurveKindCommand::Kind::Line))
DN_COMMAND("SelPolyline", dn::SelCurveKindCommand(dn::SelCurveKindCommand::Kind::Polyline))
DN_COMMAND("SelVisible", dn::SelCurveKindCommand(dn::SelCurveKindCommand::Kind::Visible))
DN_COMMAND("SelSelfIntersectingCrv", dn::SelCurveKindCommand(dn::SelCurveKindCommand::Kind::SelfIntersecting))
DN_COMMAND("SelSmall", dn::SelSmallCommand())
