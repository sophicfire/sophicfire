// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FoldedShell (docs/commands/folded_shell.md, batch 18): centerlines -> folded strips -> pushed up -> SubD, mesh,
// surfaces or lines. The model is in core/FoldedShell.

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>

#include "core/Command.h"
#include "core/FoldedShell.h"
#include "core/History.h"
#include "core/PointInput.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool starts(const std::string& word, const std::string& typed) { return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0; }
std::pair<std::string, std::string> split(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

const char* outputName(FoldedShellOutput o)
{
    switch (o) {
    case FoldedShellOutput::SubD: return "SubD";
    case FoldedShellOutput::Mesh: return "Mesh";
    case FoldedShellOutput::Surfaces: return "Surfaces";
    case FoldedShellOutput::Lines: return "Lines";
    }
    return "SubD";
}

// Kept while the program runs (the card: options remembered after the command).
FoldedShellOptions& remembered()
{
    static FoldedShellOptions o;
    return o;
}

const ON_Curve* curveOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
}

// The plane the shell is worked out on: the construction plane moved (along its normal) to the first curve's start.
ON_Plane planeFor(const std::vector<const ON_Curve*>& curves, const ON_Plane& cplane)
{
    ON_Plane pl = cplane;
    if (!curves.empty() && curves.front()) {
        const ON_3dPoint p = curves.front()->PointAtStart();
        pl.SetOrigin(cplane.origin + cplane.zaxis * cplane.DistanceTo(p));
    }
    return pl;
}

ON_Xform toWorld(const ON_Plane& pl)
{
    ON_Xform xf(1.0);
    for (int r = 0; r < 3; ++r) {
        xf.m_xform[r][0] = pl.xaxis[r];
        xf.m_xform[r][1] = pl.yaxis[r];
        xf.m_xform[r][2] = pl.zaxis[r];
        xf.m_xform[r][3] = pl.origin[r];
    }
    return xf;
}

// The curves as straight pieces in plane coordinates: polylines and lines by their vertices, other curves divided (by
// parameter) into pieces about a strip width long.
std::vector<std::pair<ON_2dPoint, ON_2dPoint>> piecesOf(const std::vector<const ON_Curve*>& curves, const ON_Plane& pl,
                                                       double width)
{
    std::vector<std::pair<ON_2dPoint, ON_2dPoint>> out;
    auto flat = [&](const ON_3dPoint& p) {
        double u = 0, v = 0;
        pl.ClosestPointTo(p, &u, &v);
        return ON_2dPoint(u, v);
    };
    for (const ON_Curve* c : curves) {
        if (!c) continue;
        ON_SimpleArray<ON_3dPoint> pts;
        std::vector<ON_3dPoint> vs;
        if (c->IsPolyline(&pts) >= 2) {
            for (int i = 0; i < pts.Count(); ++i) vs.push_back(pts[i]);
        } else if (c->IsLinear()) {
            vs = {c->PointAtStart(), c->PointAtEnd()};
        } else {
            // Its length near enough from 64 chords; then evenly by parameter.
            const ON_Interval d = c->Domain();
            double len = 0;
            for (int i = 0; i < 64; ++i) len += c->PointAt(d.ParameterAt(i / 64.0)).DistanceTo(c->PointAt(d.ParameterAt((i + 1) / 64.0)));
            const int n = std::clamp(int(std::ceil(len / std::max(width, 1e-9))), 2, 200);
            for (int i = 0; i <= n; ++i) vs.push_back(c->PointAt(d.ParameterAt(double(i) / n)));
        }
        for (size_t i = 0; i + 1 < vs.size(); ++i) out.push_back({flat(vs[i]), flat(vs[i + 1])});
    }
    return out;
}

// What one run makes: geometry in slot order; for Lines, which sublayer each goes on (0 ridge, 1 valley, 2 edges).
struct Made {
    std::vector<std::unique_ptr<ON_Geometry>> pieces;
    std::vector<int> kinds;
    std::string why;
};

Made makeShell(const FoldedShellSim& sim, const ON_Plane& pl, FoldedShellOutput out)
{
    Made m;
    const ON_Xform xf = toWorld(pl);
    switch (out) {
    case FoldedShellOutput::SubD:
        if (auto s = foldedShellSubD(sim, xf, &m.why)) m.pieces.push_back(std::move(s));
        break;
    case FoldedShellOutput::Mesh: m.pieces.push_back(foldedShellMesh(sim, xf)); break;
    case FoldedShellOutput::Surfaces:
        for (auto& s : foldedShellSurfaces(sim, xf)) m.pieces.push_back(std::move(s));
        break;
    case FoldedShellOutput::Lines: {
        const FoldedShellLines ls = foldedShellPolylines(sim, xf);
        int kind = 0;
        for (const auto* group : {&ls.ridge, &ls.valley, &ls.edge}) {
            for (const auto& p : *group) {
                ON_Polyline pl3;
                for (const auto& q : p) pl3.Append(q);
                m.pieces.push_back(std::make_unique<ON_PolylineCurve>(pl3));
                m.kinds.push_back(kind);
            }
            ++kind;
        }
        break;
    }
    }
    if (m.pieces.empty() && m.why.empty()) m.why = "No folded shell could be made.";
    return m;
}

// History (docs/commands/history.md): the shell again from the centerlines as they are now, with the same options and
// the same number of steps.
std::vector<std::unique_ptr<ON_Geometry>> foldedShellAgain(const HistoryRecord& r, const std::vector<const ON_Geometry*>& parents,
                                                          double, std::string& why)
{
    FoldedShellOptions o;
    o.width = r.value("width", o.width);
    o.folds = int(r.value("folds", o.folds));
    o.segments = int(r.value("segments", o.segments));
    o.force = r.value("force", o.force);
    o.ridge = r.value("ridge", o.ridge);
    o.valley = r.value("valley", o.valley);
    o.supports = FoldedShellSupports(int(r.value("supports", 0)));
    o.output = FoldedShellOutput(int(r.value("output", 0)));
    const int steps = int(r.value("steps", 200));
    ON_Plane cplane(r.point("origin", ON_3dPoint::Origin), ON_3dVector(r.point("xaxis", ON_3dPoint(1, 0, 0))),
                    ON_3dVector(r.point("yaxis", ON_3dPoint(0, 1, 0))));
    std::vector<const ON_Curve*> curves;
    for (const ON_Geometry* g : parents) curves.push_back(ON_Curve::Cast(g));
    const ON_Plane pl = planeFor(curves, cplane);
    std::vector<ON_2dPoint> pins;
    for (size_t k = 0; k + 1 < r.numbers.size(); k += 2) pins.push_back(ON_2dPoint(r.numbers[k], r.numbers[k + 1]));
    const double tol = r.value("tol", 0.001);
    FoldedShellSim sim = buildFoldedShell(foldedShellGraph(piecesOf(curves, pl, o.width), tol), o, pins, &why);
    if (sim.strips.empty()) return {};
    sim.step(steps);
    Made m = makeShell(sim, pl, o.output);
    if (!m.why.empty()) why = m.why;
    return std::move(m.pieces);
}

class FoldedShellCommand : public Command {
public:
    const char* name() const override { return "FoldedShell"; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        m_o = remembered();
        m_cplane = ctx.cplane;
        for (ObjectId id : ctx.doc.selected())
            if (curveOf(ctx.doc, id)) m_curves.push_back(id);
        if (m_curves.empty()) return cont();
        ctx.doc.clearSelection();
        return begin(ctx);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        switch (m_stage) {
        case Stage::Select:
            if (in.kind == Input::Kind::Text && option(in.text, ctx)) return cont();
            if (in.kind != Input::Kind::Enter) return cont("Select centerline curves, then press Enter.");
            for (ObjectId id : ctx.doc.selected())
                if (curveOf(ctx.doc, id) && std::find(m_curves.begin(), m_curves.end(), id) == m_curves.end())
                    m_curves.push_back(id);
            if (m_curves.empty()) return {Step::State::Cancelled, {}, "No curves selected."};
            ctx.doc.clearSelection();
            return begin(ctx);
        case Stage::Value:
            if (in.kind == Input::Kind::Enter) {
                m_stage = Stage::Options;
                return cont();
            }
            if (in.kind == Input::Kind::Text) {
                // "Name=Value" (the panel, or typed in full) sets that option instead of the one asked for.
                if (in.text.find('=') != std::string::npos) {
                    m_stage = Stage::Options;
                    return input(ctx, in);
                }
                std::string why;
                if (!set(m_pending, in.text, why)) return cont(why);
                m_stage = Stage::Options;
                return rebuild(ctx);
            }
            return cont();
        case Stage::Options:
            if (in.kind == Input::Kind::Enter) return make(ctx);
            if (in.kind == Input::Kind::Point) {
                if (m_o.supports != FoldedShellSupports::Pick) return cont("Set Supports=Pick to click support points.");
                double u = 0, v = 0;
                m_plane.ClosestPointTo(in.point, &u, &v);
                m_pins.push_back(ON_2dPoint(u, v));
                return rebuild(ctx);
            }
            if (in.kind == Input::Kind::Text) {
                if (starts("Pause", split(in.text).first) && split(in.text).first.size() >= 2) {
                    const std::string v = split(in.text).second;
                    m_paused = v.empty() ? !m_paused : starts("Yes", v) || starts("On", v) || v == "1";
                    return cont(m_paused ? "Paused." : std::string());
                }
                const bool before = m_o.supports == FoldedShellSupports::Pick;
                if (!option(in.text, ctx)) return cont("Unknown option.");
                if (m_stage == Stage::Value) return cont();
                if (before != (m_o.supports == FoldedShellSupports::Pick)) m_pins.clear();
                return rebuild(ctx);
            }
            return cont();
        }
        return cont();
    }

    bool poll(std::string& message) override
    {
        // Iterations=Live: steps for a short while each time the window asks, until the shell settles.
        if (m_stage == Stage::Select || !m_o.live || m_paused || m_sim.strips.empty() || m_sim.settled()) return false;
        const auto t0 = std::chrono::steady_clock::now();
        do {
            m_sim.step(10);
        } while (!m_sim.settled() && m_sim.steps < 1000000 &&
                 std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(25));
        if (m_sim.settled()) message = "Settled after " + std::to_string(m_sim.steps) + " steps. Press Enter to make it.";
        return true;
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_sim.strips.empty()) return pv;
        const ON_Xform xf = toWorld(m_plane);
        const FoldedShellLines ls = foldedShellPolylines(m_sim, xf);
        auto marks = [&](const std::vector<std::vector<ON_3dPoint>>& lines, ON_Color colour) {
            PreviewMarks m;
            m.color = colour;
            m.width = 1.6f;
            for (const auto& l : lines) {
                ON_Polyline p;
                for (const auto& q : l) p.Append(q);
                m.curves.push_back(std::make_shared<ON_PolylineCurve>(p));
            }
            pv.marks.push_back(std::move(m));
        };
        marks(ls.ridge, ON_Color(0, 190, 170));
        marks(ls.valley, ON_Color(235, 100, 60));
        for (const auto& l : ls.edge) pv.shapes.push_back(l);
        // Across each strip at every segment.
        for (const auto& st : m_sim.strips)
            for (size_t j = 0; j < st.grid.front().size(); ++j) {
                PreviewPolyline p;
                for (const auto& row : st.grid) p.push_back(xf * m_sim.pos[size_t(row[j])]);
                pv.guides.push_back(std::move(p));
            }
        for (size_t i = 0; i < m_sim.pos.size(); ++i)
            if (m_sim.fixed[i]) pv.dots.push_back(xf * m_sim.pos[i]);
        pv.readout = std::to_string(m_sim.steps) + " steps";
        if (m_o.live) pv.readout += m_paused ? " (paused)" : m_sim.settled() ? " (settled)" : "";
        return pv;
    }

private:
    enum class Stage { Select, Options, Value };

    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select centerline curves (lines or polylines in a plane). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectCurves;
            {  // the panel from the first prompt (the user, 2026-12-26); once curves are picked the window shows FoldedShell's own
                auto spec = std::make_shared<PanelSpec>();
                spec->command = "FoldedShell";
                spec->title = QT_TRANSLATE_NOOP("DNURBS", "Folded Shell");
                spec->icon = ":/assets/icons/surface.folded_shell.svg";
                spec->about = QT_TRANSLATE_NOOP("DNURBS", "A shell folded from strips along centerline curves: it is shaped live from them, then made as a SubD, a mesh, surfaces or lines.");
                spec->step = QT_TRANSLATE_NOOP("DNURBS", "Step 1 of 2: click the centerline curves in a view (lines or polylines in one plane), then press Continue (or Enter).");
                spec->done = QT_TRANSLATE_NOOP("DNURBS", "Continue");
                spec->hint = QT_TRANSLATE_NOOP("DNURBS", "Esc cancels.");
                p.panel = spec;
            }
            break;
        case Stage::Value:
            p.foldedShell = true;
            p.text = m_pending + " <" + valueOf(m_pending) + ">";
            if (m_pending == "Output") p.options = {{"SubD", ""}, {"Mesh", ""}, {"Surfaces", ""}, {"Lines", ""}};
            if (m_pending == "Iterations") p.options = {{"Live", ""}};
            if (m_pending == "Supports") p.options = {{"Ends", ""}, {"Pick", ""}};
            return p;
        case Stage::Options:
            p.foldedShell = true;
            p.text = m_o.supports == FoldedShellSupports::Pick ? "Click support points. Press Enter to make the folded shell"
                     : !m_o.live ? "Press Enter to make the folded shell"
                     : m_paused  ? "Paused: Space goes on. Press Enter to make the folded shell"
                                 : "Shaping (live; Space pauses). Press Enter to make the folded shell";
            if (m_o.live) {
                p.spaceTyped = "Pause";
                p.options.push_back({"Pause", m_paused ? "Yes" : "No"});
            }
            break;
        }
        for (const char* n : {"Width", "Folds", "Segments", "Force", "RidgeStiffness", "ValleyStiffness", "Supports",
                              "Iterations", "Output"})
            p.options.push_back({n, valueOf(n)});
        return p;
    }

    std::string valueOf(const std::string& o) const
    {
        if (o == "Width") return num(m_o.width);
        if (o == "Folds") return std::to_string(m_o.folds);
        if (o == "Segments") return std::to_string(m_o.segments);
        if (o == "Force") return num(m_o.force);
        if (o == "RidgeStiffness") return num(m_o.ridge);
        if (o == "ValleyStiffness") return num(m_o.valley);
        if (o == "Supports") return m_o.supports == FoldedShellSupports::Ends ? "Ends" : "Pick";
        if (o == "Iterations") return m_o.live ? "Live" : std::to_string(m_o.iterations);
        if (o == "Output") return outputName(m_o.output);
        return {};
    }

    // An option typed: "Name=Value" sets it; a name alone switches Supports over or asks for the value.
    bool option(const std::string& text, CommandContext&)
    {
        auto [key, value] = split(text);
        for (const char* n : {"Width", "Folds", "Segments", "Force", "RidgeStiffness", "ValleyStiffness", "Supports",
                              "Iterations", "Output"}) {
            if (!starts(n, key)) continue;
            if (!value.empty()) {
                std::string why;
                if (!set(n, value, why)) m_message = why;
                return true;
            }
            if (std::string(n) == "Supports" && m_stage == Stage::Options) {
                m_o.supports = m_o.supports == FoldedShellSupports::Ends ? FoldedShellSupports::Pick : FoldedShellSupports::Ends;
                remembered() = m_o;
                return true;
            }
            if (m_stage == Stage::Options) {
                m_pending = n;
                m_stage = Stage::Value;
            }
            return true;
        }
        return false;
    }

    bool set(const std::string& o, const std::string& v, std::string& why)
    {
        const auto n = parseNumber(v);
        auto whole = [&](int lo, int hi) -> std::optional<int> {
            if (!n || std::abs(*n - std::round(*n)) > 1e-9 || *n < lo || *n > hi) {
                why = "Type a whole number from " + std::to_string(lo) + " to " + std::to_string(hi) + ".";
                return std::nullopt;
            }
            return int(std::lround(*n));
        };
        auto within = [&](double lo, double hi) -> std::optional<double> {
            if (!n || *n < lo || *n > hi) {
                why = "Type a number from " + num(lo) + " to " + num(hi) + ".";
                return std::nullopt;
            }
            return *n;
        };
        if (o == "Width") {
            if (!n || !(*n > 0)) return why = "The width must be more than zero.", false;
            m_o.width = *n;
        } else if (o == "Folds") {
            const auto k = whole(1, 64);
            if (!k) return false;
            m_o.folds = *k;
        } else if (o == "Segments") {
            const auto k = whole(1, 256);
            if (!k) return false;
            m_o.segments = *k;
        } else if (o == "Force") {
            const auto k = within(0, 100000);
            if (!k) return false;
            m_o.force = *k;
        } else if (o == "RidgeStiffness" || o == "ValleyStiffness") {
            const auto k = within(0.1, 100);
            if (!k) return false;
            (o == "RidgeStiffness" ? m_o.ridge : m_o.valley) = *k;
        } else if (o == "Supports") {
            if (starts("Ends", v)) m_o.supports = FoldedShellSupports::Ends;
            else if (starts("Pick", v)) m_o.supports = FoldedShellSupports::Pick;
            else return why = "Type Ends or Pick.", false;
            m_pins.clear();
        } else if (o == "Iterations") {
            if (starts("Live", v)) {
                m_o.live = true;
            } else {
                const auto k = whole(1, 1000000);
                if (!k) return false;
                m_o.live = false;
                m_o.iterations = *k;
            }
        } else if (o == "Output") {
            if (starts("SubD", v)) m_o.output = FoldedShellOutput::SubD;
            else if (starts("Mesh", v)) m_o.output = FoldedShellOutput::Mesh;
            else if (starts("Surfaces", v)) m_o.output = FoldedShellOutput::Surfaces;
            else if (starts("Lines", v)) m_o.output = FoldedShellOutput::Lines;
            else return why = "Type SubD, Mesh, Surfaces or Lines.", false;
        } else {
            return false;
        }
        remembered() = m_o;
        return true;
    }

    std::vector<const ON_Curve*> curves(const CommandContext& ctx) const
    {
        std::vector<const ON_Curve*> out;
        for (ObjectId id : m_curves)
            if (const ON_Curve* c = curveOf(ctx.doc, id)) out.push_back(c);
        return out;
    }

    Step begin(CommandContext& ctx)
    {
        m_stage = Stage::Options;
        m_plane = planeFor(curves(ctx), m_cplane);
        m_graph = foldedShellGraph(piecesOf(curves(ctx), m_plane, m_o.width), ctx.doc.absoluteTolerance());
        if (m_graph.edges.empty()) return {Step::State::Cancelled, {}, "The curves give no centerlines."};
        return rebuild(ctx);
    }

    // The model made again from the start (the same options always give the same shell).
    Step rebuild(CommandContext& ctx)
    {
        std::string why;
        m_graph = foldedShellGraph(piecesOf(curves(ctx), m_plane, m_o.width), ctx.doc.absoluteTolerance());
        m_sim = buildFoldedShell(m_graph, m_o, m_pins, &why);
        m_paused = false;  // the shell starts again from flat, so it runs (Run/Pause, the panel)
        if (!m_sim.strips.empty() && !m_o.live) m_sim.step(m_o.iterations);
        std::string msg = std::move(m_message);
        m_message.clear();
        if (msg.empty()) msg = why;
        return cont(msg);
    }

    Step make(CommandContext& ctx)
    {
        if (m_sim.strips.empty()) {
            std::string why;
            buildFoldedShell(m_graph, m_o, m_pins, &why);
            return cont(why.empty() ? "Nothing to make." : why);
        }
        Made m = makeShell(m_sim, m_plane, m_o.output);
        if (m.pieces.empty()) return {Step::State::Cancelled, {}, m.why};
        std::vector<ObjectId> ids;
        std::array<int, 3> layers = {-1, -1, -1};
        if (m_o.output == FoldedShellOutput::Lines) {
            const int parent = layerFor(ctx.doc, "Folded Shell", -1, ON_Color(90, 90, 90));
            layers = {layerFor(ctx.doc, "Ridge", parent, ON_Color(0, 170, 150)),
                      layerFor(ctx.doc, "Valley", parent, ON_Color(220, 90, 50)),
                      layerFor(ctx.doc, "Edges", parent, ON_Color(110, 110, 110))};
        }
        for (size_t i = 0; i < m.pieces.size(); ++i)
            ids.push_back(ctx.doc.add(*m.pieces[i], m.kinds.empty() ? -1 : layers[size_t(m.kinds[i])]));
        HistoryRecord h;
        h.command = "FoldedShell";
        h.values = {{"width", m_o.width},   {"folds", double(m_o.folds)},       {"segments", double(m_o.segments)},
                    {"force", m_o.force},   {"ridge", m_o.ridge},       {"valley", m_o.valley},
                    {"steps", double(m_sim.steps)}, {"supports", double(int(m_o.supports))},
                    {"output", double(int(m_o.output))}, {"tol", ctx.doc.absoluteTolerance()}};
        h.points = {{"origin", m_cplane.origin}, {"xaxis", ON_3dPoint(m_cplane.xaxis)}, {"yaxis", ON_3dPoint(m_cplane.yaxis)}};
        for (const ON_2dPoint& p : m_pins) h.numbers.insert(h.numbers.end(), {p.x, p.y});
        std::string msg;
        if (m_o.output == FoldedShellOutput::SubD) {
            msg = "Folded shell: a SubD with " + std::to_string(foldedShellFoldSegments(m_sim)) + " crease edges";
        } else if (m_o.output == FoldedShellOutput::Mesh) {
            msg = "Folded shell: a mesh";
        } else if (m_o.output == FoldedShellOutput::Surfaces) {
            msg = "Folded shell: " + std::to_string(ids.size()) + " surfaces";
        } else {
            msg = "Folded shell: " + std::to_string(ids.size()) + " lines on the Ridge, Valley and Edges layers";
        }
        msg += " (" + std::to_string(m_sim.steps) + " steps).";
        if (recordHistory(ctx.doc, ids, m_curves, h)) msg += " History recorded.";
        return {Step::State::Done, {}, msg};
    }

    // The layer `name` inside `parent` (-1: at the top), made when there is none.
    static int layerFor(Document& doc, const std::string& name, int parent, const ON_Color& colour)
    {
        const auto& ls = doc.layers();
        for (size_t i = 0; i < ls.size(); ++i)
            if (ls[i].name == name && ls[i].parent == parent) return int(i);
        Layer l;
        l.name = name;
        l.color = colour;
        l.parent = parent;
        return doc.addLayer(l);
    }

    FoldedShellOptions m_o;
    ON_Plane m_cplane = ON_xy_plane, m_plane = ON_xy_plane;
    std::vector<ObjectId> m_curves;
    std::vector<ON_2dPoint> m_pins;
    FoldedShellGraph m_graph;
    FoldedShellSim m_sim;
    Stage m_stage = Stage::Select;
    bool m_paused = false;  // Pause (Space, the panel's Run/Pause): Live stops stepping
    std::string m_pending, m_message;
};

}  // namespace

}  // namespace dn

DN_COMMAND("FoldedShell", dn::FoldedShellCommand())
DN_HISTORY("FoldedShell", dn::foldedShellAgain)
