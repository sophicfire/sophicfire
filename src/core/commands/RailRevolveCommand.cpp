// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RailRevolveCommand.h"

#include <algorithm>
#include <cctype>

#include "core/PointInput.h"
#include "core/RailRevolve.h"

namespace dn {

namespace {

bool s_scaleHeight = false;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const ON_Curve* curveOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

Prompt RailRevolveCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Profile: p.text = "Select the profile curve (one end at the rail)", p.pickCurve = true; break;
    case Stage::Rail: p.text = "Select the rail curve", p.pickCurve = true; break;
    case Stage::AxisStart: p.text = "Start of the axis"; break;
    case Stage::AxisEnd: p.text = "End of the axis", p.orthoFrom = m_axisStart; break;
    }
    p.options = {{"ScaleHeight", m_scaleHeight ? "Yes" : "No"}};
    return p;
}

Step RailRevolveCommand::start(CommandContext& ctx, const std::string&)
{
    ctx.doc.clearSelection();
    m_scaleHeight = s_scaleHeight;
    return cont(prompt());
}

Step RailRevolveCommand::input(CommandContext& ctx, const Input& typed)
{
    // Typed coordinates for the axis are points.
    Input in = typed;
    if ((m_stage == Stage::AxisStart || m_stage == Stage::AxisEnd) && in.kind == Input::Kind::Text)
        if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) in = Input::picked(*p);
    if (in.kind == Input::Kind::Escape) {
        ctx.doc.clearSelection();
        return {Step::State::Cancelled, {}, {}};
    }
    if (in.kind == Input::Kind::Text) {
        std::string t = in.text;
        std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (!t.empty() && std::string("scaleheight").rfind(t, 0) == 0) {
            m_scaleHeight = !m_scaleHeight;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind == Input::Kind::Enter) {
        ctx.doc.clearSelection();
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Profile || m_stage == Stage::Rail) {
        if (in.kind != Input::Kind::Curve || !curveOf(ctx, in.object)) return cont(prompt(), "Click a curve.");
        if (m_stage == Stage::Profile) {
            m_profile = in.object;
            m_stage = Stage::Rail;
            ctx.doc.setSelection({m_profile});
            return cont(prompt());
        }
        if (in.object == m_profile) return cont(prompt(), "Pick another curve for the rail.");
        m_rail = in.object;
        m_stage = Stage::AxisStart;
        ctx.doc.setSelection({m_profile, m_rail});
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Point) return cont(prompt(), "Click a point.");
    if (m_stage == Stage::AxisStart) {
        m_axisStart = in.point;
        ctx.lastPoint = m_axisStart;
        m_stage = Stage::AxisEnd;
        return cont(prompt());
    }
    if (in.point.DistanceTo(m_axisStart) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The axis needs two different points.");
    const ON_Curve *profile = curveOf(ctx, m_profile), *rail = curveOf(ctx, m_rail);
    if (!profile || !rail) return {Step::State::Cancelled, {}, "The curves are gone."};
    RailRevolveResult r = railRevolve(*profile, *rail, ON_Line(m_axisStart, in.point), m_scaleHeight, ctx.doc.absoluteTolerance());
    if (!r.brep) return cont(prompt(), r.why);
    s_scaleHeight = m_scaleHeight;
    const Object* o = ctx.doc.find(m_profile);
    const ON_Plane frame = o->frame;
    ctx.doc.setSelection({ctx.doc.add(*r.brep, o->layer, &frame)});
    return {Step::State::Done, {}, "Surface made."};
}

Preview RailRevolveCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage != Stage::AxisEnd || !cursor.IsValid()) return pv;
    pv.markers = {m_axisStart};
    pv.guides.push_back({m_axisStart, cursor});
    const ON_Curve *profile = curveOf(ctx, m_profile), *rail = curveOf(ctx, m_rail);
    if (!profile || !rail || cursor.DistanceTo(m_axisStart) <= ctx.doc.absoluteTolerance()) return pv;
    // A few of the profiles as they would sit along the rail.
    const ON_Line axis(m_axisStart, cursor);
    const ON_Interval d = rail->Domain();
    for (int i = 0; i < 12; ++i)
        if (auto c = railRevolveSection(*profile, *rail, axis, m_scaleHeight, d.ParameterAt(i / 12.0)))
            pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
    pv.highlight = true;
    return pv;
}

}  // namespace dn
