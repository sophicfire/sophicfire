// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "BoxCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/PointInput.h"
#include "core/SurfaceTools.h"
#include "core/commands/LastHeight.h"

namespace dn {

namespace {

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && std::string(name).rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

}  // namespace

BoxCommand::BoxCommand() { m_base.setBaseOnly(); }

Prompt BoxCommand::heightPrompt() const
{
    Prompt p;
    p.text = heightPromptText(name(), m_vertical ? "Thickness" : "Height", "width");
    ON_3dPoint mid = m_corners[0];
    for (int i = 1; i < 4; ++i) mid += m_corners[size_t(i)];
    mid /= 4;
    // The height line starts at the base corner given last: in a view looking down the height (the
    // view the base was drawn in), the cursor's distance from that corner is the height.
    ON_3dPoint from = m_corners[2];
    if (m_lastBasePoint) {
        double best = 1e300;
        for (const ON_3dPoint& c : m_corners)
            if (const double d = c.DistanceTo(*m_lastBasePoint); d < best) best = d, from = c;
    }
    p.constrainTo = ON_Line(from, from + m_normal);
    p.orthoFrom = mid;
    p.options = {{"BothSides", m_bothSides ? "Yes" : "No"}};
    return p;
}

Step BoxCommand::start(CommandContext& ctx, const std::string& args)
{
    std::string a = args;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    m_vertical = a.find("vertical") != std::string::npos;
    // Diagonal (the Box toolbar, card B-A): two opposite corners of the box. The second off the construction plane makes
    // the box at once; on it, the two give the base and the height is asked for as usual.
    m_diagonal = a.find("diagonal") != std::string::npos;
    if (m_diagonal) return cont(diagonalPrompt());
    return baseStep(m_base.start(ctx, args));
}

Prompt BoxCommand::diagonalPrompt() const
{
    Prompt p;
    p.text = m_diagonalStart ? "Other end of the diagonal" : "First corner of the box's diagonal";
    return p;
}

std::optional<RectangleCommand::Corners> BoxCommand::diagonalBase(const CommandContext& ctx, const ON_3dPoint& p, double* height) const
{
    const ON_Plane& cp = ctx.cplane;
    const ON_3dVector d = p - *m_diagonalStart;
    const double du = d * cp.xaxis, dv = d * cp.yaxis, dw = d * cp.zaxis;
    const double tol = ctx.doc.absoluteTolerance();
    if (std::abs(du) <= tol || std::abs(dv) <= tol) return std::nullopt;
    const ON_3dPoint o = *m_diagonalStart + std::min(du, 0.0) * cp.xaxis + std::min(dv, 0.0) * cp.yaxis;
    const ON_3dVector x = std::abs(du) * cp.xaxis, y = std::abs(dv) * cp.yaxis;
    if (height) *height = dw;
    return RectangleCommand::Corners{o, o + x, o + x + y, o + y};
}

Step BoxCommand::diagonalInput(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p || !p->IsValid()) return cont(diagonalPrompt(), "Pick a point or type x,y,z.");
    ctx.lastPoint = p;
    if (!m_diagonalStart) {
        m_diagonalStart = *p;
        return cont(diagonalPrompt());
    }
    double h = 0;
    const auto base = diagonalBase(ctx, *p, &h);
    if (!base) return cont(diagonalPrompt(), "The two corners must differ along both directions of the construction plane.");
    m_corners = *base;
    m_cornersSet = m_corners;
    m_normal = ctx.cplane.zaxis;
    m_lastBasePoint = *p;
    if (std::abs(h) > ctx.doc.absoluteTolerance()) return make(ctx, h);
    return cont(heightPrompt());  // flat: the base, then the height
}

Step BoxCommand::baseStep(Step s)
{
    if (s.state != Step::State::Done) return s;
    if (!m_base.base()) return {Step::State::Cancelled, {}, {}};
    m_corners = *m_base.base();
    m_cornersSet = m_corners;
    m_normal = ON_CrossProduct(m_corners[1] - m_corners[0], m_corners[3] - m_corners[0]);
    m_normal.Unitize();
    return cont(heightPrompt());
}

std::array<ON_3dPoint, 8> BoxCommand::cornersFor(double h) const
{
    ON_3dVector shift = ON_3dVector::ZeroVector, up = h * m_normal;
    if (m_bothSides) {
        shift = -up;
        up *= 2;
    }
    std::array<ON_3dPoint, 8> c;
    for (size_t i = 0; i < 4; ++i) {
        c[i] = m_corners[i] + shift;
        c[i + 4] = c[i] + up;
    }
    return c;
}

Step BoxCommand::make(CommandContext& ctx, double h)
{
    const double tol = ctx.doc.absoluteTolerance();
    if (std::abs(h) <= tol) return cont(heightPrompt(), "The height must not be zero.");
    const auto c = cornersFor(h);
    if (m_sink) {
        PrimitiveShape s;
        s.kind = PrimitiveShape::Kind::Box;
        s.corners = c;
        return sendShape(ctx, m_sink, s);
    }
    ON_Polyline pl;
    for (size_t i = 0; i < 4; ++i) pl.Append(c[i]);
    pl.Append(c[0]);
    std::string why;
    auto b = extrudeCurve(ON_PolylineCurve(pl), c[4] - c[0], true, tol, why);
    if (!b || !b->IsSolid()) return {Step::State::Cancelled, {}, "The box could not be made." + (why.empty() ? std::string() : " " + why)};
    const ObjectId id = ctx.doc.add(*b);
    rememberHeight(name(), h);
    if (id) {
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
    }
    return {Step::State::Done, {}, {}};
}

Step BoxCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_diagonal && !m_cornersSet) return diagonalInput(ctx, in);
    if (!m_cornersSet) {
        if (in.kind == Input::Kind::Text && !m_base.base() && isOption(in.text, "vertical")) m_vertical = true;
        if (in.kind == Input::Kind::Text && (isOption(in.text, "corner") || isOption(in.text, "center") || isOption(in.text, "3point")))
            m_vertical = false;
        if (in.kind == Input::Kind::Point) m_lastBasePoint = in.point;
        else if (in.kind == Input::Kind::Text)
            if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) m_lastBasePoint = p;
        return baseStep(m_base.input(ctx, in));
    }
    if (in.kind == Input::Kind::Enter) {
        // The last height (batch 27B); the first time the base's width (its second side): with a square base, a cube.
        const double side = (m_cursor && heightTo(*m_cursor) < 0) ? -1 : 1;
        return make(ctx, side * enterHeight(name(), m_corners[0].DistanceTo(m_corners[3])));
    }
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Point) return make(ctx, heightTo(in.point));
    if (in.kind != Input::Kind::Text) return cont(heightPrompt());
    if (isOption(in.text, "bothsides")) {
        m_bothSides = !m_bothSides;
        return cont(heightPrompt());
    }
    if (auto n = parseNumber(in.text)) {
        // A typed height goes to the side the cursor is on (a negative one to the other side).
        const double side = (m_cursor && heightTo(*m_cursor) < 0) ? -1 : 1;
        return make(ctx, side * *n);
    }
    if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
        ctx.lastPoint = p;
        return make(ctx, heightTo(*p));
    }
    return cont(heightPrompt(), "Unknown input: \"" + in.text + "\"");
}

Preview BoxCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (m_diagonal && !m_cornersSet) {
        Preview pv;
        if (!m_diagonalStart || !cursor.IsValid()) return pv;
        pv.markers.push_back(*m_diagonalStart);
        double h = 0;
        if (const auto c = diagonalBase(ctx, cursor, &h)) {
            const ON_3dVector up = h * ctx.cplane.zaxis;
            pv.shapes.push_back({(*c)[0], (*c)[1], (*c)[2], (*c)[3], (*c)[0]});
            if (std::abs(h) > ctx.doc.absoluteTolerance()) {
                pv.shapes.push_back({(*c)[0] + up, (*c)[1] + up, (*c)[2] + up, (*c)[3] + up, (*c)[0] + up});
                for (size_t i = 0; i < 4; ++i) pv.shapes.push_back({(*c)[i], (*c)[i] + up});
            }
        }
        pv.guides.push_back({*m_diagonalStart, cursor});
        return pv;
    }
    if (!m_cornersSet) return m_base.preview(ctx, cursor);
    Preview pv;
    if (!cursor.IsValid()) return pv;
    m_cursor = cursor;
    const double h = heightTo(cursor);
    const auto c = cornersFor(h);
    pv.shapes.push_back({c[0], c[1], c[2], c[3], c[0]});
    pv.shapes.push_back({c[4], c[5], c[6], c[7], c[4]});
    for (size_t i = 0; i < 4; ++i) pv.shapes.push_back({c[i], c[i + 4]});
    pv.readout = lengthText(ctx.doc, m_bothSides ? 2 * std::abs(h) : std::abs(h));
    return pv;
}

}  // namespace dn
