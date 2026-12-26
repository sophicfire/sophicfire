// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtendCommand.h"

#include <algorithm>
#include <cctype>

#include "core/CurveTools.h"
#include "core/DrawPartials.h"
#include "core/PointInput.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

// Type=Natural (arcs round their circle), Line (arcs on along their tangent), Arc (on along the end's circle of
// curvature) or Smooth (the end carried on as smoothly as the curve) as last used; kept while the program runs.
int s_type = 0;
const char* const kTypes[] = {"Natural", "Line", "Arc", "Smooth"};

std::string lowerOf(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {})
{
    return {Step::State::Continue, std::move(p), std::move(msg)};
}

}  // namespace

ExtendCommand::ExtendCommand() : m_type(s_type) {}

Prompt ExtendCommand::prompt() const
{
    Prompt p;
    if (m_arcWay) {
        if (!m_arcId) {
            p.text = "Select curve to extend, near the end to extend";
            p.pickCurve = true;
        } else if (*m_arcWay == int(ArcExtension::Center) && !m_arcCenter) {
            p.text = "Center of arc";
        } else {
            p.text = "End of arc";
        }
        return p;
    }
    if (!m_picking) {
        p.text = "Select boundary curves. Press Enter when done (Enter alone: all curves)";
        p.selectObjects = true;
        return p;
    }
    p.text = "Select curve to extend, near the end to extend. Press Enter when done";
    p.pickCurve = true;
    p.options = {{"Type", kTypes[m_type]}};
    if (!m_done.empty()) p.options.push_back({"Undo", {}});
    return p;
}

Step ExtendCommand::start(CommandContext& ctx, const std::string& args)
{
    // The Extend flyout's "Line" button: Type=Line ("to boundary" keeps the type as last used).
    std::string a = args;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (a == "line") m_type = 1;
    if (a == "smooth") m_type = 3;
    if (a == "arc") m_type = 2;
    if (a.rfind("arc, ", 0) == 0) {  // docs/commands/draw_partials_finish.md: the arc buttons
        m_arcWay = int(a.find("keep") != std::string::npos ? ArcExtension::KeepRadius
                       : a.find("center") != std::string::npos ? ArcExtension::Center
                                                                : ArcExtension::ToPoint);
        return cont(prompt());
    }
    if (!ctx.doc.selected().empty()) return useBoundaries(ctx, ctx.doc.selected());
    return cont(prompt());
}

Step ExtendCommand::useBoundaries(CommandContext& ctx, std::vector<ObjectId> ids)
{
    if (ids.empty())  // Enter alone: every visible curve is a boundary
        for (const Object& o : ctx.doc.objects())
            if (ctx.doc.isSelectable(o)) ids.push_back(o.id);
    m_boundaries.clear();
    for (ObjectId id : ids)
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_boundaries.push_back(id);
    if (m_boundaries.empty()) return {Step::State::Cancelled, {}, "There are no curves to extend to."};
    ctx.doc.setSelection(m_boundaries);  // the boundaries stay highlighted while you pick
    m_picking = true;
    return cont(prompt());
}

Step ExtendCommand::finish(CommandContext& ctx)
{
    s_type = m_type;  // remembered for the next Extend
    ctx.doc.clearSelection();
    const size_t n = m_done.size();
    return {Step::State::Done, {}, n ? std::to_string(n) + (n == 1 ? " curve extended." : " curves extended.") : std::string()};
}

Step ExtendCommand::extend(CommandContext& ctx, ObjectId id, const ON_3dPoint& at)
{
    const double tol = ctx.doc.absoluteTolerance();
    const Object* o = id ? ctx.doc.find(id) : nullptr;
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) return cont(prompt(), "No curve there; click near the end of a curve.");
    std::vector<const ON_Curve*> boundaries;
    for (ObjectId k : m_boundaries)
        if (k != id)  // not to itself
            if (const Object* b = ctx.doc.find(k))
                if (const auto* bc = ON_Curve::Cast(b->geometry.get())) boundaries.push_back(bc);
    // The end nearer the click.
    const bool atEnd = at.DistanceTo(c->PointAtEnd()) < at.DistanceTo(c->PointAtStart());
    std::string why;
    auto longer = m_type >= 2 ? extendCurveTo(*c, atEnd, boundaries, tol, why, m_type == 2 ? ExtendToKind::Arc : ExtendToKind::Smooth)
                              : extendCurve(*c, atEnd, boundaries, tol, why, m_type == 1);
    if (!longer && m_type == 0 && why.find("of the arc") != std::string::npos) why += " Type=Line extends it along its tangent.";
    if (!longer && m_type == 0 && why.find("free-form") != std::string::npos)
        why = "A free-form curve extends with Type=Line, Arc or Smooth.";
    if (!longer) return cont(prompt(), why.empty() ? "That curve cannot be extended." : why);
    Change ch{id, o->geometry};
    if (!ctx.doc.replace(id, *longer)) return cont(prompt(), "The extended curve is not valid.");
    m_done.push_back(ch);
    ctx.doc.setSelection(m_boundaries);
    return cont(prompt());
}

Step ExtendCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_arcWay) return arcInput(ctx, in);
    if (!m_picking) {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return useBoundaries(ctx, ctx.doc.selected());
        return cont(prompt(), "Select boundary curves in a viewport, then press Enter.");
    }
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return finish(ctx);
    if (in.kind == Input::Kind::Text && isOption(in.text, "type")) {
        m_type = (m_type + 1) % 4;
        return cont(prompt());
    }
    for (int k = 0; k < 4 && in.kind == Input::Kind::Text; ++k)  // Type=Arc and the like, or the name alone
        if (lowerOf(in.text) == "type=" + lowerOf(kTypes[k]) || lowerOf(in.text) == lowerOf(kTypes[k])) {
            m_type = k;
            return cont(prompt());
        }
    if (in.kind == Input::Kind::Text && isOption(in.text, "undo")) {
        if (m_done.empty()) return cont(prompt(), "Nothing to undo.");
        const Change ch = m_done.back();
        m_done.pop_back();
        ctx.doc.replace(ch.id, *ch.before);
        ctx.doc.setSelection(m_boundaries);
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Curve) return cont(prompt(), "Click near the end of a curve to extend.");
    return extend(ctx, ObjectId(in.object), in.point);
}

Step ExtendCommand::arcInput(CommandContext& ctx, const Input& in)
{
    const double tol = ctx.doc.absoluteTolerance();
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
        if (in.kind == Input::Kind::Enter && !m_done.empty()) return finish(ctx);
        return m_done.empty() ? Step{Step::State::Cancelled, {}, {}} : finish(ctx);
    }
    if (!m_arcId) {
        const Object* o = in.kind == Input::Kind::Curve && in.object ? ctx.doc.find(ObjectId(in.object)) : nullptr;
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return cont(prompt(), "Click near the end of a curve to extend.");
        if (c->IsClosed()) return cont(prompt(), "A closed curve has no end to extend.");
        m_arcId = o->id;
        m_arcAtEnd = in.point.DistanceTo(c->PointAtEnd()) < in.point.DistanceTo(c->PointAtStart());
        return cont(prompt());
    }
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) return cont(prompt(), "Pick a point.");
    if (*m_arcWay == int(ArcExtension::Center) && !m_arcCenter) {
        m_arcCenter = *p;
        return cont(prompt());
    }
    const Object* o = ctx.doc.find(m_arcId);
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) return {Step::State::Cancelled, {}, {}};
    std::string why;
    auto longer = extendByArc(*c, m_arcAtEnd, ArcExtension(*m_arcWay), *p, m_arcCenter.value_or(*p), tol, why);
    if (!longer) {
        if (*m_arcWay == int(ArcExtension::KeepRadius) && why.find("straight") != std::string::npos) {
            m_arcId = 0;  // pick another curve
        }
        return cont(prompt(), why);
    }
    Change ch{m_arcId, o->geometry};
    if (!ctx.doc.replace(m_arcId, *longer)) return cont(prompt(), "The extended curve is not valid.");
    m_done.push_back(ch);
    return finish(ctx);
}

Preview ExtendCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_arcWay || !m_arcId || !cursor.IsValid()) return pv;
    if (*m_arcWay == int(ArcExtension::Center) && !m_arcCenter) return pv;
    const Object* o = ctx.doc.find(m_arcId);
    const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    if (!c) return pv;
    std::string why;
    std::optional<ON_Arc> arc;
    if (extendByArc(*c, m_arcAtEnd, ArcExtension(*m_arcWay), cursor, m_arcCenter.value_or(cursor), ctx.doc.absoluteTolerance(), why, &arc) && arc) {
        pv.shapes.push_back(arcGuide(arc->Center(), arc->Normal(), arc->StartPoint() - arc->Center(), arc->Radius(), arc->AngleRadians()));
        pv.readout = "R " + lengthText(ctx.doc, arc->Radius());
        if (m_arcCenter) pv.markers.push_back(arc->Center());
    }
    return pv;
}

}  // namespace dn
