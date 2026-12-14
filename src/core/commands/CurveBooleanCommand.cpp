// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveBooleanCommand.h"

#include <algorithm>
#include <cctype>

#include "core/PointInput.h"

namespace dn {

namespace {
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
}  // namespace

Prompt CurveBooleanCommand::prompt() const
{
    Prompt p;
    if (!m_picking) {
        p.text = "Select curves. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    p.noSnap = true;  // a click inside a region, not on a curve
    p.text = m_picked.empty() ? "Click inside the regions to keep" : "Click more regions (again to drop one). Press Enter when done";
    p.options = {{"DeleteInput", m_deleteInput ? "Yes" : "No"}, {"CombineRegions", m_combine ? "Yes" : "No"}};
    return p;
}

Step CurveBooleanCommand::start(CommandContext& ctx, const std::string&)
{
    std::vector<ObjectId> curves;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) curves.push_back(id);
    if (!curves.empty()) {
        m_curves = curves;
        return choose(ctx);
    }
    return cont();
}

Step CurveBooleanCommand::choose(CommandContext& ctx)
{
    std::vector<const ON_Curve*> cs;
    for (ObjectId id : m_curves)
        if (const Object* o = ctx.doc.find(id))
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) cs.push_back(c);
    if (cs.empty()) return {Step::State::Cancelled, {}, "Select curves."};
    m_regions = std::make_unique<CurveRegions>(cs, ctx.doc.absoluteTolerance());
    if (!m_regions->error().empty()) {
        ctx.doc.clearSelection();
        return {Step::State::Done, {}, m_regions->error() + " Nothing was made."};
    }
    m_picking = true;
    ctx.doc.clearSelection();
    return cont();
}

Step CurveBooleanCommand::make(CommandContext& ctx)
{
    auto outs = m_regions->outlines(m_picked, m_combine);
    std::vector<ObjectId> made;
    for (auto& c : outs)
        if (c)
            if (ObjectId id = ctx.doc.add(*c)) made.push_back(id);
    if (m_deleteInput)
        for (int i : m_regions->curvesUsed(m_picked))
            if (i >= 0 && size_t(i) < m_curves.size()) ctx.doc.remove(m_curves[size_t(i)]);
    ctx.doc.clearSelection();
    if (!made.empty()) ctx.doc.setSelection(made);
    return {Step::State::Done, {}, std::to_string(made.size()) + (made.size() == 1 ? " curve" : " curves") + " made."};
}

Step CurveBooleanCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (!m_picking) {
        if (in.kind != Input::Kind::Enter) return cont("Select curves in a viewport, then press Enter.");
        m_curves.clear();
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) m_curves.push_back(id);
        if (m_curves.empty()) return {Step::State::Cancelled, {}, {}};
        return choose(ctx);
    }
    if (in.kind == Input::Kind::Enter) {
        if (m_picked.empty()) return {Step::State::Cancelled, {}, {}};
        return make(ctx);
    }
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) {
        if (isOption(in.text, "DeleteInput")) return m_deleteInput = !m_deleteInput, cont();
        if (isOption(in.text, "CombineRegions")) return m_combine = !m_combine, cont();
        p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont("Unknown input: \"" + in.text + "\"");
    }
    if (!p) return cont("Click inside a region.");
    // A click on a view's construction plane: taken along the view onto the curves' plane (straight down for a
    // plane parallel to it).
    ON_3dPoint q = *p;
    const ON_Plane& plane = m_regions->plane();
    double t = 0;
    const ON_Line ray(q, q + ctx.cplane.zaxis);
    if (std::abs(ctx.cplane.zaxis * plane.zaxis) > 1e-6 && ON_Intersect(ray, plane, &t)) q = ray.PointAt(t);
    const int r = m_regions->regionAt(q);
    if (r < 0) return cont("That is not inside a closed region.");
    const auto it = std::find(m_picked.begin(), m_picked.end(), r);
    if (it != m_picked.end()) m_picked.erase(it);
    else m_picked.push_back(r);
    return cont();
}

Preview CurveBooleanCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (!m_picking || !m_regions) return pv;
    for (int r : m_picked) {
        auto loops = m_regions->loops(r);
        for (const auto& l : loops) pv.shapes.push_back(l);
        pv.fills.push_back(std::move(loops));
    }
    pv.highlight = true;
    return pv;
}

}  // namespace dn
