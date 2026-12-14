// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Grid and snapping (docs/commands/grid_snap.md): Grid, GridOptions, SnapSize, Snap (Grid Snap), Ortho, OrthoAngle,
// SetRotateIncrement, ViewportProperties.
//
// They read and set the window's grid and switches through CommandContext::gridSnapState / setGridSnapState (the grid
// is the active viewport's, kept with it in the 3dm; the switches are this Mac's). Like view changes, none is an undo
// step (card section 2). A change takes effect at once.
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Command.h"
#include "core/GridSnap.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string key(const std::string& s)
{
    std::string out;
    for (unsigned char c : s)
        if (!std::isspace(c) && c != '_' && c != '-' && c != ',') out.push_back(char(std::tolower(c)));
    return out;
}

// `typed` is a start of `name` (any case), as options are typed.
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = key(typed), n = key(name);
    return !t.empty() && n.rfind(t, 0) == 0;
}

std::string num(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

// Yes / No typed ("" turns it over).
bool yesNo(const std::string& value, bool now)
{
    const std::string v = key(value);
    if (v.empty() || v == "toggle") return !now;
    return v == "yes" || v == "y" || v == "true" || v == "on" || v == "1";
}

Step finished(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step more(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const char* kNoViewport = "No viewport to do that in.";

std::optional<GridSnapState> state(const CommandContext& ctx) { return ctx.gridSnapState ? ctx.gridSnapState() : std::nullopt; }

// Words one at a time ("Spacing=5 MajorEvery=4" from a macro or a button).
std::vector<std::string> words(const std::string& t)
{
    std::vector<std::string> out;
    size_t at = 0;
    while (at < t.size()) {
        const size_t sp = t.find(' ', at);
        std::string w = t.substr(at, sp == std::string::npos ? std::string::npos : sp - at);
        at = sp == std::string::npos ? t.size() : sp + 1;
        if (!w.empty()) out.push_back(std::move(w));
    }
    return out;
}

// Grid / GridOptions: the active viewport's grid, as options; each change at once. Apply=All gives every viewport the
// same grid. Grid's buttons: On, Off (the grid shown or not), Size (the spacing asked for).
class GridOptionsCommand : public Command {
public:
    explicit GridOptionsCommand(const char* name) : m_name(name) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        const auto s = state(ctx);
        if (!s) return cancelled(kNoViewport);
        if (s->page) return cancelled("A page layout has no grid: SnapSize sets its Grid Snap step.");
        m_state = *s;
        m_field = None;
        m_all = false;
        if (args.empty()) return more(prompt());
        const std::string k = key(args);
        if (k == "on" || k == "off" || k == "toggle") {
            m_state.grid.showGrid = k == "toggle" ? !m_state.grid.showGrid : k == "on";
            apply(ctx);
            return finished(m_state.grid.showGrid ? "Grid shown." : "Grid hidden.");
        }
        if (k == "size") {
            m_field = Spacing;
            return more(prompt());
        }
        const Step s2 = text(ctx, args);
        // Settings given with the command (a macro or a button) and nothing left to ask: done.
        if (s2.state == Step::State::Continue && s2.message.empty() && m_field == None) return finished(gridSummary(m_state.grid) + ".");
        return s2;
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
            if (m_field != None && in.kind == Input::Kind::Enter) {  // the value kept as it is
                m_field = None;
                return more(prompt());
            }
            return finished(in.kind == Input::Kind::Enter ? gridSummary(m_state.grid) + "." : std::string());
        }
        if (in.kind != Input::Kind::Text) return more(prompt());
        return text(ctx, in.text);
    }

private:
    enum Field { None, Spacing, MajorEvery, Extents, SnapSpacing };

    Prompt prompt() const
    {
        Prompt p;
        const GridSettings& g = m_state.grid;
        switch (m_field) {
        case Spacing: p.text = "Grid line spacing <" + num(g.spacing) + ">"; return p;
        case MajorEvery: p.text = "A thick line every how many lines <" + std::to_string(g.majorEvery) + ">"; return p;
        case Extents: p.text = "Grid extents, from the middle out <" + num(g.extents) + ">"; return p;
        case SnapSpacing: p.text = "Grid snap spacing <" + num(g.snapSpacing) + ">"; return p;
        case None: break;
        }
        p.text = "Grid options. Press Enter when done";
        p.options.push_back({"ShowGrid", g.showGrid ? "Yes" : "No"});
        p.options.push_back({"ShowAxes", g.showAxes ? "Yes" : "No"});
        p.options.push_back({"ShowWorldAxes", g.showWorldAxes ? "Yes" : "No"});  // card 58F: the icon in the corner
        p.options.push_back({"Spacing", num(g.spacing)});
        p.options.push_back({"MajorEvery", std::to_string(g.majorEvery)});
        p.options.push_back({"Extents", num(g.extents)});
        p.options.push_back({"SnapSpacing", num(g.snapSpacing)});
        p.options.push_back({"Apply", m_all ? "All" : "Current"});
        return p;
    }

    void apply(CommandContext& ctx)
    {
        m_state.grid = saneGrid(m_state.grid);
        if (ctx.setGridSnapState) ctx.setGridSnapState(m_state, m_all);
    }

    // A number for a field; empty when taken, else what is wrong.
    std::string setField(CommandContext& ctx, Field f, const std::string& value)
    {
        const auto n = parseNumber(value);
        if (!n || !std::isfinite(*n)) return "Type a number.";
        GridSettings& g = m_state.grid;
        switch (f) {
        case Spacing:
            if (!(*n > 0)) return "The spacing is more than 0.";
            // The snap step follows the spacing while they were the same (card section 2: by default as the spacing).
            if (g.snapSpacing == g.spacing) g.snapSpacing = *n;
            // The extents stay a distance (card section 2: how far out from the middle); saneGrid keeps at least one line.
            g.spacing = *n;
            break;
        case MajorEvery:
            if (*n < 1 || *n != std::floor(*n)) return "Type a whole number, 1 or more.";
            g.majorEvery = int(*n);
            break;
        case Extents:
            if (!(*n > 0)) return "The extents are more than 0.";
            g.extents = *n;
            break;
        case SnapSpacing:
            if (!(*n > 0)) return "The snap spacing is more than 0.";
            g.snapSpacing = *n;
            break;
        case None: return {};
        }
        apply(ctx);
        return {};
    }

    Step text(CommandContext& ctx, const std::string& t)
    {
        if (m_field != None) {
            const std::string why = setField(ctx, Field(m_field), t);
            if (!why.empty()) return more(prompt(), why);
            m_field = None;
            return more(prompt());
        }
        if (t.find(' ') != std::string::npos) {
            Step last = more(prompt());
            for (const std::string& w : words(t)) {
                last = text(ctx, w);
                if (last.state != Step::State::Continue || !last.message.empty()) return last;
            }
            return last;
        }
        const size_t eq = t.find('=');
        const std::string name = eq == std::string::npos ? t : t.substr(0, eq);
        const std::string value = eq == std::string::npos ? std::string() : t.substr(eq + 1);
        if (isOption(name, "ShowGrid")) {
            m_state.grid.showGrid = yesNo(value, m_state.grid.showGrid);
            apply(ctx);
            return more(prompt());
        }
        if (isOption(name, "ShowWorldAxes") && key(name).size() > 5) {  // card 58F ("Show" alone is ShowGrid's)
            m_state.grid.showWorldAxes = yesNo(value, m_state.grid.showWorldAxes);
            apply(ctx);
            return more(prompt());
        }
        if (isOption(name, "ShowAxes")) {
            m_state.grid.showAxes = yesNo(value, m_state.grid.showAxes);
            apply(ctx);
            return more(prompt());
        }
        if (isOption(name, "Apply")) {
            const std::string v = key(value);
            m_all = v.empty() ? !m_all : v.rfind("a", 0) == 0;
            if (m_all) apply(ctx);  // every viewport gets this grid now
            return more(prompt());
        }
        struct Num {
            const char* name;
            Field field;
        };
        // "S" alone is SnapSpacing's start too: Spacing is listed first and wins, as the option list shows it first.
        for (const Num& n : {Num{"Spacing", Spacing}, Num{"MajorEvery", MajorEvery}, Num{"Extents", Extents},
                             Num{"SnapSpacing", SnapSpacing}})
            if (isOption(name, n.name)) {
                if (value.empty()) {
                    m_field = n.field;
                    return more(prompt());
                }
                const std::string why = setField(ctx, n.field, value);
                return more(prompt(), why);
            }
        return more(prompt(), "Unknown input: \"" + t + "\"");
    }

    const char* m_name;
    GridSnapState m_state;
    int m_field = None;
    bool m_all = false;
};

// One number for the state: SnapSize (Grid Snap's step), OrthoAngle (degrees), SetRotateIncrement (degrees).
class GridNumberCommand : public Command {
public:
    enum class Kind { SnapSize, OrthoAngle, RotateIncrement };
    GridNumberCommand(const char* name, Kind kind) : m_name(name), m_kind(kind) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        const auto s = state(ctx);
        if (!s) return cancelled(kNoViewport);
        m_state = *s;
        if (!args.empty()) return input(ctx, Input::typed(args));
        return more(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return finished({});  // kept as it is
        if (in.kind != Input::Kind::Text) return more(prompt());
        const auto v = parseNumber(in.text);
        if (!v || !std::isfinite(*v)) return more(prompt(), "Type a number.");
        std::string msg;
        switch (m_kind) {
        case Kind::SnapSize:
            if (!(*v > 0)) return more(prompt(), "The snap spacing is more than 0.");
            if (m_state.page) m_state.pageSnap = *v;
            else m_state.grid.snapSpacing = *v;
            msg = "Grid snap spacing " + num(*v) + (m_state.page ? " on pages." : ".");
            break;
        case Kind::OrthoAngle:
            if (!(*v > 0 && *v <= 180)) return more(prompt(), "The angle is more than 0 and at most 180 degrees.");
            m_state.orthoAngle = *v;
            msg = "Ortho angle " + num(*v) + " degrees.";
            break;
        case Kind::RotateIncrement:
            if (!(*v > 0 && *v <= 180)) return more(prompt(), "The angle is more than 0 and at most 180 degrees.");
            m_state.rotateIncrement = *v;
            msg = "The arrow keys turn the view " + num(*v) + " degrees.";
            break;
        }
        if (ctx.setGridSnapState) ctx.setGridSnapState(m_state, false);
        return finished(msg);
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        switch (m_kind) {
        case Kind::SnapSize:
            p.text = std::string(m_state.page ? "Grid snap spacing on pages" : "Grid snap spacing") + " <" +
                     num(m_state.page ? m_state.pageSnap : m_state.grid.snapSpacing) + ">";
            break;
        case Kind::OrthoAngle: p.text = "Ortho angle: 90, 45, 30, 15 or any <" + num(m_state.orthoAngle) + ">"; break;
        case Kind::RotateIncrement: p.text = "Degrees an arrow key turns the view <" + num(m_state.rotateIncrement) + ">"; break;
        }
        return p;
    }
    const char* m_name;
    Kind m_kind;
    GridSnapState m_state;
};

// Snap (Grid Snap, F9) and Ortho (F8): turned over, or On / Off.
class GridSwitchCommand : public Command {
public:
    enum class Kind { GridSnap, Ortho };
    GridSwitchCommand(const char* name, Kind kind) : m_name(name), m_kind(kind) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    bool takesArguments() const override { return true; }  // card 77G: "Snap Off" on a line sets it

    Step start(CommandContext& ctx, const std::string& args) override
    {
        auto s = state(ctx);
        if (!s) return cancelled(kNoViewport);
        bool& on = m_kind == Kind::GridSnap ? s->gridSnap : s->ortho;
        const std::string k = key(args);
        if (!k.empty() && k != "on" && k != "off" && k != "toggle") return cancelled("Type On, Off or Toggle.");
        on = k == "on" ? true : k == "off" ? false : !on;
        if (ctx.setGridSnapState) ctx.setGridSnapState(*s, false);
        return finished(std::string(m_kind == Kind::GridSnap ? "Grid Snap " : "Ortho ") + (on ? "on." : "off."));
    }
    Step input(CommandContext&, const Input&) override { return finished({}); }

private:
    const char* m_name;
    Kind m_kind;
};

// ViewportProperties: the window's small Viewport Properties window for the active viewport (card decision 6). Its
// toolbar buttons: Target, Camera and Target (placed by clicks), Toggle Projection, Lens Length.
class ViewportPropertiesCommand : public Command {
public:
    const char* name() const override { return "ViewportProperties"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const std::string k = key(args);
        std::string op = "viewportproperties";
        if (k == "target") op += ":target";
        else if (k == "cameraandtarget") op += ":cameraandtarget";
        else if (k == "toggleprojection") op += ":toggleprojection";
        else if (k == "lenslength" || k == "lens") op += ":lens";
        else if (!k.empty()) return cancelled("Unknown input: \"" + args + "\"");
        if (!ctx.viewAction || !ctx.viewAction(op, 0)) return cancelled(kNoViewport);
        return finished({});
    }
    Step input(CommandContext&, const Input&) override { return finished({}); }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Grid", dn::GridOptionsCommand("Grid"))
DN_COMMAND("GridOptions", dn::GridOptionsCommand("GridOptions"))
DN_COMMAND("SnapSize", dn::GridNumberCommand("SnapSize", dn::GridNumberCommand::Kind::SnapSize))
DN_COMMAND("OrthoAngle", dn::GridNumberCommand("OrthoAngle", dn::GridNumberCommand::Kind::OrthoAngle))
DN_COMMAND("Setrotateincrement", dn::GridNumberCommand("Setrotateincrement", dn::GridNumberCommand::Kind::RotateIncrement))
DN_COMMAND("Snap", dn::GridSwitchCommand("Snap", dn::GridSwitchCommand::Kind::GridSnap))
DN_COMMAND("Ortho", dn::GridSwitchCommand("Ortho", dn::GridSwitchCommand::Kind::Ortho))
DN_COMMAND("ViewportProperties", dn::ViewportPropertiesCommand())
