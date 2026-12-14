// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RoundSolidCommand.h"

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

// The circle as a preview shape.
PreviewPolyline ringShape(const ON_Circle& c, double radius, const ON_3dVector& shift = ON_3dVector::ZeroVector)
{
    return circleGuide(c.Center() + shift, c.Normal(), c.Plane().xaxis, radius);
}

}  // namespace

RoundSolidCommand::RoundSolidCommand(Kind kind) : m_kind(kind)
{
    m_base.setBaseOnly();
    if (kind == Kind::Torus) m_base.setBaseNoun("torus");
    else m_base.setAxisOption();  // batch 29B: Axis=X|Y|Z for Cone, TruncatedCone and Tube
}

const char* RoundSolidCommand::name() const
{
    switch (m_kind) {
    case Kind::Cone: return "Cone";
    case Kind::TruncatedCone: return "TruncatedCone";
    case Kind::Tube: return "Tube";
    case Kind::Torus: return "Torus";
    }
    return "";
}

double RoundSolidCommand::fromAxis(const ON_3dPoint& p) const
{
    const ON_3dVector n = m_circle.Normal();
    ON_3dVector v = p - m_circle.Center();
    v -= (v * n) * n;
    return v.Length();
}

ON_Circle RoundSolidCommand::bottomFor(double h) const
{
    ON_Circle c = m_circle;
    if (m_bothSides) c.Translate(-h * m_circle.Normal());
    return c;
}

Prompt RoundSolidCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Height) {
        p.text = heightPromptText(name(), "Height", "diameter");
        ON_3dPoint from = m_circle.PointAt(0);
        if (m_lastPoint) {
            const ON_3dVector n = m_circle.Normal();
            from = *m_lastPoint - ((*m_lastPoint - m_circle.Center()) * n) * n;
        }
        p.constrainTo = ON_Line(from, from + m_circle.Normal());
        p.orthoFrom = m_circle.Center();
        if (hasBothSides()) p.options = {{"BothSides", m_bothSides ? "Yes" : "No"}};
    } else {
        const char* first = m_kind == Kind::TruncatedCone ? "Top " : m_kind == Kind::Tube ? "Second " : "Tube ";
        p.text = std::string(first) + (m_diameter ? "diameter" : "radius");
        p.options = {{m_diameter ? "Radius" : "Diameter", {}}};
        ON_3dPoint at = m_circle.Center();
        if (m_kind == Kind::TruncatedCone && m_height) at += *m_height * m_circle.Normal();  // the top's centre
        p.orthoFrom = at;
    }
    return p;
}

Step RoundSolidCommand::start(CommandContext& ctx, const std::string& args) { return baseStep(ctx, m_base.start(ctx, args)); }

Step RoundSolidCommand::baseStep(const CommandContext& ctx, Step s)
{
    if (s.state != Step::State::Done) return s;
    if (!m_base.base()) return {Step::State::Cancelled, {}, {}};
    m_circle = *m_base.base();
    // Up is the construction plane's side (a circle through three points may face either way).
    if (m_circle.Normal() * ctx.cplane.zaxis < -1e-12) m_circle.plane.Flip();
    m_stage = (m_kind == Kind::Tube || m_kind == Kind::Torus) ? Stage::Radius : Stage::Height;
    return cont(prompt());
}

Step RoundSolidCommand::acceptHeight(CommandContext& ctx, double h)
{
    if (std::abs(h) <= ctx.doc.absoluteTolerance()) return cont(prompt(), "The height must not be zero.");
    m_height = h;
    rememberHeight(name(), h);
    if (m_kind == Kind::TruncatedCone) {
        m_stage = Stage::Radius;
        return cont(prompt());
    }
    return make(ctx);
}

Step RoundSolidCommand::acceptRadius(CommandContext& ctx, double r)
{
    const double tol = ctx.doc.absoluteTolerance();
    if (m_kind == Kind::TruncatedCone && std::abs(r) <= tol) return cont(prompt(), "The top radius must not be zero: use Cone for a point at the top.");
    if (r <= tol) return cont(prompt(), "The radius must be greater than zero.");
    if (m_kind == Kind::Tube && std::abs(r - m_circle.Radius()) <= tol) return cont(prompt(), "The two radii must differ.");
    if (m_kind == Kind::Torus && r >= m_circle.Radius() - tol) return cont(prompt(), "The tube radius must be smaller than the large radius.");
    m_radius = r;
    if (m_kind == Kind::Tube) {
        m_stage = Stage::Height;
        return cont(prompt());
    }
    return make(ctx);
}

Step RoundSolidCommand::make(CommandContext& ctx)
{
    const double tol = ctx.doc.absoluteTolerance();
    if (m_sink && m_kind != Kind::Tube) {
        PrimitiveShape s;
        s.circle = m_circle;
        if (m_kind == Kind::Cone) {
            s.kind = PrimitiveShape::Kind::Cone;
            s.height = *m_height;
        } else if (m_kind == Kind::TruncatedCone) {
            s.kind = PrimitiveShape::Kind::TruncatedCone;
            s.circle = bottomFor(*m_height);
            s.height = fullHeight(*m_height);
            s.radius2 = *m_radius;
        } else {
            s.kind = PrimitiveShape::Kind::Torus;
            s.radius2 = *m_radius;
        }
        return sendShape(ctx, m_sink, s);
    }
    std::unique_ptr<ON_Brep> b;
    switch (m_kind) {
    case Kind::Cone:
        b = coneSolid(m_circle, *m_height, tol);
        break;
    case Kind::TruncatedCone:
        b = truncatedConeSolid(bottomFor(*m_height), fullHeight(*m_height), *m_radius, tol);
        break;
    case Kind::Tube: {
        ON_Circle outer = bottomFor(*m_height);
        const double big = std::max(outer.Radius(), *m_radius), small = std::min(outer.Radius(), *m_radius);
        outer.radius = big;
        b = tubeSolid(outer, small, fullHeight(*m_height), tol);
        break;
    }
    case Kind::Torus:
        b = torusSolid(m_circle, *m_radius, tol);
        break;
    }
    if (!b) return {Step::State::Cancelled, {}, std::string("The ") + name() + " could not be made."};
    if (const ObjectId id = ctx.doc.add(*b)) {
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
    }
    return {Step::State::Done, {}, {}};
}

Step RoundSolidCommand::input(CommandContext& ctx, const Input& in)
{
    if (m_stage == Stage::Base) {
        if (in.kind == Input::Kind::Point) m_lastPoint = in.point;
        else if (in.kind == Input::Kind::Text)
            if (auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) m_lastPoint = p;
        return baseStep(ctx, m_base.input(ctx, in));
    }
    if (in.kind == Input::Kind::Escape || (in.kind == Input::Kind::Enter && m_stage != Stage::Height)) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {  // batch 27B: the last height, the first time the diameter
        const double side = (m_cursor && heightTo(*m_cursor) < 0) ? -1 : 1;
        return acceptHeight(ctx, side * enterHeight(name(), 2 * m_circle.Radius()));
    }
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) point = in.point;
    else if (in.kind != Input::Kind::Text) return cont(prompt());
    if (!point) {
        if (m_stage == Stage::Height && hasBothSides() && isOption(in.text, "bothsides")) {
            m_bothSides = !m_bothSides;
            return cont(prompt());
        }
        if (m_stage == Stage::Radius && isOption(in.text, m_diameter ? "radius" : "diameter")) {
            m_diameter = !m_diameter;
            return cont(prompt());
        }
        if (auto n = parseNumber(in.text)) {
            if (m_stage == Stage::Radius) return acceptRadius(ctx, m_diameter ? *n / 2 : *n);
            // A typed height goes to the side the cursor is on (a negative one to the other side).
            const double side = (m_cursor && heightTo(*m_cursor) < 0) ? -1 : 1;
            return acceptHeight(ctx, side * *n);
        }
        point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!point) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = point;
    }
    if (m_stage == Stage::Height) return acceptHeight(ctx, heightTo(*point));
    m_lastPoint = point;
    return acceptRadius(ctx, fromAxis(*point));
}

Preview RoundSolidCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    if (m_stage == Stage::Base) return m_base.preview(ctx, cursor);
    Preview pv;
    if (!cursor.IsValid()) return pv;
    m_cursor = cursor;
    const double R = m_circle.Radius();
    const ON_3dVector n = m_circle.Normal();
    // The circle at the bottom and, four times round, the straight side up to `up`.
    auto sides = [&](const ON_Circle& bottom, double topRadius, const ON_3dVector& up) {
        pv.shapes.push_back(ringShape(bottom, bottom.Radius()));
        if (topRadius > 0) pv.shapes.push_back(ringShape(bottom, topRadius, up));
        const ON_3dVector x = bottom.Plane().xaxis, y = bottom.Plane().yaxis;
        for (int k = 0; k < 4; ++k) {
            const double a = k * ON_PI / 2;
            const ON_3dVector d = std::cos(a) * x + std::sin(a) * y;
            pv.shapes.push_back({bottom.Center() + bottom.Radius() * d, bottom.Center() + up + topRadius * d});
        }
    };
    if (m_stage == Stage::Height) {
        const double h = heightTo(cursor);
        const ON_Circle bottom = bottomFor(h);
        const ON_3dVector up = fullHeight(h) * n;
        if (m_kind == Kind::Cone) sides(bottom, 0, up);
        else sides(bottom, R, up);
        if (m_kind == Kind::Tube && m_radius) {
            pv.shapes.push_back(ringShape(bottom, *m_radius));
            pv.shapes.push_back(ringShape(bottom, *m_radius, up));
        }
        pv.readout = lengthText(ctx.doc, std::abs(fullHeight(h)));
        return pv;
    }
    const double r = fromAxis(cursor);
    pv.readout = lengthText(ctx.doc, m_diameter ? 2 * r : r);
    if (m_kind == Kind::TruncatedCone && m_height) {
        sides(bottomFor(*m_height), r, fullHeight(*m_height) * n);
    } else if (m_kind == Kind::Tube) {
        pv.shapes.push_back(ringShape(m_circle, R));
        pv.shapes.push_back(ringShape(m_circle, r));
    } else if (m_kind == Kind::Torus) {
        pv.guides.push_back(ringShape(m_circle, R));
        pv.shapes.push_back(ringShape(m_circle, R + r));
        if (r < R) pv.shapes.push_back(ringShape(m_circle, R - r));
        pv.shapes.push_back(ringShape(m_circle, R, r * n));
        pv.shapes.push_back(ringShape(m_circle, R, -r * n));
        const ON_3dVector x = m_circle.Plane().xaxis;
        pv.shapes.push_back(circleGuide(m_circle.Center() + R * x, ON_CrossProduct(x, n), x, r));
    }
    return pv;
}

}  // namespace dn
