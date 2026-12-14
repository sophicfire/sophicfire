// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19 (docs/commands/solid_split_transform.md): Gumball, ScaleByPlane, ScalePositions, NudgeCPlane, RemapCPlane,
// AutoAlignCPlane and MPlane. The sums are in core/TransformCPlane; what the window keeps (the gumball's switch, the
// viewports' construction planes, a plane following an object) is reached through CommandContext.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "core/Command.h"
#include "core/ControlPoints.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/TransformCPlane.h"
#include "core/commands/AxisNudgeCommands.h"
#include "core/commands/CPlaneCommand.h"
#include "core/commands/TransformCommand.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string trim(const std::string& s)
{
    const auto a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// "Name=Value" split (value empty when there is no "="), both lower case and trimmed.
std::pair<std::string, std::string> option(const std::string& text)
{
    const std::string t = lower(trim(text));
    const auto eq = t.find('=');
    if (eq == std::string::npos) return {t, {}};
    return {trim(t.substr(0, eq)), trim(t.substr(eq + 1))};
}

// A yes / no value: "yes", "on", "true" turn it on; "no", "off", "false" off; anything else (or nothing) turns it over.
bool switched(bool now, const std::string& value)
{
    if (value == "yes" || value == "on" || value == "true") return true;
    if (value == "no" || value == "off" || value == "false") return false;
    return !now;
}

void addMovedPreview(const Document& doc, ObjectId id, const ON_Xform& xf, Preview& pv)
{
    if (auto g = transformedTarget(doc, id, xf))
        for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
}

// The plane a ScaleByPlane option names, or the construction plane.
ON_Plane namedPlane(const std::string& which, const ON_Plane& cplane)
{
    if (which == "WorldTop") return worldCPlane("Top");
    if (which == "WorldFront") return worldCPlane("Front");
    if (which == "WorldRight") return worldCPlane("Right");
    return cplane;
}

}  // namespace

// ---------------------------------------------------------------- Gumball

// The gumball's switch and alignment. Typed or from a macro with a word ("Gumball Off", "Gumball CPlane") it does that at
// once; alone it shows the state as options and each click changes it there and then; Enter ends.
class GumballCommand : public Command {
public:
    const char* name() const override { return "Gumball"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.gumballState || !ctx.setGumballState) return cancelled("Gumball: no viewport here.");
        if (!trim(args).empty()) {
            if (!apply(ctx, args)) return cancelled("Unknown option: \"" + args + "\"");
            return done(stateLine(ctx));
        }
        return cont(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return done(stateLine(ctx));
        if (in.kind == Input::Kind::Text) {
            if (!apply(ctx, in.text)) return cont(prompt(ctx), "Unknown option: \"" + in.text + "\"");
            return cont(prompt(ctx), stateLine(ctx));
        }
        return cont(prompt(ctx));
    }

private:
    static const char* alignName(int a) { return a == 1 ? "CPlane" : a == 2 ? "World" : "Object"; }
    Prompt prompt(const CommandContext& ctx) const
    {
        const auto s = ctx.gumballState();
        Prompt p;
        p.text = "Gumball. Press Enter when done";
        p.options = {{"Enabled", s.on ? "Yes" : "No"}, {"Toggle", ""}, {"Align", alignName(s.align)}};
        return p;
    }
    static std::string stateLine(const CommandContext& ctx)
    {
        const auto s = ctx.gumballState();
        return std::string("Gumball ") + (s.on ? "on" : "off") + ", aligned to " + alignName(s.align) + ".";
    }
    // False when the words are not an option.
    static bool apply(CommandContext& ctx, const std::string& text)
    {
        auto s = ctx.gumballState();
        const auto [name, value] = option(text);
        if (name == "on") s.on = true;
        else if (name == "off") s.on = false;
        else if (name == "toggle") s.on = !s.on;
        else if (name == "enabled") s.on = switched(s.on, value);
        else if (name == "object") s.align = 0;
        else if (name == "cplane") s.align = 1;
        else if (name == "world") s.align = 2;
        else if (name == "align") {
            if (value == "object") s.align = 0;
            else if (value == "cplane") s.align = 1;
            else if (value == "world") s.align = 2;
            else if (value.empty()) s.align = (s.align + 1) % 3;
            else return false;
        } else {
            return false;
        }
        ctx.setGumballState(s);
        return true;
    }
};

// ---------------------------------------------------------------- ScaleByPlane

// Scales in the two directions of a plane, each by its own factor, about an origin; along the plane's normal nothing
// changes. Each factor is typed or given by two reference points (the second's distance from the origin over the first's).
class ScaleByPlaneCommand : public Command {
public:
    const char* name() const override { return "ScaleByPlane"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const std::string a = lower(args);
        if (a.find("worldtop") != std::string::npos) m_which = "WorldTop";
        else if (a.find("worldfront") != std::string::npos) m_which = "WorldFront";
        else if (a.find("worldright") != std::string::npos) m_which = "WorldRight";
        m_objects = transformTargets(ctx.doc);
        m_stage = m_objects.empty() ? Stage::Select : Stage::Origin;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            const auto [name, value] = option(in.text);
            if (name == "copy") return m_copy = switched(m_copy, value), cont(prompt());
            if (name == "plane") {
                static const char* order[] = {"CPlane", "WorldTop", "WorldFront", "WorldRight"};
                int k = 0;
                for (int i = 0; i < 4; ++i)
                    if (lower(order[i]) == (value.empty() ? lower(m_which) : value)) k = value.empty() ? (i + 1) % 4 : i;
                m_which = order[k];
                return cont(prompt());
            }
        }
        std::optional<ON_3dPoint> p;
        std::optional<double> n;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) {
            n = parseNumber(in.text);
            if (!n) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        }
        switch (m_stage) {
        case Stage::Select:
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            m_objects = transformTargets(ctx.doc);
            if (m_objects.empty()) return cancelled();
            m_stage = Stage::Origin;
            return cont(prompt());
        case Stage::Origin:
            if (!p) return in.kind == Input::Kind::Enter ? cancelled() : cont(prompt());
            m_plane = namedPlane(m_which, ctx.cplane);
            m_plane.SetOrigin(*p);
            ctx.lastPoint = p;
            m_stage = Stage::XFirst;
            return cont(prompt());
        case Stage::XFirst:
        case Stage::YFirst: {
            const bool x = m_stage == Stage::XFirst;
            if (!x && in.kind == Input::Kind::Enter) return m_fy = m_fx, apply(ctx);  // the same both ways
            if (n) {
                if (!(std::abs(*n) > 1e-12)) return cont(prompt(), "A scale factor cannot be zero.");
                (x ? m_fx : m_fy) = *n;
                if (!x) return apply(ctx);
                m_stage = Stage::YFirst;
                return cont(prompt());
            }
            if (!p) return in.kind == Input::Kind::Enter ? cancelled() : cont(prompt());
            if (p->DistanceTo(m_plane.origin) < 1e-9) return cont(prompt(), "The reference point cannot be the origin.");
            m_ref = *p;
            m_stage = x ? Stage::XSecond : Stage::YSecond;
            return cont(prompt());
        }
        case Stage::XSecond:
        case Stage::YSecond: {
            const bool x = m_stage == Stage::XSecond;
            const double f = p ? factorTo(*p) : n ? *n : 0;
            if (!(std::abs(f) > 1e-12)) return cont(prompt(), "A scale factor cannot be zero.");
            (x ? m_fx : m_fy) = f;
            if (!x) return apply(ctx);
            m_stage = Stage::YFirst;
            return cont(prompt());
        }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (int(m_stage) < int(Stage::XFirst)) return pv;
        double fx = m_fx, fy = m_stage == Stage::XFirst || m_stage == Stage::XSecond ? m_fx : m_fy;
        if ((m_stage == Stage::XSecond || m_stage == Stage::YSecond) && cursor.IsValid()) {
            const double f = factorTo(cursor);
            if (std::abs(f) > 1e-12) (m_stage == Stage::XSecond ? fx : fy) = f;
            if (m_stage == Stage::XSecond) fy = fx;
            pv.guides.push_back({m_plane.origin, cursor});
            pv.readout = "×" + number(m_stage == Stage::XSecond ? fx : fy);
        }
        for (ObjectId id : m_objects) addMovedPreview(ctx.doc, id, scaleByPlaneXform(m_plane, fx, fy), pv);
        pv.markers.push_back(m_plane.origin);
        return pv;
    }

private:
    enum class Stage { Select, Origin, XFirst, XSecond, YFirst, YSecond };
    double factorTo(const ON_3dPoint& p) const
    {
        const double d0 = m_ref.DistanceTo(m_plane.origin);
        return d0 > 1e-12 ? p.DistanceTo(m_plane.origin) / d0 : 0;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.options = {{"Plane", m_which}, {"Copy", m_copy ? "Yes" : "No"}};
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select objects to scale. Press Enter when done";
            p.selectObjects = true;
            break;
        case Stage::Origin: p.text = "Origin point"; break;
        case Stage::XFirst: p.text = "Scale factor along the plane's X or first reference point <" + number(m_fx) + ">"; break;
        case Stage::XSecond: p.text = "Second reference point (X)"; break;
        case Stage::YFirst:
            p.text = "Scale factor along the plane's Y or first reference point. Press Enter for the same as X <" +
                     number(m_fx) + ">";
            break;
        case Stage::YSecond: p.text = "Second reference point (Y)"; break;
        }
        return p;
    }
    Step apply(CommandContext& ctx)
    {
        std::vector<ObjectId> copies;
        const std::string problem = applyTransform(ctx.doc, m_objects, scaleByPlaneXform(m_plane, m_fx, m_fy), m_copy, copies);
        if (m_copy && !copies.empty()) ctx.doc.setSelection(copies);
        return done(problem.empty() ? "Scaled ×" + number(m_fx) + " along X, ×" + number(m_fy) + " along Y." : problem);
    }
    Stage m_stage = Stage::Select;
    std::string m_which = "CPlane";
    bool m_copy = false;
    double m_fx = 1, m_fy = 1;
    ON_3dPoint m_ref = ON_3dPoint::UnsetPoint;
    ON_Plane m_plane;
    std::vector<ObjectId> m_objects;
};

// ---------------------------------------------------------------- ScalePositions

// Moves each selected object as if its bounding box's centre were scaled about the origin; the objects keep their size.
class ScalePositionsCommand : public Command {
public:
    const char* name() const override { return "ScalePositions"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_objects = ctx.doc.selected();
        m_stage = m_objects.empty() ? Stage::Select : Stage::Origin;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            const auto [name, value] = option(in.text);
            if (name == "copy") return m_copy = switched(m_copy, value), cont(prompt());
        }
        std::optional<ON_3dPoint> p;
        std::optional<double> n;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) {
            n = parseNumber(in.text);
            if (!n) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        }
        switch (m_stage) {
        case Stage::Select:
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            m_objects = ctx.doc.selected();
            if (m_objects.empty()) return cancelled();
            m_stage = Stage::Origin;
            return cont(prompt());
        case Stage::Origin:
            if (!p) return in.kind == Input::Kind::Enter ? cancelled() : cont(prompt());
            m_origin = *p;
            ctx.lastPoint = p;
            m_stage = Stage::Factor;
            return cont(prompt());
        case Stage::Factor:
            if (in.kind == Input::Kind::Enter) return apply(ctx, m_factor);
            if (n) return apply(ctx, *n);
            if (!p) return cont(prompt());
            if (p->DistanceTo(m_origin) < 1e-9) return cont(prompt(), "The reference point cannot be the origin.");
            m_ref = *p;
            m_stage = Stage::Second;
            return cont(prompt());
        case Stage::Second: {
            const double f = p ? factorTo(*p) : n ? *n : 0;
            return apply(ctx, f);
        }
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage != Stage::Factor && m_stage != Stage::Second) return pv;
        double f = m_factor;
        if (m_stage == Stage::Second && cursor.IsValid()) {
            f = factorTo(cursor);
            pv.guides.push_back({m_origin, cursor});
            pv.readout = "×" + number(f);
        }
        for (ObjectId id : m_objects) {
            const ON_3dPoint c = objectCentre(ctx.doc, id);
            if (c.IsValid()) addMovedPreview(ctx.doc, id, scalePositionMove(c, m_origin, f), pv);
        }
        pv.markers.push_back(m_origin);
        return pv;
    }

private:
    enum class Stage { Select, Origin, Factor, Second };
    double factorTo(const ON_3dPoint& p) const
    {
        const double d0 = m_ref.DistanceTo(m_origin);
        return d0 > 1e-12 ? p.DistanceTo(m_origin) / d0 : 0;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.options = {{"Copy", m_copy ? "Yes" : "No"}};
        switch (m_stage) {
        case Stage::Select:
            p.text = "Select objects whose positions to scale. Press Enter when done";
            p.selectObjects = true;
            break;
        case Stage::Origin: p.text = "Origin point"; break;
        case Stage::Factor: p.text = "Scale factor or first reference point <" + number(m_factor) + ">"; break;
        case Stage::Second: p.text = "Second reference point"; break;
        }
        return p;
    }
    Step apply(CommandContext& ctx, double f)
    {
        if (!std::isfinite(f)) return cont(prompt(), "Type a scale factor.");
        m_factor = f;
        std::vector<ObjectId> copies;
        std::string problem;
        for (ObjectId id : m_objects) {
            const ON_3dPoint c = objectCentre(ctx.doc, id);
            if (!c.IsValid()) continue;
            const std::string why = applyTransform(ctx.doc, {id}, scalePositionMove(c, m_origin, f), m_copy, copies);
            if (problem.empty()) problem = why;
        }
        if (m_copy && !copies.empty()) ctx.doc.setSelection(copies);
        const size_t k = m_objects.size();
        return done(problem.empty() ? std::to_string(k) + (k == 1 ? " object" : " objects") + " moved, positions ×" + number(f) + "."
                                    : problem);
    }
    Stage m_stage = Stage::Select;
    bool m_copy = false;
    double m_factor = 1;
    ON_3dPoint m_origin = ON_3dPoint::UnsetPoint, m_ref = ON_3dPoint::UnsetPoint;
    std::vector<ObjectId> m_objects;
};

// ---------------------------------------------------------------- NudgeCPlane

// Moves the active viewport's construction plane one nudge step (StepSize's distance) along its own axes. With a word
// ("NudgeCPlane Up") it moves once; alone, each click on an option moves it again, Enter ends.
class NudgeCPlaneCommand : public Command {
public:
    const char* name() const override { return "NudgeCPlane"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.setCPlane) return cancelled("NudgeCPlane: no viewport here.");
        m_step = nudgeSteps().distance;
        if (!trim(args).empty()) {
            const std::string line = nudge(ctx, args);
            return line.empty() ? cancelled("Unknown option: \"" + args + "\"") : done(line);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return done({});
        if (in.kind != Input::Kind::Text) return cont(prompt());
        const auto [name, value] = option(in.text);
        if (name == "step") {
            const auto n = parseNumber(value);
            if (!n || !(*n > 0)) return cont(prompt(), "The step must be above zero.");
            m_step = *n;
            return cont(prompt());
        }
        if (const auto n = parseNumber(in.text); n && *n > 0) return m_step = *n, cont(prompt());
        const std::string line = nudge(ctx, in.text);
        return cont(prompt(), line.empty() ? "Unknown option: \"" + in.text + "\"" : line);
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Nudge the construction plane. Press Enter when done";
        p.options = {{"Up", ""}, {"Down", ""}, {"Left", ""}, {"Right", ""}, {"Forward", ""}, {"Back", ""}, {"Step", number(m_step)}};
        return p;
    }
    // Empty when the word is not a direction.
    std::string nudge(CommandContext& ctx, const std::string& word) const
    {
        const std::string w = lower(trim(word));
        int axis = -1;
        double sign = 1;
        if (w == "up") axis = 2;
        else if (w == "down") axis = 2, sign = -1;
        else if (w == "right") axis = 0;
        else if (w == "left") axis = 0, sign = -1;
        else if (w == "forward") axis = 1;
        else if (w == "back") axis = 1, sign = -1;
        if (axis < 0) return {};
        ctx.setCPlane(nudgedCPlane(ctx.cplane, axis, sign * m_step));
        const ON_3dPoint o = ctx.cplane.origin;
        return "Construction plane origin " + number(o.x) + ", " + number(o.y) + ", " + number(o.z) + ".";
    }
    double m_step = 1;
};

// ---------------------------------------------------------------- RemapCPlane

// Moves objects from where they sit on the active viewport's construction plane to the same place on another
// viewport's (picked by name), turning them with it.
class RemapCPlaneCommand : public Command {
public:
    const char* name() const override { return "RemapCPlane"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.viewportNames || !ctx.viewportCPlane) return cancelled("RemapCPlane: no viewports here.");
        m_names = ctx.viewportNames();
        m_objects = transformTargets(ctx.doc);
        m_stage = m_objects.empty() ? Stage::Select : Stage::Target;
        if (m_stage == Stage::Target && !trim(args).empty()) return target(ctx, args);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && option(in.text).first == "copy")
            return m_copy = switched(m_copy, option(in.text).second), cont(prompt());
        if (m_stage == Stage::Select) {
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            m_objects = transformTargets(ctx.doc);
            if (m_objects.empty()) return cancelled();
            m_stage = Stage::Target;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind != Input::Kind::Text) return cont(prompt(), "Click the name of the viewport to remap to.");
        return target(ctx, in.text);
    }

private:
    enum class Stage { Select, Target };
    Prompt prompt() const
    {
        Prompt p;
        if (m_stage == Stage::Select) {
            p.text = "Select objects to remap. Press Enter when done";
            p.selectObjects = true;
        } else {
            p.text = "Viewport whose construction plane to remap to";
            for (const auto& n : m_names) p.options.push_back({n, ""});
        }
        p.options.push_back({"Copy", m_copy ? "Yes" : "No"});
        return p;
    }
    Step target(CommandContext& ctx, const std::string& name)
    {
        const auto to = ctx.viewportCPlane(trim(name));
        if (!to) return cont(prompt(), "No viewport called \"" + trim(name) + "\".");
        std::vector<ObjectId> copies;
        const std::string problem = applyTransform(ctx.doc, m_objects, remapXform(ctx.cplane, *to), m_copy, copies);
        if (m_copy && !copies.empty()) ctx.doc.setSelection(copies);
        return done(problem.empty() ? "Remapped to " + trim(name) + "'s construction plane." : problem);
    }
    Stage m_stage = Stage::Select;
    bool m_copy = false;
    std::vector<std::string> m_names;
    std::vector<ObjectId> m_objects;
};

// ---------------------------------------------------------------- AutoAlignCPlane

// Whether the construction plane lines up with a planar object when it is selected, and whether it stays there after.
// "AutoAlignCPlane Enabled" / "Sticky" (the two sides of its button) turn one over at once; alone it shows both.
class AutoAlignCPlaneCommand : public Command {
public:
    const char* name() const override { return "AutoAlignCPlane"; }
    bool recordsUndo() const override { return false; }
    // Card 77G: "AutoAlignCPlane Enabled" (or Enabled=Yes Sticky=No) on a line is done at once, as the button is; it waited
    // for an Enter when the player gave the words one by one.
    bool takesArguments() const override { return true; }
    Step start(CommandContext&, const std::string& args) override
    {
        m_s = autoAlignCPlane();
        if (!trim(args).empty()) {
            std::istringstream words(args);
            for (std::string w; words >> w;) {
                if (lower(w) == "enter") continue;  // "AutoAlignCPlane Enabled Enter", as written before
                if (!apply(w)) return cancelled("Unknown option: \"" + w + "\"");
            }
            return commit();
        }
        return cont(prompt());
    }
    // The options change this run's copy; Enter puts it in place (Esc leaves the switches as they were).
    Step input(CommandContext&, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return commit();
        if (in.kind != Input::Kind::Text) return cont(prompt());
        if (!apply(in.text)) return cont(prompt(), "Unknown option: \"" + in.text + "\"");
        return cont(prompt());
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Align the construction plane to the selected planar object. Press Enter when done";
        p.options = {{"Enabled", m_s.enabled ? "Yes" : "No"}, {"Sticky", m_s.sticky ? "Yes" : "No"}};
        return p;
    }
    Step commit()
    {
        autoAlignCPlane() = m_s;
        if (onAutoAlignCPlaneChanged()) onAutoAlignCPlaneChanged()();
        return done(std::string("AutoAlignCPlane ") + (m_s.enabled ? "on" : "off") + (m_s.sticky ? ", sticky." : "."));
    }
    bool apply(const std::string& text)
    {
        const auto [name, value] = option(text);
        if (name == "enabled") m_s.enabled = switched(m_s.enabled, value);
        else if (name == "sticky") m_s.sticky = switched(m_s.sticky, value);
        else return false;
        return true;
    }
    AutoAlignCPlaneSettings m_s;
};

// ---------------------------------------------------------------- MPlane

// A construction plane that follows an object: attached to the one selected (or picked), it moves and turns with it.
// Disable lets it go; Update attaches it again where the construction plane is now.
class MPlaneCommand : public Command {
public:
    const char* name() const override { return "MPlane"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.mplane) return cancelled("MPlane: no viewport here.");
        const std::string a = lower(trim(args));
        if (a == "disable" || a == "update") return run(ctx, a, 0);
        if (!a.empty()) return cancelled("Unknown option: \"" + args + "\"");
        if (ctx.doc.selected().size() == 1) return run(ctx, "attach", ctx.doc.selected().front());
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            const std::string a = lower(trim(in.text));
            if (a == "disable" || a == "update") return run(ctx, a, 0);
            return cont(prompt(), "Unknown option: \"" + in.text + "\"");
        }
        if (in.kind == Input::Kind::Enter) {
            const auto sel = ctx.doc.selected();
            if (sel.empty()) return cancelled();
            if (sel.size() != 1) return cont(prompt(), "Select one object.");
            return run(ctx, "attach", sel.front());
        }
        return cont(prompt());
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Select the object the construction plane follows. Press Enter when done";
        p.selectObjects = true;
        p.options = {{"Disable", ""}, {"Update", ""}};
        return p;
    }
    static Step run(CommandContext& ctx, const std::string& op, ObjectId id)
    {
        const std::string line = ctx.mplane(op, id);
        return line.empty() ? cancelled(op == "attach" ? "The construction plane could not follow that object." : "No mobile construction plane here.")
                            : done(line);
    }
};

}  // namespace dn

DN_COMMAND("Gumball", dn::GumballCommand())
DN_COMMAND("ScaleByPlane", dn::ScaleByPlaneCommand())
DN_COMMAND("ScalePositions", dn::ScalePositionsCommand())
DN_COMMAND("NudgeCPlane", dn::NudgeCPlaneCommand())
DN_COMMAND("RemapCPlane", dn::RemapCPlaneCommand())
DN_COMMAND("AutoAlignCPlane", dn::AutoAlignCPlaneCommand())
DN_COMMAND("MPlane", dn::MPlaneCommand())
