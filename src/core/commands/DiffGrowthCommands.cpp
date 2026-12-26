// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DiffGrowth and GrowthRibbon (batch 18, docs/commands/differential_growth.md).
//
// DiffGrowth: pick a planar curve; it grows live in the viewports (the window asks for the background work a few times
// a second, Command::poll, one frame each time). Options change it while it grows; a drag in a viewport disturbs it
// (Push, Pull, Pinch); Space pauses (the window types Pause); Enter keeps the line as a polyline or a smooth curve,
// Escape drops it. The whole command is one undo step.
// GrowthRibbon: pick a planar curve; the ribbon is previewed and remade as the options change; Enter makes it.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/DiffGrowth.h"
#include "core/PointInput.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
// Whether `typed` names the option (a start of its name, case-insensitive; at least 3 letters unless it is all of it).
bool named(const std::string& typed, const char* name)
{
    const std::string t = lower(typed), n = lower(name);
    return !t.empty() && n.rfind(t, 0) == 0 && (t.size() >= 3 || t.size() == n.size());
}
// The option `typed` names among `names`: the one it spells out, else the shortest one it is the start of; "" for none.
std::string resolve(const std::string& typed, std::initializer_list<const char*> names)
{
    std::string best;
    for (const char* n : names) {
        if (lower(typed) == lower(n)) return n;
        if (named(typed, n) && (best.empty() || std::string(n).size() < best.size())) best = n;
    }
    return best;
}

std::pair<std::string, std::string> splitEq(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    auto trim = [](std::string s) {
        while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
        while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(s.begin());
        return s;
    };
    return {trim(text.substr(0, eq)), trim(text.substr(eq + 1))};
}
std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}
bool yes(const std::string& v)
{
    const std::string l = lower(v);
    return l == "yes" || l == "y" || l == "true" || l == "on" || l == "1";
}

const ON_Curve* curveOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

// ---- the options kept between runs
struct GrowthSettings {
    GrowthParams params;
    DisturbMode disturb = DisturbMode::Push;
    double disturbRadius = 60, disturbStrength = 15;
    bool outputCurve = false;
};
GrowthSettings& remembered()
{
    static GrowthSettings s;
    return s;
}
RibbonParams& rememberedRibbon()
{
    static RibbonParams r;
    return r;
}
bool& rememberedEdgeCurves()
{
    static bool b = true;
    return b;
}

const char* disturbName(DisturbMode m) { return m == DisturbMode::Push ? "Push" : m == DisturbMode::Pull ? "Pull" : "Pinch"; }

// A number option: its name, where it lives, and the smallest value allowed (whole numbers when `whole`).
struct NumberOption {
    const char* name;
    double* value;
    int* whole;
    double least;
    bool open;  // least itself not allowed
};

}  // namespace

// =====================================================================================================================
class DiffGrowthCommand : public Command {
public:
    const char* name() const override { return "DiffGrowth"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_s = remembered();
        std::string said;
        if (!args.empty()) said = applyTyped(ctx, args);
        // One curve selected already: it is the seed.
        const auto sel = ctx.doc.selected();
        if (sel.size() == 1 && curveOf(ctx.doc, sel[0])) {
            const std::string why = startGrowing(ctx, sel[0]);
            if (m_sim) return cont(prompt(), why);
            said = why;
        }
        ctx.doc.clearSelection();
        return cont(prompt(), said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty() || m_stage == Stage::Boundary || m_stage == Stage::Obstacles) {
                m_asking.clear();
                m_stage = m_sim ? Stage::Growing : Stage::Seed;
                return cont(prompt());
            }
            return {Step::State::Cancelled, {}, m_sim ? "The growth was dropped." : ""};
        }
        if (!m_asking.empty()) return answer(ctx, in);
        if (m_stage == Stage::Boundary || m_stage == Stage::Obstacles) return pickWall(ctx, in);
        if (in.kind == Input::Kind::Text) {
            const std::string why = applyTyped(ctx, in.text);
            return cont(prompt(), why);
        }
        if (m_stage == Stage::Seed) {
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            if (in.kind != Input::Kind::Curve || !curveOf(ctx.doc, in.object)) return cont(prompt(), "Click a planar curve.");
            const std::string why = startGrowing(ctx, in.object);
            return cont(prompt(), why);
        }
        // Growing.
        if (in.kind == Input::Kind::Drag) {
            if (in.part == 2) {
                m_sim->setDisturb(false);
                return cont(prompt());
            }
            const auto at = brushAt(ctx, in.point);
            if (at) m_sim->setDisturb(true, *at, m_s.disturb, m_s.disturbRadius, m_s.disturbStrength);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return finish(ctx);
        return cont(prompt());
    }

    bool poll(std::string& message) override
    {
        if (!m_sim || m_stage != Stage::Growing || m_paused) return false;
        if (m_sim->settled()) return false;
        const bool wasDone = m_sim->growthDone();
        m_sim->frame();
        if (!wasDone && m_sim->growthDone())
            message = "Growth stopped at " + std::to_string(m_sim->count()) +
                      " points (MaxPoints); the line keeps settling. Press Enter to keep it.";
        return true;
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_sim) return pv;
        PreviewPolyline line;
        line.reserve(m_sim->points().size() + 1);
        for (const auto& p : m_sim->points()) line.push_back(m_plane.PointAt(p.x, p.y));
        if (m_sim->closed() && !line.empty()) line.push_back(line.front());
        pv.shapes.push_back(std::move(line));
        pv.highlight = true;
        if (m_stage == Stage::Growing) {
            if (const auto at = brushAt(ctx, cursor))
                pv.guides.push_back(circleGuide(m_plane.PointAt(at->x, at->y), m_plane.zaxis, m_plane.xaxis, m_s.disturbRadius));
        }
        pv.readout = std::to_string(m_sim->count()) + " points, generation " + std::to_string(m_sim->generation()) +
                     (m_paused ? " (paused)" : m_sim->growthDone() ? " (settling)" : "");
        return pv;
    }

    // For tests and the window: the growth itself.
    const GrowthSim* sim() const { return m_sim.get(); }

private:
    enum class Stage { Seed, Boundary, Obstacles, Growing };

    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking + " <" + valueOf(m_asking) + ">";
            return p;
        }
        if (m_stage == Stage::Boundary) {
            p.text = "Select a closed curve to grow inside (Enter: none)";
            p.pickCurve = true;
            return p;
        }
        if (m_stage == Stage::Obstacles) {
            p.text = "Select curves to grow around (" + std::to_string(m_obstacles.size()) + " so far). Press Enter when done";
            p.pickCurve = true;
            p.options = {{"None", ""}};
            return p;
        }
        if (m_stage == Stage::Seed) {
            p.text = "Select a planar curve to grow (open or closed)";
            p.pickCurve = true;
        } else {
            p.text = m_paused ? "Paused: Space goes on, drag to disturb. Press Enter to keep the line"
                              : "Growing: drag to disturb ([ and ] change its size), Space pauses. Press Enter to keep the line";
            p.brushDrag = true;
            p.noSnap = true;
            p.spaceTyped = "Pause";
        }
        const GrowthParams& g = m_s.params;
        p.options = {{"InsertDistance", num(g.insertDistance)},
                     {"RepulsionRadius", num(g.repulsionRadius)},
                     {"Repulsion", num(g.repulsion)},
                     {"Attraction", num(g.attraction)},
                     {"Alignment", num(g.alignment)},
                     {"Damping", num(g.damping)},
                     {"MaxVelocity", num(g.maxVelocity)},
                     {"StepsPerFrame", std::to_string(g.stepsPerFrame)},
                     {"GrowEvery", std::to_string(g.growEvery)},
                     {"MaxPoints", std::to_string(g.maxPoints)},
                     {"Boundary", m_boundary ? "Curve" : "None"},
                     {"Obstacles", std::to_string(m_obstacles.size())},
                     {"FixEnds", g.fixEnds ? "Yes" : "No"},
                     {"Disturb", disturbName(m_s.disturb)},
                     {"DisturbRadius", num(m_s.disturbRadius)},
                     {"DisturbStrength", num(m_s.disturbStrength)},
                     {"Seed", std::to_string(g.seed)},
                     {"Output", m_s.outputCurve ? "Curve" : "Polyline"}};
        if (m_stage == Stage::Growing) {
            p.options.insert(p.options.begin(), {"Reset", ""});
            p.options.insert(p.options.begin(), {"Pause", m_paused ? "Yes" : "No"});
        }
        return p;
    }

    std::vector<NumberOption> numbers()
    {
        GrowthParams& g = m_s.params;
        return {{"InsertDistance", &g.insertDistance, nullptr, 0, true},
                {"RepulsionRadius", &g.repulsionRadius, nullptr, 0, true},
                {"Repulsion", &g.repulsion, nullptr, 0, false},
                {"Attraction", &g.attraction, nullptr, 0, false},
                {"Alignment", &g.alignment, nullptr, 0, false},
                {"Damping", &g.damping, nullptr, 0, false},
                {"MaxVelocity", &g.maxVelocity, nullptr, 0, true},
                {"StepsPerFrame", nullptr, &g.stepsPerFrame, 1, false},
                {"GrowEvery", nullptr, &g.growEvery, 1, false},
                {"MaxPoints", nullptr, &g.maxPoints, 3, false},
                {"DisturbRadius", &m_s.disturbRadius, nullptr, 0, true},
                {"DisturbStrength", &m_s.disturbStrength, nullptr, 0, false}};
    }
    std::string valueOf(const std::string& name) const
    {
        for (auto& o : const_cast<DiffGrowthCommand*>(this)->numbers())
            if (name == o.name) return o.value ? num(*o.value) : std::to_string(*o.whole);
        if (name == "Seed") return std::to_string(m_s.params.seed);
        return {};
    }
    // Sets a number option from text; why not, or empty.
    std::string setNumber(const std::string& name, const std::string& text)
    {
        const auto v = parseNumber(text);
        if (name == "Seed") {
            if (!v || *v < 0 || std::floor(*v) != *v || *v > 4294967295.0) return "The seed is a whole number from 0.";
            m_s.params.seed = std::uint32_t(*v);
            changed();
            return {};
        }
        for (auto& o : numbers()) {
            if (name != o.name) continue;
            if (!v || !std::isfinite(*v) || *v < o.least || (o.open && *v <= o.least) || (o.whole && std::floor(*v) != *v))
                return std::string(o.name) + (o.whole ? " is a whole number from " + num(o.least) + "."
                                                      : o.open ? " is a number more than " + num(o.least) + "."
                                                               : " is a number from " + num(o.least) + ".");
            if (o.value) *o.value = *v;
            else *o.whole = int(*v);
            changed();
            return {};
        }
        return "Unknown option.";
    }
    void changed()
    {
        remembered() = m_s;
        if (m_sim) m_sim->setParams(m_s.params);
    }

    // Typed text: an option (Name, or Name=value), else a number for nothing. Returns what to say.
    std::string applyTyped(CommandContext& ctx, const std::string& text)
    {
        std::string said;
        // Several options in one line (a macro): "MaxPoints=2000 FixEnds=No".
        std::vector<std::string> words;
        {
            std::string w;
            for (char c : text) {
                if (std::isspace((unsigned char)c)) {
                    if (!w.empty()) words.push_back(w), w.clear();
                } else w += c;
            }
            if (!w.empty()) words.push_back(w);
        }
        if (words.size() > 1) {
            for (const auto& w : words) {
                const std::string s = applyOne(ctx, w);
                if (!s.empty()) said = s;
            }
            return said;
        }
        return applyOne(ctx, text);
    }
    std::string applyOne(CommandContext& ctx, const std::string& text)
    {
        const auto [typed, value] = splitEq(text);
        const std::string name =
            resolve(typed, {"Pause", "Reset", "BrushSmaller", "BrushLarger", "FixEnds", "Output", "Disturb", "Boundary", "Obstacles",
                            "InsertDistance", "RepulsionRadius", "Repulsion", "Attraction", "Alignment", "Damping", "MaxVelocity",
                            "StepsPerFrame", "GrowEvery", "MaxPoints", "DisturbRadius", "DisturbStrength", "Seed"});
        if (name.empty() || ((name == "Pause" || name == "Reset") && !m_sim)) return "Unknown input: \"" + text + "\"";
        if (name == "Pause") {
            m_paused = value.empty() ? !m_paused : yes(value);
            return m_paused ? "Paused." : std::string();
        }
        if (name == "Reset") {  // the growth panel's Reset: start again from the seed, with the options as they are now
            if (!m_sim) return "Unknown input: \"" + text + "\"";
            const bool paused = m_paused;
            const std::string why = startGrowing(ctx, m_seed);
            m_paused = paused;
            return why.empty() ? "Started again from the seed." : why;
        }
        if (name == "BrushSmaller") return m_s.disturbRadius /= 1.25, changed(), std::string();
        if (name == "BrushLarger") return m_s.disturbRadius *= 1.25, changed(), std::string();
        if (name == "FixEnds") {
            m_s.params.fixEnds = value.empty() ? !m_s.params.fixEnds : yes(value);
            changed();
            return {};
        }
        if (name == "Output") {
            if (value.empty()) m_s.outputCurve = !m_s.outputCurve;
            else if (named(value, "Curve")) m_s.outputCurve = true;
            else if (named(value, "Polyline")) m_s.outputCurve = false;
            else return "Output is Polyline or Curve.";
            changed();
            return {};
        }
        if (name == "Disturb") {
            const DisturbMode d = m_s.disturb;
            if (value.empty()) m_s.disturb = d == DisturbMode::Push ? DisturbMode::Pull : d == DisturbMode::Pull ? DisturbMode::Pinch : DisturbMode::Push;
            else if (named(value, "Push")) m_s.disturb = DisturbMode::Push;
            else if (named(value, "Pull")) m_s.disturb = DisturbMode::Pull;
            else if (named(value, "Pinch")) m_s.disturb = DisturbMode::Pinch;
            else return "Disturb is Push, Pull or Pinch.";
            changed();
            return {};
        }
        if (name == "Boundary") {
            if (named(value, "None")) {
                m_boundary = 0;
                return applyWalls(ctx);
            }
            m_stage = Stage::Boundary;
            return {};
        }
        if (name == "Obstacles") {
            if (named(value, "None")) {
                m_obstacles.clear();
                return applyWalls(ctx);
            }
            m_stage = Stage::Obstacles;
            return {};
        }
        if (value.empty()) {
            m_asking = name;
            return {};
        }
        return setNumber(name, value);
    }

    Step answer(CommandContext&, const Input& in)
    {
        if (in.kind == Input::Kind::Enter) {
            m_asking.clear();
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Text) return cont(prompt(), "Type a number.");
        const std::string why = setNumber(m_asking, in.text);
        if (why.empty()) m_asking.clear();
        return cont(prompt(), why);
    }

    Step pickWall(CommandContext& ctx, const Input& in)
    {
        const bool boundary = m_stage == Stage::Boundary;
        if (in.kind == Input::Kind::Enter) {
            m_stage = m_sim ? Stage::Growing : Stage::Seed;
            return cont(prompt(), boundary ? std::string() : applyWalls(ctx));
        }
        if (in.kind == Input::Kind::Text) {
            if (named(in.text, "None")) {
                if (boundary) m_boundary = 0;
                else m_obstacles.clear();
                m_stage = m_sim ? Stage::Growing : Stage::Seed;
                return cont(prompt(), applyWalls(ctx));
            }
            return cont(prompt(), "Click a curve, or press Enter.");
        }
        const ON_Curve* c = in.kind == Input::Kind::Curve ? curveOf(ctx.doc, in.object) : nullptr;
        if (!c) return cont(prompt(), "Click a curve.");
        if (boundary) {
            if (!c->IsClosed()) return cont(prompt(), "The boundary must be a closed curve.");
            const ObjectId old = m_boundary;
            m_boundary = in.object;
            const std::string why = applyWalls(ctx);
            if (!why.empty()) m_boundary = old;
            else m_stage = m_sim ? Stage::Growing : Stage::Seed;
            return cont(prompt(), why);
        }
        if (std::find(m_obstacles.begin(), m_obstacles.end(), in.object) != m_obstacles.end()) return cont(prompt(), "Already an obstacle.");
        m_obstacles.push_back(in.object);
        const std::string why = applyWalls(ctx);
        if (!why.empty()) m_obstacles.pop_back();
        return cont(prompt(), why);
    }

    // The walls in the growth's plane: false (with why) when the line as it is crosses them or lies outside.
    std::string applyWalls(CommandContext& ctx)
    {
        if (!m_sim) return {};
        std::vector<std::vector<ON_2dPoint>> boundary;
        std::vector<std::pair<std::vector<ON_2dPoint>, bool>> obstacles;
        const double spacing = std::max(m_s.params.insertDistance * 0.5, 1e-3);
        if (const ON_Curve* b = m_boundary ? curveOf(ctx.doc, m_boundary) : nullptr) boundary.push_back(planarSamples(*b, m_plane, spacing, true));
        for (ObjectId id : m_obstacles)
            if (const ON_Curve* o = curveOf(ctx.doc, id)) obstacles.push_back({planarSamples(*o, m_plane, spacing, true), o->IsClosed()});
        if (!m_sim->setWalls(boundary, obstacles))
            return "The line would cross it: the line must lie inside the boundary and clear of the obstacles.";
        return {};
    }

    std::string startGrowing(CommandContext& ctx, ObjectId id)
    {
        const ON_Curve* c = curveOf(ctx.doc, id);
        if (!c) return "Click a planar curve.";
        const double tol = std::max(ctx.doc.absoluteTolerance(), 1e-6);
        if (!growthPlane(*c, ctx.cplane, tol, m_plane)) return "The curve must lie in one plane.";
        const bool closed = c->IsClosed();
        auto pts = planarSamples(*c, m_plane, m_s.params.insertDistance, false);
        if (pts.size() < (closed ? 3u : 2u)) return "The curve is too short to grow.";
        if (polylineSelfIntersects(pts, closed)) return "The curve crosses itself: pick one that does not.";
        m_sim = std::make_unique<GrowthSim>(std::move(pts), closed, m_s.params);
        const std::string why = applyWalls(ctx);
        if (!why.empty()) {
            m_sim.reset();
            return "The curve crosses the boundary or an obstacle, or lies outside the boundary.";
        }
        m_seed = id;
        m_stage = Stage::Growing;
        m_paused = false;
        return {};
    }

    std::optional<ON_2dPoint> brushAt(const CommandContext& ctx, const ON_3dPoint& p) const
    {
        if (ctx.cursorRay) {
            double t = 0;
            if (ON_Intersect(*ctx.cursorRay, m_plane, &t)) {
                double u = 0, v = 0;
                m_plane.ClosestPointTo(ctx.cursorRay->PointAt(t), &u, &v);
                return ON_2dPoint(u, v);
            }
            return std::nullopt;
        }
        if (!p.IsValid()) return std::nullopt;
        double u = 0, v = 0;
        m_plane.ClosestPointTo(p, &u, &v);
        return ON_2dPoint(u, v);
    }

    Step finish(CommandContext& ctx)
    {
        std::vector<ON_3dPoint> pts;
        for (const auto& p : m_sim->points()) pts.push_back(m_plane.PointAt(p.x, p.y));
        const bool closed = m_sim->closed();
        ObjectId made = 0;
        if (m_s.outputCurve) {
            // Through every point (InterpCrv's interpolation), within 10% of InsertDistance of the polyline: where it
            // swings out round a tight fold, a point more in the middle of that segment.
            auto c = curveNearPolyline(pts, closed, 0.09 * m_s.params.insertDistance);
            if (!c) return cont(prompt(), "The curve could not be made.");
            made = ctx.doc.add(*c);
        } else {
            if (closed) pts.push_back(pts.front());
            ON_PolylineCurve pl;
            pl.m_pline.Append(int(pts.size()), pts.data());
            pl.m_t.Reserve(pl.m_pline.Count());
            for (int i = 0; i < pl.m_pline.Count(); ++i) pl.m_t.Append(double(i));
            pl.m_dim = 3;
            made = ctx.doc.add(pl);
        }
        if (!made) return cont(prompt(), "The line could not be added.");
        ctx.doc.setSelection({made});
        return {Step::State::Done, {}, std::string(m_s.outputCurve ? "Curve" : "Polyline") + " of " + std::to_string(m_sim->count()) +
                                           " points made (generation " + std::to_string(m_sim->generation()) + ")."};
    }

    GrowthSettings m_s;
    Stage m_stage = Stage::Seed;
    std::string m_asking;
    std::unique_ptr<GrowthSim> m_sim;
    ON_Plane m_plane = ON_xy_plane;
    ObjectId m_seed = 0, m_boundary = 0;
    std::vector<ObjectId> m_obstacles;
    bool m_paused = false;
};

// =====================================================================================================================
class GrowthRibbonCommand : public Command {
public:
    const char* name() const override { return "GrowthRibbon"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_p = rememberedRibbon();
        m_edges = rememberedEdgeCurves();
        std::string said;
        for (const auto& w : words(args)) {
            const std::string s = option(ctx, w);
            if (!s.empty()) said = s;
        }
        // Card 58E: the selected curve is used whatever else is selected with it (the first curve when there are several,
        // said so); a curve it cannot grow a ribbon on says why.
        std::vector<ObjectId> curves;
        for (ObjectId id : ctx.doc.selected())
            if (curveOf(ctx.doc, id)) curves.push_back(id);
        if (!curves.empty()) {
            m_curve = curves.front();
            const std::string why = rebuild(ctx);
            if (!m_result.brep) {
                m_curve = 0;
                said = why.empty() ? std::string("The selected curve cannot take a ribbon: click another.") : why;
            } else {
                said = curves.size() > 1 ? "GrowthRibbon works on one curve: the first selected is used (click another to change it)." : why;
            }
        }
        ctx.doc.clearSelection();
        if (m_curve) ctx.doc.setSelection({m_curve});
        return cont(prompt(), said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) {
                m_asking.clear();
                return cont(prompt());
            }
            ctx.doc.clearSelection();
            return {Step::State::Cancelled, {}, {}};
        }
        if (!m_asking.empty()) {
            if (in.kind == Input::Kind::Enter) {
                m_asking.clear();
                return cont(prompt());
            }
            const std::string why = in.kind == Input::Kind::Text ? setNumber(ctx, m_asking, in.text) : "Type a number.";
            if (why.empty()) m_asking.clear();
            return cont(prompt(), why);
        }
        if (in.kind == Input::Kind::Text) {
            std::string said;
            for (const auto& w : words(in.text)) {
                const std::string s = option(ctx, w);
                if (!s.empty()) said = s;
            }
            return cont(prompt(), said);
        }
        if (in.kind == Input::Kind::Curve) {
            if (!curveOf(ctx.doc, in.object)) return cont(prompt(), "Click a curve.");
            const ObjectId old = m_curve;
            m_curve = in.object;
            const std::string why = rebuild(ctx);
            if (!m_result.brep) {
                m_curve = old;
                rebuild(ctx);
                return cont(prompt(), why);
            }
            ctx.doc.setSelection({m_curve});
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) {
            if (!m_curve) {
                ctx.doc.clearSelection();
                return {Step::State::Cancelled, {}, {}};
            }
            const std::string why = rebuild(ctx);
            if (!m_result.brep) return cont(prompt(), why);
            std::vector<ObjectId> made{ctx.doc.add(*m_result.brep)};
            if (m_edges) {
                made.push_back(ctx.doc.add(*m_result.bottom));
                made.push_back(ctx.doc.add(*m_result.top));
            }
            ctx.doc.setSelection(made);
            rememberedRibbon() = m_p;
            rememberedEdgeCurves() = m_edges;
            std::string said = "Ribbon made: one surface, " + std::to_string(m_result.bottom->CVCount()) + " x 2 control points";
            if (m_edges) said += ", and its two edges as curves";
            said += ".";
            if (m_result.repairs) said += " The waves were made smaller where the top edge would have crossed itself.";
            return {Step::State::Done, {}, said};
        }
        return cont(prompt(), m_curve ? "Press Enter to make the ribbon." : "Click a curve.");
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (!m_result.brep) return pv;
        pv.highlight = true;
        pv.curves.push_back(std::shared_ptr<const ON_Curve>(m_result.bottom->DuplicateCurve()));
        pv.curves.push_back(std::shared_ptr<const ON_Curve>(m_result.top->DuplicateCurve()));
        // A few rulings across.
        const size_t n = m_result.bottomPoints.size();
        const size_t step = std::max<size_t>(1, n / 60);
        for (size_t i = 0; i < n; i += step) pv.guides.push_back({m_result.bottomPoints[i], m_result.topPoints[i]});
        return pv;
    }

private:
    static std::vector<std::string> words(const std::string& text)
    {
        std::vector<std::string> out;
        std::string w;
        for (char c : text) {
            if (std::isspace((unsigned char)c)) {
                if (!w.empty()) out.push_back(w), w.clear();
            } else w += c;
        }
        if (!w.empty()) out.push_back(w);
        return out;
    }

    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking + " <" + num(*const_cast<GrowthRibbonCommand*>(this)->field(m_asking)) + ">";
            return p;
        }
        p.text = m_curve ? "Press Enter to make the ribbon (or click another curve)" : "Select a planar curve for the ribbon";
        p.pickCurve = true;
        p.panel = panel();
        p.options = {{"Height", num(m_p.height)},
                     {"WaveAmplitude", num(m_p.waveAmplitude)},
                     {"Wavelength", num(m_p.wavelength)},
                     {"Wave2Amplitude", num(m_p.wave2Amplitude)},
                     {"Wavelength2", num(m_p.wavelength2)},
                     {"BaseOffset", num(m_p.baseOffset)},
                     {"EdgeCurves", m_edges ? "Yes" : "No"}};
        return p;
    }

    // The panel (GenerativePanel), from the first prompt: the user, 2026-12-26.
    std::shared_ptr<const PanelSpec> panel() const
    {
        using R = PanelSpec::Row;
        auto p = std::make_shared<PanelSpec>();
        // The sliders' reach: from the curve's size once there is one, else from the values there are.
        const double size = m_size > 0 ? m_size : std::max({100.0, 4 * std::abs(m_p.height), 8 * m_p.wavelength});
        const int dec = std::clamp(3 - int(std::floor(std::log10(std::max(size, 1e-9)))), 0, 6);
        p->command = "GrowthRibbon";
        p->title = QT_TRANSLATE_NOOP("DNURBS", "Growth Ribbon");
        p->icon = ":/assets/icons/surface.growth_ribbon.svg";
        p->about = QT_TRANSLATE_NOOP("DNURBS", "A wavy strip standing on a planar curve: its bottom edge follows the curve, its top edge waves.");
        p->rows = {
            {R::Kind::Slider, "Height", QT_TRANSLATE_NOOP("DNURBS", "Height"), QT_TRANSLATE_NOOP("DNURBS", "How high the strip stands on the curve"), 0, size / 2, -1e9, 1e9, dec},
            {R::Kind::Slider, "WaveAmplitude", QT_TRANSLATE_NOOP("DNURBS", "Wave size"), QT_TRANSLATE_NOOP("DNURBS", "How far the top edge swings to each side"), 0, size / 4, 0, 1e9, dec},
            {R::Kind::Slider, "Wavelength", QT_TRANSLATE_NOOP("DNURBS", "Wave length"), QT_TRANSLATE_NOOP("DNURBS", "The length of one wave along the curve"), size / 200, size / 2, 1e-6, 1e9, dec},
            {R::Kind::Slider, "Wave2Amplitude", QT_TRANSLATE_NOOP("DNURBS", "Second wave size"), QT_TRANSLATE_NOOP("DNURBS", "A second, usually finer wave on top of the first (0: none)"), 0, size / 4, 0, 1e9, dec},
            {R::Kind::Slider, "Wavelength2", QT_TRANSLATE_NOOP("DNURBS", "Second wave length"), QT_TRANSLATE_NOOP("DNURBS", "The length of one wave of the second"), size / 200, size / 2, 1e-6, 1e9, dec},
            {R::Kind::Slider, "BaseOffset", QT_TRANSLATE_NOOP("DNURBS", "Base offset"), QT_TRANSLATE_NOOP("DNURBS", "The bottom edge moved sideways off the curve"), -size / 4, size / 4, -1e9, 1e9, dec},
            {R::Kind::Toggle, "EdgeCurves", QT_TRANSLATE_NOOP("DNURBS", "Also make the two edges as curves"), QT_TRANSLATE_NOOP("DNURBS", "The bottom and the top edge as curves of their own, beside the surface")},
        };
        if (!m_curve) {
            p->step = QT_TRANSLATE_NOOP("DNURBS", "Step 1 of 2: click a planar curve in a view. The ribbon is drawn on it at once.");
            p->ready = false;
            p->hint = QT_TRANSLATE_NOOP("DNURBS", "Esc cancels.");
        } else {
            p->hint = QT_TRANSLATE_NOOP("DNURBS", "The ribbon follows the sliders. Click another curve to move it there. Enter or Done makes it, Esc cancels.");
        }
        return p;
    }

    double* field(const std::string& n)
    {
        if (n == "Height") return &m_p.height;
        if (n == "WaveAmplitude") return &m_p.waveAmplitude;
        if (n == "Wavelength") return &m_p.wavelength;
        if (n == "Wave2Amplitude") return &m_p.wave2Amplitude;
        if (n == "Wavelength2") return &m_p.wavelength2;
        if (n == "BaseOffset") return &m_p.baseOffset;
        return nullptr;
    }

    std::string setNumber(CommandContext& ctx, const std::string& n, const std::string& text)
    {
        const auto v = parseNumber(text);
        if (!v || !std::isfinite(*v)) return "Type a number.";
        if ((n == "Wavelength" || n == "Wavelength2") && *v <= 0) return n + " is a length more than 0.";
        if (n == "Height" && *v == 0) return "The height is not 0.";
        *field(n) = *v;
        return m_curve ? rebuild(ctx) : std::string();
    }

    std::string option(CommandContext& ctx, const std::string& text)
    {
        const auto [name, value] = splitEq(text);
        if (named(name, "EdgeCurves")) {
            m_edges = value.empty() ? !m_edges : yes(value);
            return {};
        }
        const std::string n = resolve(name, {"Height", "WaveAmplitude", "Wavelength", "Wave2Amplitude", "Wavelength2", "BaseOffset"});
        if (!n.empty()) {
            if (value.empty()) {
                m_asking = n;
                return {};
            }
            return setNumber(ctx, n, value);
        }
        return "Unknown input: \"" + text + "\"";
    }

    std::string rebuild(CommandContext& ctx)
    {
        m_result = {};
        const ON_Curve* c = curveOf(ctx.doc, m_curve);
        if (!c) return "The curve is gone.";
        m_size = c->BoundingBox().Diagonal().Length();  // the panel's sliders reach as far as the curve is large
        ON_Plane plane;
        const double tol = std::max(ctx.doc.absoluteTolerance(), 1e-6);
        if (!growthPlane(*c, ctx.cplane, tol, plane)) return "The curve must lie in one plane.";
        std::vector<ON_3dPoint> pts;
        bool closed = false;
        const double spacing = std::max(1e-3, std::min(m_p.wavelength, m_p.wavelength2) / 6);
        if (!ribbonSamples(*c, spacing, pts, closed)) return "The curve is too short.";
        m_result = growthRibbon(pts, closed, plane, m_p);
        return m_result.why;
    }

    RibbonParams m_p;
    bool m_edges = true;
    std::string m_asking;
    ObjectId m_curve = 0;
    double m_size = 0;
    RibbonResult m_result;
};

}  // namespace dn

DN_COMMAND("DiffGrowth", dn::DiffGrowthCommand())
DN_COMMAND("GrowthRibbon", dn::GrowthRibbonCommand())
