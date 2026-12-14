// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PyramidCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/PointInput.h"
#include "core/commands/LastHeight.h"
#include "core/RoundSolids.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

}  // namespace

PyramidCommand::PyramidCommand(bool truncated) : m_truncated(truncated) { m_base.setBaseOnly(); }

double PyramidCommand::fromAxis(const ON_3dPoint& p) const
{
    ON_3dVector v = p - m_center;
    v -= (v * m_normal) * m_normal;
    return v.Length();
}

std::vector<ON_3dPoint> PyramidCommand::bottomFor(double h) const
{
    std::vector<ON_3dPoint> out = m_corners;
    if (m_bothSides)
        for (ON_3dPoint& p : out) p -= h * m_normal;
    return out;
}

Prompt PyramidCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Height) {
        p.text = heightPromptText(name(), "Height", "width");
        ON_3dPoint from = m_corners[0];
        if (m_lastPoint) from = *m_lastPoint - ((*m_lastPoint - m_center) * m_normal) * m_normal;
        p.constrainTo = ON_Line(from, from + m_normal);
        p.orthoFrom = m_center;
        if (m_truncated) p.options = {{"BothSides", m_bothSides ? "Yes" : "No"}};
    } else {
        p.text = m_diameter ? "Top diameter" : "Top radius";
        p.options = {{m_diameter ? "Radius" : "Diameter", {}}};
        if (m_height) p.orthoFrom = m_center + *m_height * m_normal;
    }
    return p;
}

Step PyramidCommand::start(CommandContext& ctx, const std::string& args) { return baseStep(ctx, m_base.start(ctx, args)); }

Step PyramidCommand::baseStep(const CommandContext& ctx, Step s)
{
    if (s.state != Step::State::Done) return s;
    if (m_base.base().size() < 3) return {Step::State::Cancelled, {}, {}};
    m_corners = m_base.base();
    ON_3dVector sum = ON_3dVector::ZeroVector;
    for (const ON_3dPoint& p : m_corners) sum += ON_3dVector(p);
    m_center = ON_3dPoint(sum / double(m_corners.size()));
    m_normal = ON_CrossProduct(m_corners[0] - m_center, m_corners[1] - m_center);
    m_normal.Unitize();
    // Up is the construction plane's side.
    if (m_normal * ctx.cplane.zaxis < -1e-12) {
        std::reverse(m_corners.begin(), m_corners.end());
        m_normal = -m_normal;
    }
    m_radius = m_center.DistanceTo(m_corners[0]);
    m_stage = Stage::Height;
    return cont(prompt());
}

Step PyramidCommand::acceptHeight(CommandContext& ctx, double h)
{
    if (std::abs(h) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The height must not be zero.");
    m_height = h;
    rememberHeight(name(), h);
    if (m_truncated) {
        m_stage = Stage::Top;
        return cont(prompt());
    }
    return make(ctx, 0);
}

Step PyramidCommand::acceptTop(CommandContext& ctx, double r)
{
    const double tol = ctx.doc.absoluteTolerance();
    if (std::abs(r) <= tol) return cont(prompt(), "The top radius must not be zero: use Pyramid for a point at the top.");
    if (r < 0) return cont(prompt(), "The radius must be greater than zero.");
    return make(ctx, r / m_radius);
}

Step PyramidCommand::make(CommandContext& ctx, double scale)
{
    const double tol = ctx.doc.absoluteTolerance();
    auto b = m_truncated ? truncatedPyramidSolid(bottomFor(*m_height), fullHeight(*m_height), scale, tol)
                         : pyramidSolid(m_corners, *m_height, tol);
    if (!b) return {Step::State::Cancelled, {}, std::string("The ") + name() + " could not be made."};
    if (const ObjectId id = ctx.doc.add(*b)) {
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
    }
    return {Step::State::Done, {}, {}};
}

Step PyramidCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_stage == Stage::Base) {
        if (in.kind == Input::Kind::Point) m_lastPoint = in.point;
        else if (in.kind == Input::Kind::Text)
            if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) m_lastPoint = p;
        return baseStep(ctx, m_base.input(ctx, in));
    }
    if (in.kind == Input::Kind::Escape || (in.kind == Input::Kind::Enter && m_stage != Stage::Height)) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {  // batch 27B: the last height, the first time the base's width (one side)
        const double side = (m_cursor && heightTo(*m_cursor) < 0) ? -1 : 1;
        return acceptHeight(ctx, side * enterHeight(name(), m_corners[0].DistanceTo(m_corners[1])));
    }
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) point = in.point;
    else if (in.kind != Input::Kind::Text) return cont(prompt());
    if (!point) {
        if (m_stage == Stage::Height && m_truncated && isOption(in.text, "bothsides")) {
            m_bothSides = !m_bothSides;
            return cont(prompt());
        }
        if (m_stage == Stage::Top && isOption(in.text, m_diameter ? "radius" : "diameter")) {
            m_diameter = !m_diameter;
            return cont(prompt());
        }
        if (auto n = parseNumber(in.text)) {
            if (m_stage == Stage::Top) return acceptTop(ctx, m_diameter ? *n / 2 : *n);
            const double side = (m_cursor && heightTo(*m_cursor) < 0) ? -1 : 1;
            return acceptHeight(ctx, side * *n);
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = point;
    }
    if (m_stage == Stage::Height) return acceptHeight(ctx, heightTo(*point));
    return acceptTop(ctx, fromAxis(*point));
}

Preview PyramidCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (m_stage == Stage::Base) return m_base.preview(ctx, cursor);
    Preview pv;
    if (!cursor.IsValid()) return pv;
    m_cursor = cursor;
    const double h = m_stage == Stage::Height ? heightTo(cursor) : *m_height;
    const double scale = m_stage == Stage::Top ? fromAxis(cursor) / m_radius : (m_truncated ? 1.0 : 0.0);
    const std::vector<ON_3dPoint> bottom = bottomFor(h);
    const ON_3dVector up = fullHeight(h) * m_normal;
    ON_3dVector sum = ON_3dVector::ZeroVector;
    for (const ON_3dPoint& p : bottom) sum += ON_3dVector(p);
    const ON_3dPoint c(sum / double(bottom.size()));
    PreviewPolyline base = bottom, top;
    base.push_back(bottom.front());
    pv.shapes.push_back(base);
    for (const ON_3dPoint& p : bottom) {
        const ON_3dPoint q = c + up + scale * (p - c);
        pv.shapes.push_back({p, q});
        top.push_back(q);
    }
    if (m_truncated) {
        top.push_back(top.front());
        pv.shapes.push_back(top);
    }
    const double value = m_stage == Stage::Top ? fromAxis(cursor) : std::abs(fullHeight(h));
    pv.readout = lengthText(ctx.doc, m_stage == Stage::Top && m_diameter ? 2 * value : value);
    return pv;
}

}  // namespace dn
