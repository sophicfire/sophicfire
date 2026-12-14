// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DimCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/PointInput.h"

namespace dn {

namespace {
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
}  // namespace

Step DimCommand::start(CommandContext& ctx, const std::string& args)
{
    const std::string a = lower(args);
    if (a.find("horizontal") != std::string::npos) m_kind = DimKind::Horizontal;
    else if (a.find("vertical") != std::string::npos) m_kind = DimKind::Vertical;
    m_continue = a.find("continue") != std::string::npos;
    m_plane = ctx.cplane;
    return cont();
}

bool DimCommand::height() const
{
    return m_p2.IsValid() && m_kind != DimKind::Horizontal && m_kind != DimKind::Vertical && isHeight(m_plane, m_p1, m_p2);
}

Prompt DimCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::First: p.text = "First dimension point"; break;
    case Stage::Second: p.text = "Second dimension point"; p.orthoFrom = m_p1; break;
    case Stage::Line:
        if (height()) {
            // Ortho measures on the ground from the foot of the points; a number is the distance out from them.
            p.text = "Dimension line location, or distance from the points";
            p.orthoFrom = m_plane.ClosestPointTo(m_p1);
        } else {
            p.text = "Dimension line location";
        }
        break;
    case Stage::Next: p.text = "Next dimension point. Press Enter when done"; p.orthoFrom = m_p2; break;
    }
    return p;
}

std::unique_ptr<ON_DimLinear> DimCommand::dimWith(const ON_3dPoint& p) const
{
    if (m_stage == Stage::Line) return makeLinearDimension(m_kind, m_plane, m_p1, m_p2, p);
    if (m_stage != Stage::Next) return nullptr;
    // On from the last point, the line where the last one's was.
    if (m_made == DimKind::Aligned) {
        ON_3dVector along = m_plane.ClosestPointTo(p) - m_plane.ClosestPointTo(m_p2);
        if (!along.Unitize()) return nullptr;
        const ON_3dVector left = ON_CrossProduct(m_plane.zaxis, along);
        return makeLinearDimension(DimKind::Aligned, m_plane, m_p2, p, m_plane.ClosestPointTo(m_p2) + m_offset * left);
    }
    return makeLinearDimension(m_made, m_plane, m_p2, p, m_linePoint);
}

Step DimCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
        if (m_count > 0) return {Step::State::Done, {}, {}};
        return {Step::State::Cancelled, {}, {}};
    }
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) {
        // A height: a number is how far out the dimension stands (the way the cursor last showed, else -x).
        if (m_stage == Stage::Line && height())
            if (const auto n = parseNumber(in.text)) {
                if (!(*n > 0)) return cont("The distance must be more than 0.");
                const ON_3dVector side = m_heightSide.IsValid() ? m_heightSide : heightSide(m_plane, m_p1, m_p2, m_p1);
                p = m_p1 + *n * side;
            }
        if (!p) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    }
    if (!p) return cont("Pick a point, or type one.");
    ctx.lastPoint = p;
    const double tol = ctx.doc.absoluteTolerance();
    switch (m_stage) {
    case Stage::First:
        m_plane = ctx.cplane;
        m_p1 = *p;
        m_stage = Stage::Second;
        return cont();
    case Stage::Second:
        // Apart in the plane, or one above the other (a height: Dim and DimAligned stand it upright).
        if (p->DistanceTo(m_p1) <= tol ||
            (m_plane.ClosestPointTo(*p).DistanceTo(m_plane.ClosestPointTo(m_p1)) <= tol &&
             (m_kind == DimKind::Horizontal || m_kind == DimKind::Vertical)))
            return cont("The two points must differ.");
        m_p2 = *p;
        m_stage = Stage::Line;
        return cont();
    case Stage::Line:
    case Stage::Next: {
        auto d = dimWith(*p);
        if (!d) return cont("These points make no length to dimension.");
        if (m_stage == Stage::Line) {
            // What Continue goes on with: the kind taken and where the line lies (a height goes on as heights).
            m_made = isHeight(m_plane, m_p1, m_p2) && m_kind != DimKind::Horizontal && m_kind != DimKind::Vertical
                         ? DimKind::Auto
                         : m_kind == DimKind::Auto ? autoDirection(m_plane, m_p1, m_p2, *p) : m_kind;
            m_linePoint = m_plane.ClosestPointTo(*p);
            ON_3dVector along = m_plane.ClosestPointTo(m_p2) - m_plane.ClosestPointTo(m_p1);
            along.Unitize();
            m_offset = (m_linePoint - m_plane.ClosestPointTo(m_p1)) * ON_CrossProduct(m_plane.zaxis, along);
        } else {
            m_p1 = m_p2;
            m_p2 = *p;
        }
        if (ObjectId id = ctx.doc.add(*d)) {
            ++m_count;
            ctx.doc.clearSelection();
            ctx.doc.setSelection({id});
        }
        if (!m_continue) return {Step::State::Done, {}, {}};
        m_stage = Stage::Next;
        return cont();
    }
    }
    return cont();
}

Preview DimCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::First || !cursor.IsValid()) return pv;
    pv.markers.push_back(m_stage == Stage::Next ? m_p2 : m_p1);
    if (m_stage == Stage::Second) {
        pv.guides.push_back({m_p1, cursor});
        return pv;
    }
    auto d = dimWith(cursor);
    if (!d) return pv;
    const DimDrawing dr = dimensionDrawing(*d, defaultDimStyle());
    for (const auto& l : dr.lines) pv.shapes.push_back(l);
    for (const auto& a : dr.arrows) pv.shapes.push_back({a[0], a[1], a[2], a[0]});
    pv.readout = dr.text;
    if (m_stage == Stage::Line && height()) {
        // How far out it stands, and which way (kept for a distance typed in).
        m_heightSide = heightSide(m_plane, m_p1, m_p2, cursor);
        char buf[64];
        std::snprintf(buf, sizeof buf, "%s   off %.2f", dr.text.c_str(), (cursor - m_p1) * m_heightSide);
        pv.readout = buf;
    }
    return pv;
}

}  // namespace dn
