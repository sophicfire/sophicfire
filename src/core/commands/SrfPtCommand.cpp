// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SrfPtCommand.h"

#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

}  // namespace

std::unique_ptr<ON_Brep> cornerSurface(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
{
    // Degree 1 both ways, 2 x 2 control points: the corners themselves.
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    for (int i = 0; i < 2; ++i) {
        s->SetKnot(0, i, double(i));
        s->SetKnot(1, i, double(i));
    }
    s->SetCV(0, 0, a);
    s->SetCV(1, 0, b);
    s->SetCV(1, 1, c);
    s->SetCV(0, 1, d.IsValid() ? d : c);  // three corners: the side from c back round shrinks to c
    auto brep = std::make_unique<ON_Brep>();
    ON_Surface* srf = s;
    if (!brep->Create(srf) || !brep->IsValid()) {
        delete srf;
        return nullptr;
    }
    return brep;
}

Prompt SrfPtCommand::prompt() const
{
    static const char* names[] = {"First corner of surface", "Second corner of surface", "Third corner of surface",
                                  "Fourth corner of surface. Press Enter for three corners"};
    return {names[std::min<size_t>(m_points.size(), 3)], {}};
}

Step SrfPtCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step SrfPtCommand::make(CommandContext& ctx)
{
    auto b = m_points.size() == 4 ? cornerSurface(m_points[0], m_points[1], m_points[2], m_points[3])
                                  : cornerSurface(m_points[0], m_points[1], m_points[2]);
    if (!b) {
        m_points.pop_back();
        return cont(prompt(), "Those corners do not make a surface; pick another.");
    }
    ctx.doc.add(*b);
    return {Step::State::Done, {}, {}};
}

Step SrfPtCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (m_points.size() == 3) return make(ctx);
        return {Step::State::Cancelled, {}, {}};
    }
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    ctx.lastPoint = p;
    const double tol = ctx.doc.absoluteTolerance();
    for (const ON_3dPoint& q : m_points)
        if (q.DistanceTo(*p) <= tol) return cont(prompt(), "That point repeats a corner; pick another.");
    if (m_points.size() == 2) {
        // The third corner must not lie on the line through the first two.
        const ON_3dVector u = m_points[1] - m_points[0], v = *p - m_points[0];
        if (ON_CrossProduct(u, v).Length() <= tol * u.Length()) return cont(prompt(), "The three corners are on one line; pick another.");
    }
    m_points.push_back(*p);
    if (m_points.size() == 4) return make(ctx);
    return cont(prompt());
}

Preview SrfPtCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_points.empty() || !cursor.IsValid()) return pv;
    pv.markers = m_points;
    PreviewPolyline outline = m_points;
    outline.push_back(cursor);
    if (outline.size() >= 3) outline.push_back(outline.front());  // the edges round the would-be surface
    pv.shapes = {outline};
    return pv;
}

}  // namespace dn
