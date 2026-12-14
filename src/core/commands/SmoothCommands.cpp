// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SmoothCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

#include "core/ControlPoints.h"
#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool startsOption(const std::string& typed, const char* option)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(option).rfind(t, 0) == 0;
}

std::string number(double v)
{
    std::ostringstream s;
    s << v;
    return s.str();
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const char* yes(bool b) { return b ? "Yes" : "No"; }

// The objects to work on: those selected and those with control points selected; only kinds that have control points.
std::vector<ObjectId> targetsOf(const Document& doc, bool smoothing)
{
    std::vector<ObjectId> out;
    for (ObjectId id : transformTargets(doc)) {
        const Object* o = doc.find(id);
        if (!o) continue;
        if (smoothing) {
            PointNet net;
            if (!pointNet(*o->geometry, net)) continue;
        } else if (controlPoints(*o->geometry).empty()) {
            continue;
        }
        out.push_back(id);
    }
    return out;
}

// The control points of `id` to work on: the selected ones when only its points are picked; all otherwise (empty).
std::vector<int> pointsOf(const Document& doc, ObjectId id)
{
    if (!movesPointsOnly(doc, id)) return {};
    const auto sel = doc.selectedPoints();
    auto it = sel.find(id);
    return it == sel.end() ? std::vector<int>{} : it->second;
}

void addWires(Preview& pv, const ON_Geometry& g)
{
    for (auto& piece : wireframe(g)) pv.shapes.push_back(std::move(piece));
}

}  // namespace

// ---------------------------------------------------------------- Smooth

SmoothSettings& SmoothCommand::remembered()
{
    static SmoothSettings s;
    return s;
}

Prompt SmoothCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Select) {
        p.text = "Select curves, surfaces, meshes or control points to smooth. Press Enter when done";
        p.selectObjects = true;
        p.pickPoints = true;
        p.selectKinds = SelectCurves | SelectSurfaces | SelectMeshes;
        return p;
    }
    if (m_stage == Stage::Number) {
        p.text = m_asking == "Factor" ? "Smooth factor <" + number(m_settings.factor) + ">" : "Smoothing steps <" + std::to_string(m_settings.steps) + ">";
        return p;
    }
    p.text = "Press Enter to smooth";
    p.options = {{"Factor", number(m_settings.factor)},
                 {"Steps", std::to_string(m_settings.steps)},
                 {"X", yes(m_settings.x)},
                 {"Y", yes(m_settings.y)},
                 {"Z", yes(m_settings.z)},
                 {"FixBoundaries", yes(m_settings.fixBoundaries)},
                 {"CoordinateSystem", m_settings.cplane ? "CPlane" : "World"}};
    p.noSnap = true;
    return p;
}

Step SmoothCommand::start(CommandContext& ctx, const std::string&)
{
    m_targets = targetsOf(ctx.doc, true);
    if (m_targets.empty()) return cont(prompt());
    return begin(ctx);
}

Step SmoothCommand::begin(CommandContext& ctx)
{
    m_stage = Stage::Options;
    m_shown = true;
    if (!ctx.askSmooth || !ctx.windows()) return cont(prompt());
    const auto chosen = ctx.askSmooth(m_settings, [this](const SmoothSettings& s) { m_settings = s; });
    if (!chosen) {
        m_shown = false;
        return {Step::State::Cancelled, {}, {}};
    }
    m_settings = *chosen;
    return apply(ctx);
}

Step SmoothCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_stage == Stage::Select) {
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects or control points, then press Enter.");
        m_targets = targetsOf(ctx.doc, true);
        if (m_targets.empty()) return {Step::State::Cancelled, {}, "Nothing to smooth: select curves, surfaces, meshes or their control points."};
        return begin(ctx);
    }
    if (m_stage == Stage::Number) {
        if (in.kind == Input::Kind::Enter) {
            m_stage = Stage::Options;
            return cont(prompt());
        }
        const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
        if (m_asking == "Factor" && v && *v > 0 && *v <= 1) m_settings.factor = *v;
        else if (m_asking == "Steps" && v && *v >= 1 && *v <= 1000 && std::floor(*v) == *v) m_settings.steps = int(*v);
        else return cont(prompt(), m_asking == "Factor" ? "The factor is a number above 0, up to 1." : "The steps are a whole number from 1 to 1000.");
        m_stage = Stage::Options;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return apply(ctx);
    if (in.kind != Input::Kind::Text) return cont(prompt(), "Press Enter to smooth, or choose an option.");
    // "Factor=0.3" and "Steps=5" in one go, or the option's name and then its number.
    std::string name = in.text, value;
    if (auto eq = in.text.find('='); eq != std::string::npos) name = in.text.substr(0, eq), value = in.text.substr(eq + 1);
    for (const char* numeric : {"Factor", "Steps"})
        if (startsOption(name, numeric)) {
            m_asking = numeric;
            m_stage = Stage::Number;
            if (value.empty()) return cont(prompt());
            return input(ctx, Input::typed(value));
        }
    if (startsOption(name, "X") && lower(name) == "x") m_settings.x = !m_settings.x;
    else if (lower(name) == "y") m_settings.y = !m_settings.y;
    else if (lower(name) == "z") m_settings.z = !m_settings.z;
    else if (startsOption(name, "FixBoundaries")) m_settings.fixBoundaries = !m_settings.fixBoundaries;
    else if (startsOption(name, "CoordinateSystem") || startsOption(name, "World") || startsOption(name, "CPlane")) m_settings.cplane = !m_settings.cplane;
    else return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    return cont(prompt());
}

std::unique_ptr<ON_Geometry> SmoothCommand::result(const CommandContext& ctx, ObjectId id) const
{
    const Object* o = ctx.doc.find(id);
    if (!o) return nullptr;
    return smoothed(*o->geometry, pointsOf(ctx.doc, id), m_settings, ctx.cplane, ctx.doc.absoluteTolerance());
}

Step SmoothCommand::apply(CommandContext& ctx)
{
    m_shown = false;
    if (!m_settings.x && !m_settings.y && !m_settings.z) return {Step::State::Cancelled, {}, "X, Y and Z are all off: nothing would move."};
    size_t done = 0, failed = 0, points = 0;
    for (ObjectId id : m_targets) {
        const std::vector<int> which = pointsOf(ctx.doc, id);
        auto g = result(ctx, id);
        if (!g) {
            ++failed;
            continue;
        }
        ctx.doc.replace(id, *g);
        ++done;
        points += which.size();
    }
    remembered() = m_settings;
    std::string msg;
    if (done) {
        msg = "Smoothed " + count(done, "object", "objects");
        if (points) msg += " (" + count(points, "control point", "control points") + ")";
        msg += ", factor " + number(m_settings.factor) + ", " + count(size_t(m_settings.steps), "step", "steps") + ".";
    }
    if (failed) msg += std::string(msg.empty() ? "" : " ") + count(failed, "object", "objects") + " could not be smoothed: " + pointsNotMovedWhy();
    return {Step::State::Done, {}, msg};
}

Preview SmoothCommand::preview(const CommandContext& ctx, const ON_3dPoint&) const
{
    Preview pv;
    if (!m_shown) return pv;
    for (ObjectId id : m_targets)
        if (auto g = result(ctx, id)) addWires(pv, *g);
    pv.highlight = true;
    pv.quiet = m_targets;
    return pv;
}

// ---------------------------------------------------------------- SoftMove

double& SoftMoveCommand::rememberedRadius()
{
    static double r = 10;
    return r;
}

Prompt SoftMoveCommand::prompt() const
{
    Prompt p;
    switch (m_stage) {
    case Stage::Select:
        p.text = "Select objects or control points to soft move. Press Enter when done";
        p.selectObjects = true;
        p.pickPoints = true;
        break;
    case Stage::Base: p.text = "Base point (the point that is dragged)"; break;
    case Stage::Radius:
        p.text = "Radius <" + number(m_radius) + ">";
        p.orthoFrom = m_base;
        break;
    case Stage::Target: p.text = "Point to move to"; p.dragThrough = m_base; break;
    }
    return p;
}

Step SoftMoveCommand::start(CommandContext& ctx, const std::string&)
{
    m_targets = targetsOf(ctx.doc, false);
    m_stage = m_targets.empty() ? Stage::Select : Stage::Base;
    return cont(prompt());
}

Step SoftMoveCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    std::optional<ON_3dPoint> point;
    if (in.kind == Input::Kind::Point) point = in.point;
    switch (m_stage) {
    case Stage::Select:
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects or control points, then press Enter.");
        m_targets = targetsOf(ctx.doc, false);
        if (m_targets.empty()) return {Step::State::Cancelled, {}, "Nothing to move: select curves, surfaces, meshes or their control points."};
        m_stage = Stage::Base;
        return cont(prompt());
    case Stage::Base:
        if (!point && in.kind == Input::Kind::Text) point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (!point) return cont(prompt(), "Click the point to drag, or type its coordinates.");
        m_base = *point;
        ctx.lastPoint = m_base;
        m_stage = Stage::Radius;
        return cont(prompt());
    case Stage::Radius: {
        if (in.kind == Input::Kind::Enter) {
            m_stage = Stage::Target;
            return cont(prompt());
        }
        std::optional<double> r;
        if (in.kind == Input::Kind::Text) r = parseNumber(in.text);
        if (!r && point) r = point->DistanceTo(m_base);
        if (!r || !(*r > 0)) return cont(prompt(), "The radius is a distance above 0: type it, or click a point that far from the base point.");
        m_radius = *r;
        m_stage = Stage::Target;
        return cont(prompt());
    }
    case Stage::Target:
        if (!point && in.kind == Input::Kind::Text) point = parsePoint(in.text, ctx.cplane, m_base);
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (!point) return cont(prompt(), "Click where the base point goes, or type it.");
        return finish(ctx, *point - m_base);
    }
    return cont(prompt());
}

std::unique_ptr<ON_Geometry> SoftMoveCommand::result(const CommandContext& ctx, ObjectId id, const ON_3dVector& move, int* moved) const
{
    const Object* o = ctx.doc.find(id);
    if (!o) return nullptr;
    return softMoved(*o->geometry, pointsOf(ctx.doc, id), m_base, move, m_radius, ctx.doc.absoluteTolerance(), moved);
}

Step SoftMoveCommand::finish(CommandContext& ctx, const ON_3dVector& move)
{
    rememberedRadius() = m_radius;
    if (move.Length() == 0) return {Step::State::Done, {}, "The point did not move. Nothing was changed."};
    size_t objects = 0, failed = 0;
    int points = 0;
    for (ObjectId id : m_targets) {
        int moved = 0;
        auto g = result(ctx, id, move, &moved);
        if (!g) {
            if (moved) ++failed;
            continue;
        }
        ctx.doc.replace(id, *g);
        ++objects;
        points += moved;
    }
    if (!objects && !failed) return {Step::State::Done, {}, "No control points within the radius. Nothing was changed."};
    std::string msg;
    if (objects) msg = "Moved " + count(size_t(points), "control point", "control points") + " of " + count(objects, "object", "objects") + ".";
    if (failed) msg += std::string(msg.empty() ? "" : " ") + count(failed, "object", "objects") + " not changed: " + pointsNotMovedWhy();
    return {Step::State::Done, {}, msg};
}

Preview SoftMoveCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (m_stage == Stage::Base || m_stage == Stage::Select) return pv;
    pv.markers = {m_base};
    double r = m_radius;
    if (m_stage == Stage::Radius && cursor.IsValid() && cursor.DistanceTo(m_base) > 0) {
        r = cursor.DistanceTo(m_base);
        pv.guides.push_back({m_base, cursor});
        pv.readout = lengthText(ctx.doc, r);
    }
    // The reach: a circle in the construction plane, and one across it.
    pv.guides.push_back(circleGuide(m_base, ctx.cplane.zaxis, ctx.cplane.xaxis, r));
    pv.guides.push_back(circleGuide(m_base, ctx.cplane.yaxis, ctx.cplane.xaxis, r));
    if (m_stage == Stage::Target && cursor.IsValid()) {
        const ON_3dVector move = cursor - m_base;
        pv.guides.push_back({m_base, cursor});
        for (ObjectId id : m_targets)
            if (auto g = result(ctx, id, move)) addWires(pv, *g);
        pv.highlight = true;
        pv.quiet = m_targets;
        pv.readout = lengthText(ctx.doc, move.Length());
    }
    return pv;
}

}  // namespace dn

DN_COMMAND("Smooth", dn::SmoothCommand())
DN_COMMAND("SoftMove", dn::SoftMoveCommand())
