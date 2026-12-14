// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "HelixCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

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
std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// Kept while the program runs (docs/commands/helix_spiral.md, item 3).
double s_turns = 10;
bool s_left = false;

}  // namespace

Step HelixCommand::start(CommandContext& ctx, const std::string& args)
{
    m_plane = ctx.cplane;
    m_turns = s_turns;
    m_left = s_left;
    const std::string a = lower(args);
    m_vertical = m_kind == Kind::Helix && a.find("vertical") != std::string::npos;
    m_flat = m_kind == Kind::Spiral && a.find("flat") != std::string::npos;
    return cont();
}

double HelixCommand::axisLength() const { return m_flat ? 0 : m_start.DistanceTo(m_end); }

ON_3dVector HelixCommand::axis(const CommandContext&) const
{
    if (m_flat || !m_end.IsValid()) return m_plane.zaxis;
    ON_3dVector z = m_end - m_start;
    z.Unitize();
    return z;
}

double HelixCommand::turnsFor(double r0, double r1) const
{
    if (!m_pitch) return m_turns;
    const double along = m_flat ? std::abs(r1 - r0) : axisLength();
    return *m_pitch > 0 ? along / *m_pitch : 0;
}

Prompt HelixCommand::prompt() const
{
    Prompt p;
    auto shared = [&]() {
        p.options.push_back({"Turns", m_pitch ? std::string() : num(m_turns)});
        p.options.push_back({"Pitch", m_pitch ? num(*m_pitch) : std::string()});
        p.options.push_back({"ReverseTwist", m_left ? "Yes" : "No"});
    };
    switch (m_stage) {
    case Stage::Start:
        p.text = m_kind == Kind::Helix ? (m_vertical ? "Center of helix base" : "Start of axis") : (m_flat ? "Center of spiral" : "Start of axis");
        if (m_kind == Kind::Helix) p.options.push_back({"Vertical", m_vertical ? "Yes" : "No"});
        else p.options.push_back({"Flat", m_flat ? "Yes" : "No"});
        return p;
    case Stage::End:
        p.text = m_vertical ? "Height" : "End of axis";
        p.orthoFrom = m_start;
        if (m_vertical) p.constrainTo = ON_Line(m_start, m_start + m_plane.zaxis);
        return p;
    case Stage::Radius:
        p.text = m_kind == Kind::Helix ? "Radius and start point" : "First radius (where the spiral starts)";
        shared();
        return p;
    case Stage::Radius2:
        p.text = m_flat ? "Second radius (where the spiral ends)" : "Second radius (at the end of the axis)";
        shared();
        return p;
    case Stage::Value: p.text = "New value for " + m_pending; return p;
    }
    return p;
}

std::optional<HelixSpec> HelixCommand::specWith(const CommandContext& ctx, const std::optional<ON_3dPoint>& p,
                                                std::optional<double> r) const
{
    const ON_3dVector z = axis(ctx);
    const double tol = ctx.doc.absoluteTolerance();
    // Where the curve starts round the axis, and the radius a point gives.
    auto across = [&](const ON_3dPoint& q, ON_3dVector& dir) {
        dir = q - m_start;
        dir -= (dir * z) * z;
        const double d = dir.Length();
        dir.Unitize();
        return d;
    };
    ON_3dVector dir = ON_3dVector::UnsetVector;
    double radius = 0;
    if (p) radius = across(*p, dir);
    else if (r) radius = *r;
    if (!dir.IsValid() || dir.Length() < 0.5) {  // a typed radius: start along the plane's x squared to the axis
        dir = m_startDir.IsValid() ? m_startDir : m_plane.xaxis - (m_plane.xaxis * z) * z;
        if (!dir.Unitize()) dir = m_plane.yaxis - (m_plane.yaxis * z) * z, dir.Unitize();
    }
    HelixSpec s;
    if (m_kind == Kind::Spiral && m_stage == Stage::Radius2) {
        s.r0 = m_r0;
        s.r1 = radius;
        dir = m_startDir;
    } else {
        s.r0 = s.r1 = radius;
        if (m_kind == Kind::Spiral) s.r1 = radius;  // the second radius not known yet: drawn as a helix for now
    }
    s.frame = ON_Plane(m_start, dir, ON_CrossProduct(z, dir));
    s.length = axisLength();
    s.turns = turnsFor(s.r0, s.r1);
    s.left = m_left;
    if (!(s.turns > 0) || std::max(s.r0, s.r1) <= tol || s.r0 < 0 || s.r1 < 0) return std::nullopt;
    if (!(s.length > tol) && std::abs(s.r1 - s.r0) <= tol) return std::nullopt;
    return s;
}

Step HelixCommand::make(CommandContext& ctx, const HelixSpec& s)
{
    auto c = helixCurve(s, ctx.doc.absoluteTolerance());
    if (!c) return cont("These values make no curve.");
    const ObjectId id = ctx.doc.add(*c);
    ctx.doc.clearSelection();
    if (id) ctx.doc.setSelection({id});
    s_turns = s.turns;
    s_left = m_left;
    return {Step::State::Done, {}, {}};
}

bool HelixCommand::option(const std::string& typed)
{
    if (m_stage == Stage::Start) {
        if (m_kind == Kind::Helix && isOption(typed, "Vertical")) return m_vertical = !m_vertical, true;
        if (m_kind == Kind::Spiral && isOption(typed, "Flat")) return m_flat = !m_flat, true;
        return false;
    }
    if (m_stage != Stage::Radius && m_stage != Stage::Radius2) return false;
    if (isOption(typed, "ReverseTwist")) return m_left = !m_left, true;
    for (const char* n : {"Turns", "Pitch"})
        if (isOption(typed, n)) {
            m_pending = n;
            m_back = m_stage;
            m_stage = Stage::Value;
            return true;
        }
    return false;
}

Step HelixCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    const double tol = ctx.doc.absoluteTolerance();
    if (m_stage == Stage::Value) {
        m_stage = m_back;
        const auto n = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (!n || !(*n > 0)) return cont(m_pending == "Turns" ? "The number of turns must be more than 0." : "The pitch must be more than 0.");
        if (m_pending == "Turns") {
            m_turns = *n;
            m_pitch.reset();
        } else {
            m_pitch = *n;
        }
        return cont();
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text && option(in.text)) return cont();
    std::optional<ON_3dPoint> point;
    std::optional<double> number;
    if (in.kind == Input::Kind::Point) point = in.point;
    else if (in.kind == Input::Kind::Text) {
        number = parseNumber(in.text);
        if (!number) point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!number && !point) return cont("Unknown input: \"" + in.text + "\"");
    }
    if (point) ctx.lastPoint = point;
    switch (m_stage) {
    case Stage::Start:
        if (!point) return cont("Pick a point.");
        m_plane = ctx.cplane;
        m_start = *point;
        m_stage = m_flat ? Stage::Radius : Stage::End;
        return cont();
    case Stage::End: {
        ON_3dPoint e;
        if (number) {
            if (!m_vertical) return cont("Pick the end of the axis.");
            e = m_start + *number * m_plane.zaxis;
        } else {
            e = *point;
            if (m_vertical) e = m_start + ((e - m_start) * m_plane.zaxis) * m_plane.zaxis;
        }
        if (e.DistanceTo(m_start) <= tol) return cont("The axis must have a length.");
        m_end = e;
        m_stage = Stage::Radius;
        return cont();
    }
    case Stage::Radius: {
        if (number && !(*number > tol)) return cont("The radius must be more than 0.");
        if (m_kind == Kind::Spiral) {
            // Keep the first radius and where it starts; the second comes next.
            const ON_3dVector z = axis(ctx);
            ON_3dVector dir = ON_3dVector::UnsetVector;
            double r = number ? *number : 0;
            if (point) {
                dir = *point - m_start;
                dir -= (dir * z) * z;
                r = dir.Length();
                dir.Unitize();
            }
            if (!(r > tol)) return cont("The radius must be more than 0.");
            if (!dir.IsValid() || dir.Length() < 0.5) {
                dir = m_plane.xaxis - (m_plane.xaxis * z) * z;
                if (!dir.Unitize()) dir = m_plane.yaxis - (m_plane.yaxis * z) * z, dir.Unitize();
            }
            m_r0 = r;
            m_startDir = dir;
            m_stage = Stage::Radius2;
            return cont();
        }
        const auto s = specWith(ctx, point, number);
        if (!s) return cont("These values make no curve.");
        return make(ctx, *s);
    }
    case Stage::Radius2: {
        if (number && *number < 0) return cont("The radius cannot be less than 0.");
        const auto s = specWith(ctx, point, number);
        if (!s) return cont(m_flat ? "The two radii must differ." : "These values make no curve.");
        return make(ctx, *s);
    }
    case Stage::Value: break;
    }
    return cont();
}

Preview HelixCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::Start) return pv;
    pv.markers.push_back(m_start);
    if (m_stage == Stage::End) {
        if (cursor.IsValid()) {
            ON_3dPoint e = cursor;
            if (m_vertical) e = m_start + ((e - m_start) * m_plane.zaxis) * m_plane.zaxis;
            pv.guides.push_back({m_start, e});
        }
        return pv;
    }
    if (!m_flat) pv.guides.push_back({m_start, m_end});
    if ((m_stage != Stage::Radius && m_stage != Stage::Radius2) || !cursor.IsValid()) return pv;
    // The radius the cursor gives, as a dashed line out from the axis and a dashed circle round it (at the axis's start
    // for the first radius, at its end for a spiral's second), with its size in the readout: so there is always
    // something to see, even before the curve can be drawn (a flat spiral with one radius).
    const ON_3dVector z = axis(ctx);
    const ON_3dPoint centre = (m_stage == Stage::Radius2 && !m_flat) ? m_end : m_start;
    ON_3dVector out = cursor - centre;
    out -= (out * z) * z;
    const double r = out.Length();
    if (r > ctx.doc.absoluteTolerance()) {
        ON_3dVector u = out / r, w = ON_CrossProduct(z, u);
        pv.guides.push_back({centre, centre + out});
        std::vector<ON_3dPoint> ring;
        for (int i = 0; i <= 72; ++i) {
            const double a = 2 * ON_PI * i / 72;
            ring.push_back(centre + r * (std::cos(a) * u + std::sin(a) * w));
        }
        pv.guides.push_back(ring);
        char buf[48];
        std::snprintf(buf, sizeof buf, "R %.2f", r);
        pv.readout = buf;
    }
    if (m_stage == Stage::Radius2) {  // where the first radius starts
        pv.guides.push_back({m_start, m_start + m_r0 * m_startDir});
    }
    const auto s = specWith(ctx, cursor, std::nullopt);
    if (!s) return pv;
    if (auto c = helixFit(*s, 8)) pv.curves.push_back(std::shared_ptr<const ON_Curve>(c.release()));
    return pv;
}

}  // namespace dn
