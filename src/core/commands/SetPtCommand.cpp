// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SetPtCommand.h"

#include <algorithm>
#include <cctype>

#include "core/ControlPoints.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SetPt.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// Kept while the program runs (docs/commands/set_pt.md, items 1 and 3).
SetPtAxes& axes()
{
    static SetPtAxes a;
    return a;
}
bool& alignCPlane()
{
    static bool c = false;
    return c;
}

const char* yesNo(bool b) { return b ? "Yes" : "No"; }

}  // namespace

ON_Plane SetPtCommand::frame(const CommandContext& ctx) const { return m_cplane ? ctx.cplane : ON_xy_plane; }

Prompt SetPtCommand::prompt() const
{
    Prompt p;
    if (!m_choosing) {
        p.text = "Select objects or control points to set. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    p.text = "Location for the points";
    p.options = {{"SetX", yesNo(m_axes.x)}, {"SetY", yesNo(m_axes.y)}, {"SetZ", yesNo(m_axes.z)}, {"Align", m_cplane ? "CPlane" : "World"}};
    return p;
}

Step SetPtCommand::take(CommandContext& ctx)
{
    m_targets = transformTargets(ctx.doc);
    if (m_targets.empty()) return {Step::State::Cancelled, {}, {}};
    m_choosing = true;
    return cont(prompt());
}

Step SetPtCommand::start(CommandContext& ctx, const std::string&)
{
    m_axes = axes();
    m_cplane = alignCPlane();
    if (!transformTargets(ctx.doc).empty()) return take(ctx);
    return cont(prompt());
}

Step SetPtCommand::finish(CommandContext& ctx, const ON_3dPoint& target)
{
    if (!m_axes.any()) return cont(prompt(), "Turn on at least one of SetX, SetY, SetZ.");
    axes() = m_axes;
    alignCPlane() = m_cplane;
    const double tol = ctx.doc.absoluteTolerance();
    const ON_Plane f = frame(ctx);
    const auto picked = ctx.doc.selectedPoints();
    size_t done = 0;
    std::string problem;
    for (ObjectId id : m_targets) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const bool pointsOnly = movesPointsOnly(ctx.doc, id);
        const std::vector<int>* pts = pointsOnly ? &picked.at(id) : nullptr;
        auto g = setPtGeometry(*o->geometry, pts, target, m_axes, f, tol);
        if (!g) {
            if (problem.empty()) problem = pointsNotMovedWhy();
            continue;
        }
        if (ctx.doc.replace(id, *g)) ++done;
    }
    std::string msg = std::to_string(done) + (done == 1 ? " object set." : " objects set.");
    if (!problem.empty()) msg += " " + problem;
    return {Step::State::Done, {}, msg};
}

Step SetPtCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (!m_choosing) {
        if (in.kind == Input::Kind::Enter) return take(ctx);
        return cont(prompt(), "Select objects or control points, then press Enter.");
    }
    if (in.kind == Input::Kind::Text) {
        const std::string w = lower(in.text);
        if (w == "setx") return m_axes.x = !m_axes.x, cont(prompt());
        if (w == "sety") return m_axes.y = !m_axes.y, cont(prompt());
        if (w == "setz") return m_axes.z = !m_axes.z, cont(prompt());
        if (w == "align") return m_cplane = !m_cplane, cont(prompt());
        if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return finish(ctx, *p);
        return cont(prompt(), "Pick a location, or type one.");
    }
    if (in.kind == Input::Kind::Point) return finish(ctx, in.point);
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    return cont(prompt());
}

Preview SetPtCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_choosing || !cursor.IsValid() || !m_axes.any()) return pv;
    pv.highlight = true;
    const auto picked = ctx.doc.selectedPoints();
    for (ObjectId id : m_targets) {
        const Object* o = ctx.doc.find(id);
        if (!o) continue;
        const std::vector<int>* pts = movesPointsOnly(ctx.doc, id) ? &picked.at(id) : nullptr;
        if (auto g = setPtGeometry(*o->geometry, pts, cursor, m_axes, frame(ctx), ctx.doc.absoluteTolerance()))
            for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
        pv.quiet.push_back(id);
    }
    return pv;
}

}  // namespace dn
