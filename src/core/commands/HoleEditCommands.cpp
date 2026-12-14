// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "HoleEditCommands.h"
#include "core/commands/PickedParts.h"  // card 37E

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

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

const ON_Brep* brepOf(const CommandContext& ctx, ObjectId id)
{
    const Object* o = ctx.doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

}  // namespace

HoleEditCommand::HoleEditCommand(Kind kind) : m_kind(kind), m_copy(kind == Kind::Copy) {}

const char* HoleEditCommand::name() const
{
    switch (m_kind) {
    case Kind::Move: return "MoveHole";
    case Kind::Copy: return "CopyHole";
    case Kind::Rotate: return "RotateHole";
    case Kind::Array: return "ArrayHole";
    case Kind::Polar: return "ArrayHolePolar";
    }
    return "";
}

Prompt HoleEditCommand::prompt() const
{
    Prompt p;
    const OptionState copy{"Copy", m_copy ? "Yes" : "No"};
    switch (m_stage) {
    case Stage::Holes:
        p.text = m_holes.empty() ? "Edge of the hole" : "Edge of another hole of the same solid. Press Enter when done";
        p.pickEdges = true;
        if (m_kind == Kind::Move || m_kind == Kind::Rotate) p.options = {copy};
        break;
    case Stage::Base: p.text = "Point to move from"; p.options = {copy}; break;
    case Stage::Target: p.text = "Point to move to"; p.orthoFrom = m_base; p.options = {copy}; break;
    case Stage::Centre:
        p.text = m_kind == Kind::Polar ? "Centre of the array" : "Centre of rotation";
        // Batch 30C: a hole in a cylindrical face turns about the cylinder's axis.
        if (!m_holes.empty() && m_holes[0].curved) p.text += " (a point on the axis; Enter: the cylinder's own axis)";
        break;
    case Stage::Angle: p.text = "Angle in degrees, or a point"; p.options = {copy}; break;
    case Stage::CountX: p.text = "Number of holes in X <" + number(m_nx) + ">"; break;
    case Stage::CountY: p.text = "Number of holes in Y <" + number(m_ny) + ">"; break;
    case Stage::SpaceX: p.text = "Spacing in X (a number, or a point) <" + number(m_dx) + ">"; break;
    case Stage::SpaceY: p.text = "Spacing in Y (a number, or a point) <" + number(m_dy) + ">"; break;
    case Stage::Count: p.text = "Number of holes, the first one included <" + number(m_count) + ">"; break;
    case Stage::TotalAngle: p.text = "Angle to fill <360>"; break;
    }
    return p;
}

Step HoleEditCommand::start(CommandContext& ctx, const std::string& args)
{
    if (lower(args).find("copy") != std::string::npos) m_copy = true;
    // Card 37E: the holes' edges picked before it (select_parts, Ctrl+Shift click) are taken as if clicked.
    Step last = cont(prompt());
    for (const Input& in : pickedPartInputs(ctx, true, true)) {
        last = input(ctx, in);
        if (last.state != Step::State::Continue) break;
    }
    return last;
}

ON_3dVector HoleEditCommand::along(const ON_3dVector& v) const
{
    const ON_3dVector n = m_holes[0].plane.zaxis;
    ON_3dVector w = v - (v * n) * n;
    if (!w.Unitize()) return ON_3dVector::ZeroVector;
    return w;
}

ON_Xform HoleEditCommand::turn(double radians) const
{
    ON_Xform x;
    x.Rotation(radians, m_holes[0].turnAxis, m_centre);  // a planar face's normal, a cylindrical face's axis (batch 30C)
    return x;
}

double HoleEditCommand::angleTo(const ON_3dPoint& p) const
{
    const ON_3dVector n = m_holes[0].turnAxis;
    ON_3dVector a = m_holes[0].centre - m_centre, b = p - m_centre;
    a -= (a * n) * n;
    b -= (b * n) * n;
    if (!a.Unitize() || !b.Unitize()) return 0;
    return std::atan2(ON_CrossProduct(a, b) * n, a * b);
}

std::vector<ON_Xform> HoleEditCommand::grid(double dx, double dy) const
{
    std::vector<ON_Xform> out;
    for (int j = 0; j < m_ny; ++j)
        for (int i = 0; i < m_nx; ++i)
            if (i || j) out.push_back(ON_Xform::TranslationTransformation(i * dx * m_ux + j * dy * m_uy));
    return out;
}

std::vector<ON_Xform> HoleEditCommand::ring(int count, double degrees) const
{
    std::vector<ON_Xform> out;
    const bool full = std::abs(std::abs(degrees) - 360) < 1e-9;
    const double step = count > 1 ? degrees * ON_PI / 180 / (full ? count : count - 1) : 0;
    for (int k = 1; k < count; ++k) out.push_back(turn(k * step));
    return out;
}

Step HoleEditCommand::afterHoles()
{
    switch (m_kind) {
    case Kind::Move:
    case Kind::Copy: m_stage = Stage::Base; break;
    case Kind::Rotate:
    case Kind::Polar: m_stage = Stage::Centre; break;
    case Kind::Array: {
        m_stage = Stage::CountX;
        const double size = m_holes[0].profile->BoundingBox().Diagonal().Length();
        m_dx = m_dy = std::round(2 * size * 1000) / 1000;
        break;
    }
    }
    return cont(prompt());
}

Step HoleEditCommand::finish(CommandContext& ctx, const std::vector<ON_Xform>& places, bool keep)
{
    const ON_Brep* b = brepOf(ctx, m_object);
    if (!b) return {Step::State::Cancelled, {}, {}};
    HoleEditResult r = placeHoles(*b, m_holes, places, keep, ctx.doc.absoluteTolerance());
    if (!r.brep) {
        // Batch 30C: through holes across a shaft all meet at its axis, which the solid boolean cannot join.
        const bool across = std::any_of(m_holes.begin(), m_holes.end(), [](const HoleShape& h) { return h.curved && h.depth <= 0; });
        if (across && places.size() > 1)
            return cont(prompt(), r.why + " Through holes across a shaft meet at its axis, which cannot be joined: for a ring use "
                                         "blind holes (RoundHole Depth= less than the shaft's radius), or 2 through holes at 90 degrees.");
        return cont(prompt(), r.why);
    }
    ctx.doc.replace(m_object, *r.brep);
    // Batch 32A: a move or rotate (without Copy) says what it did, not "hole made".
    const bool moved = !keep && (m_kind == Kind::Move || m_kind == Kind::Rotate);
    const char* verb = m_kind == Kind::Rotate ? " rotated." : " moved.";
    std::string msg = moved ? std::to_string(r.made) + (r.made == 1 ? " hole" : " holes") + verb
                            : std::to_string(r.made) + (r.made == 1 ? " hole made." : " holes made.");
    if (r.skipped)  // batch 30C
        msg += " " + std::to_string(r.skipped) + (r.skipped == 1 ? " place was" : " places were") +
               " left out: a through hole already goes there (it comes out on the other side; ask half as many to fill the turn).";
    return {Step::State::Done, {}, msg};
}

Step HoleEditCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text && lower(in.text) == "copy" && (m_kind == Kind::Move || m_kind == Kind::Rotate)) {
        m_copy = !m_copy;
        return cont(prompt());
    }
    const double tol = ctx.doc.absoluteTolerance();
    std::optional<double> number_;
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Text) {
        number_ = parseNumber(in.text);
        if (!number_) point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    } else if (in.kind == Input::Kind::Point) {
        point = in.point;
    }
    if (point) ctx.lastPoint = point;
    const bool enter = in.kind == Input::Kind::Enter;

    switch (m_stage) {
    case Stage::Holes: {
        if (enter) return m_holes.empty() ? Step{Step::State::Cancelled, {}, {}} : afterHoles();
        // One edge clicked, or several (a box, select_parts): each hole taken in turn.
        std::vector<std::pair<std::uint64_t, int>> edges;
        if (in.kind == Input::Kind::Edge) edges.emplace_back(in.object, in.part);
        if (in.kind == Input::Kind::Edges) edges = in.parts;
        // Batch 30C: say what was wrong with what came (the third self-test only saw the prompt again).
        if (edges.empty())
            return cont(prompt(), in.kind == Input::Kind::Face || in.kind == Input::Kind::Faces
                                      ? "That is a face: give the edge round the hole (list_edges: an edge whose faces include the hole's wall)."
                                      : "Click the edge of a hole (or give it by index: send_input part={\"id\": ID, \"edge\": i}).");
        for (const auto& [object, edge] : edges) {
            const ON_Brep* b = brepOf(ctx, object);
            if (!b) return cont(prompt(), "That edge is not on a polysurface.");
            if (m_object && object != m_object) return cont(prompt(), "The holes must be in the same solid.");
            std::string why;
            auto h = holeAt(*b, edge, tol, why);
            if (!h) return cont(prompt(), "Edge " + std::to_string(edge) + ": " + why);
            bool known = false;
            for (const HoleShape& k : m_holes)
                if (k.centre.DistanceTo(h->centre) <= 10 * tol && std::abs((k.plane.origin - h->plane.origin) * h->plane.zaxis) <= 10 * tol)
                    known = true;
            if (known) {
                if (edges.size() == 1) return cont(prompt(), "That hole is picked already.");
                continue;  // the hole's other edges in a box
            }
            m_object = object;
            m_holes.push_back(*h);
            if (m_holes.size() == 1) {
                m_ux = along(ctx.cplane.xaxis);
                m_uy = along(ctx.cplane.yaxis);
                if (m_ux.IsZero()) m_ux = m_holes[0].plane.xaxis;
                if (m_uy.IsZero() || std::abs(m_uy * m_ux) > 0.999) m_uy = ON_CrossProduct(m_holes[0].plane.zaxis, m_ux);
            }
            if (!multi()) return afterHoles();
        }
        return cont(prompt());
    }
    case Stage::Base:
        if (!point) return cont(prompt(), "Pick a point.");
        m_base = *point;
        m_stage = Stage::Target;
        return cont(prompt());
    case Stage::Target:
        if (!point) return cont(prompt(), "Pick a point.");
        return finish(ctx, {ON_Xform::TranslationTransformation(*point - m_base)}, m_copy);
    case Stage::Centre: {
        const HoleShape& h = m_holes[0];
        if (enter && h.curved) point = h.axisPoint;  // batch 30C: the cylinder's own axis
        if (!point) return cont(prompt(), h.curved ? "Pick a point on the axis, or press Enter for the cylinder's axis." : "Pick a point.");
        m_centre = *point - ((*point - h.plane.origin) * h.turnAxis) * h.turnAxis;
        m_stage = m_kind == Kind::Rotate ? Stage::Angle : Stage::Count;
        return cont(prompt());
    }
    case Stage::Angle:
        if (number_) return finish(ctx, {turn(*number_ * ON_PI / 180)}, m_copy);
        if (point) return finish(ctx, {turn(angleTo(*point))}, m_copy);
        return cont(prompt(), "Type an angle, or pick a point.");
    case Stage::CountX:
    case Stage::CountY:
    case Stage::Count: {
        int& n = m_stage == Stage::CountX ? m_nx : m_stage == Stage::CountY ? m_ny : m_count;
        if (number_) {
            if (!(*number_ >= 1 && *number_ <= 1000) || std::floor(*number_) != *number_) return cont(prompt(), "Type a whole number from 1.");
            n = int(*number_);
        } else if (!enter) {
            return cont(prompt(), "Type a number.");
        }
        if (m_stage == Stage::CountX) m_stage = Stage::CountY;
        else if (m_stage == Stage::CountY) {
            if (m_nx * m_ny < 2) return cont(prompt(), "An array needs more than one hole.");
            m_stage = Stage::SpaceX;
            if (m_nx == 1) m_stage = Stage::SpaceY;
        } else {
            if (m_count < 2) return cont(prompt(), "An array needs more than one hole.");
            m_stage = Stage::TotalAngle;
        }
        return cont(prompt());
    }
    case Stage::SpaceX:
    case Stage::SpaceY: {
        double& d = m_stage == Stage::SpaceX ? m_dx : m_dy;
        const ON_3dVector u = m_stage == Stage::SpaceX ? m_ux : m_uy;
        if (number_) d = *number_;
        else if (point) d = (*point - m_holes[0].centre) * u;
        else if (!enter) return cont(prompt(), "Type a spacing, or pick a point.");
        if (std::abs(d) <= tol) return cont(prompt(), "The spacing must not be zero.");
        if (m_stage == Stage::SpaceX && m_ny > 1) {
            m_stage = Stage::SpaceY;
            return cont(prompt());
        }
        return finish(ctx, grid(m_nx > 1 ? m_dx : 0, m_ny > 1 ? m_dy : 0), true);
    }
    case Stage::TotalAngle: {
        double a = 360;
        if (number_) a = *number_;
        else if (!enter) return cont(prompt(), "Type an angle.");
        if (std::abs(a) <= 1e-9 || std::abs(a) > 360) return cont(prompt(), "Type an angle up to 360.");
        return finish(ctx, ring(m_count, a), true);
    }
    }
    return cont(prompt());
}

Preview HoleEditCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_holes.empty()) return pv;
    std::vector<ON_Xform> places;
    switch (m_stage) {
    case Stage::Target:
        if (cursor.IsValid()) places.push_back(ON_Xform::TranslationTransformation(cursor - m_base));
        break;
    case Stage::Angle:
        if (cursor.IsValid()) places.push_back(turn(angleTo(cursor)));
        break;
    case Stage::SpaceX:
        if (cursor.IsValid()) places = grid((cursor - m_holes[0].centre) * m_ux, m_dy);
        break;
    case Stage::SpaceY:
        if (cursor.IsValid()) places = grid(m_dx, (cursor - m_holes[0].centre) * m_uy);
        break;
    case Stage::Count:
    case Stage::TotalAngle: places = ring(m_count, 360); break;
    default: break;
    }
    pv.highlight = true;
    for (const HoleShape& h : m_holes) pv.curves.push_back(h.profile);
    for (const ON_Xform& x : places)
        for (const HoleShape& h : m_holes) {
            std::shared_ptr<ON_Curve> c(h.profile->DuplicateCurve());
            c->Transform(x);
            pv.curves.push_back(c);
        }
    if (m_stage == Stage::Angle || m_stage == Stage::Count || m_stage == Stage::TotalAngle) pv.markers = {m_centre};
    if (m_stage == Stage::Target) pv.markers = {m_base};
    return pv;
}

}  // namespace dn
