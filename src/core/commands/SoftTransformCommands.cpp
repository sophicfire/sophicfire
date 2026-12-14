// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SoftTransform, ToggleSoftTransform, DragStrength and Slide (docs/commands/soft_transform.md).
//
// SoftTransform: with control points picked (or picked in the command), options Mode (Move / Rotate / Scale), Radius,
// Falloff and Distance; Enter runs that transform with the soft transform acting (the points round the picked ones
// follow), whether the status bar's Soft is on or not. The options it ends with are kept in the soft transform's state,
// so the Soft switch uses them too.
// ToggleSoftTransform: Soft on or off ("On" / "Off" as the argument set it).
// DragStrength: the share of a drag that is applied, in percent.
// Slide: picked control points, a point to slide from and one to slide to: the points move and stay on the control net.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <sstream>
#include <string>

#include "core/Command.h"
#include "core/ControlPoints.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SoftTransform.h"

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
    s.precision(4);
    s << v;
    return s.str();
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string describe(const Document& doc, const SoftTransformState& s)
{
    const double r = softRadius(doc, s);
    std::string radius = s.radius > 0 ? lengthText(doc, s.radius) : (r > 0 ? "auto, " + lengthText(doc, r) : "auto");
    return "radius " + radius + ", " + softFalloffName(s.falloff) + ", " + (s.surface ? "Surface" : "Spatial");
}

// ---------------------------------------------------------------- SoftTransform

class SoftTransformCommand : public Command {
public:
    const char* name() const override { return "SoftTransform"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_state = softTransform();
        m_state.on = true;
        m_mode = rememberedMode();
        // "Rotate", "Mode=Scale Radius=5 Falloff=Linear Distance=Surface" from a button or macro.
        std::istringstream words(args);
        for (std::string w; words >> w;) option(ctx, w);
        m_stage = ctx.doc.hasSelectedPoints() ? Stage::Options : Stage::Select;
        return cont(prompt(ctx));
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (m_inner) return forward(ctx, in);
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        switch (m_stage) {
        case Stage::Select:
            if (in.kind != Input::Kind::Enter) return cont(prompt(ctx), "Pick control points, then press Enter.");
            if (!ctx.doc.hasSelectedPoints())
                return {Step::State::Cancelled, {}, "No control points picked: turn them on (PointsOn) and pick some to transform softly."};
            m_stage = Stage::Options;
            return cont(prompt(ctx));
        case Stage::Radius: {
            if (in.kind == Input::Kind::Enter) {
                m_stage = Stage::Options;
                return cont(prompt(ctx));
            }
            if (in.kind == Input::Kind::Text && startsOption(in.text, "Auto")) {
                m_state.radius = 0;
                m_stage = Stage::Options;
                return cont(prompt(ctx));
            }
            const auto r = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
            if (!r || !(*r > 0)) return cont(prompt(ctx), "The radius is a distance above 0 (or Auto).");
            m_state.radius = *r;
            m_stage = Stage::Options;
            return cont(prompt(ctx));
        }
        case Stage::Options:
            if (in.kind == Input::Kind::Enter) return begin(ctx);
            if (in.kind == Input::Kind::Text) {
                if (!option(ctx, in.text)) return cont(prompt(ctx), "Unknown input: \"" + in.text + "\"");
                return cont(prompt(ctx));
            }
            return cont(prompt(ctx), "Press Enter to start, or choose an option.");
        }
        return cont(prompt(ctx));
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        if (m_inner) {
            SoftOverride soft(m_state);
            return m_inner->preview(ctx, cursor);
        }
        return {};
    }
    std::vector<PreviewPolyline> snapTargets() const override { return m_inner ? m_inner->snapTargets() : std::vector<PreviewPolyline>{}; }

    // The settings it acts with (tests).
    const SoftTransformState& state() const { return m_state; }

private:
    enum class Stage { Select, Options, Radius };
    // Gumball: the Soft switch turned on with these settings and the picked points left for the gumball (the user,
    // 2026-11-15: SoftTransform should work with the gumball); the others run that command softly.
    enum class Mode { Gumball, Move, Rotate, Scale };
    static const char* modeName(Mode m)
    {
        return m == Mode::Rotate ? "Rotate" : m == Mode::Scale ? "Scale" : m == Mode::Move ? "Move" : "Gumball";
    }
    static Mode& rememberedMode()
    {
        static Mode m = Mode::Gumball;
        return m;
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        if (m_stage == Stage::Select) {
            p.text = "Pick control points to transform softly. Press Enter when done";
            p.selectObjects = true;
            p.pickPoints = true;
            return p;
        }
        if (m_stage == Stage::Radius) {
            const double r = softRadius(ctx.doc, m_state);
            p.text = "Soft radius <" + (r > 0 ? number(r) : std::string("Auto")) + ">";
            p.options = {{"Auto", {}}};
            return p;
        }
        p.text = "Soft " + std::string(modeName(m_mode)) + ": press Enter to start";
        const double r = softRadius(ctx.doc, m_state);
        p.options = {{"Mode", modeName(m_mode)},
                     {"Radius", m_state.radius > 0 ? number(m_state.radius) : (r > 0 ? "Auto(" + number(r) + ")" : "Auto")},
                     {"Falloff", softFalloffName(m_state.falloff)},
                     {"Distance", m_state.surface ? "Surface" : "Spatial"}};
        p.noSnap = true;
        return p;
    }

    // One option, typed or clicked: the name alone goes round its values; "Name=Value" sets it.
    bool option(CommandContext&, const std::string& text)
    {
        std::string name = text, value;
        if (auto eq = text.find('='); eq != std::string::npos) name = text.substr(0, eq), value = lower(text.substr(eq + 1));
        if (name.empty()) return false;
        for (Mode m : {Mode::Gumball, Mode::Move, Mode::Rotate, Mode::Scale})
            if (lower(name) == lower(modeName(m))) {
                m_mode = m;
                return true;
            }
        if (startsOption(name, "Mode")) {
            if (value.empty()) m_mode = Mode((int(m_mode) + 1) % 4);
            else if (startsOption(value, "Gumball")) m_mode = Mode::Gumball;
            else if (startsOption(value, "Move")) m_mode = Mode::Move;
            else if (startsOption(value, "Rotate")) m_mode = Mode::Rotate;
            else if (startsOption(value, "Scale")) m_mode = Mode::Scale;
            else return false;
            return true;
        }
        if (startsOption(name, "Radius")) {
            if (value.empty()) {
                m_stage = Stage::Radius;
                return true;
            }
            if (startsOption(value, "auto")) {
                m_state.radius = 0;
                return true;
            }
            const auto r = parseNumber(value);
            if (!r || !(*r > 0)) return false;
            m_state.radius = *r;
            return true;
        }
        if (startsOption(name, "Falloff")) {
            if (value.empty()) m_state.falloff = SoftFalloff((int(m_state.falloff) + 1) % 3);
            else if (startsOption(value, "smooth")) m_state.falloff = SoftFalloff::Smooth;
            else if (startsOption(value, "linear")) m_state.falloff = SoftFalloff::Linear;
            else if (startsOption(value, "sharp")) m_state.falloff = SoftFalloff::Sharp;
            else return false;
            return true;
        }
        if (startsOption(name, "Distance")) {
            if (value.empty()) m_state.surface = !m_state.surface;
            else if (startsOption(value, "spatial")) m_state.surface = false;
            else if (startsOption(value, "surface")) m_state.surface = true;
            else return false;
            return true;
        }
        return false;
    }

    Step begin(CommandContext& ctx)
    {
        rememberedMode() = m_mode;
        if (m_mode == Mode::Gumball) {
            // The switch on with these settings: the gumball on the picked points now drags them softly (and Move,
            // Rotate, Scale too) until Soft is turned off on the status bar.
            SoftTransformState on = m_state;
            on.on = true;
            setSoftTransform(on);
            return {Step::State::Done, {},
                    "Soft is on (" + describe(ctx.doc, on) +
                        "): drag the gumball on the picked points; the points round them follow. Turn Soft off on the "
                        "status bar when done."};
        }
        // Kept for the Soft switch (its on / off stays as it was).
        SoftTransformState kept = m_state;
        kept.on = softTransform().on;
        setSoftTransform(kept);
        m_inner = createCommand(modeName(m_mode));
        if (!m_inner) return {Step::State::Cancelled, {}, "Cannot run " + std::string(modeName(m_mode)) + "."};
        SoftOverride soft(m_state);
        return relay(ctx, m_inner->start(ctx, {}));
    }

    Step forward(CommandContext& ctx, const Input& in)
    {
        SoftOverride soft(m_state);
        return relay(ctx, m_inner->input(ctx, in));
    }

    Step relay(CommandContext& ctx, Step s)
    {
        if (s.state == Step::State::Done)
            s.message = "Soft " + lower(modeName(m_mode)) + " (" + describe(ctx.doc, m_state) + ")" +
                        (s.message.empty() ? std::string(".") : ": " + s.message);
        return s;
    }

    Stage m_stage = Stage::Select;
    Mode m_mode = Mode::Gumball;
    SoftTransformState m_state;
    std::unique_ptr<Command> m_inner;
};

// ---------------------------------------------------------------- ToggleSoftTransform

class ToggleSoftTransformCommand : public Command {
public:
    const char* name() const override { return "ToggleSoftTransform"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        SoftTransformState s = softTransform();
        const std::string a = lower(args);
        if (a.find("off") != std::string::npos) s.on = false;
        else if (a.find("on") != std::string::npos) s.on = true;
        else s.on = !s.on;
        setSoftTransform(s);
        return {Step::State::Done, {}, s.on ? "Soft transform on (" + describe(ctx.doc, s) + ")." : "Soft transform off."};
    }
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

// ---------------------------------------------------------------- DragStrength

class DragStrengthCommand : public Command {
public:
    const char* name() const override { return "DragStrength"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) return set(ctx, args);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return {Step::State::Done, {}, "Drag strength " + percent() + "."};
        if (in.kind != Input::Kind::Text) return cont(prompt(), "Type the share of a drag to apply, in percent (1 to 100).");
        return set(ctx, in.text);
    }

private:
    static std::string percent()
    {
        std::ostringstream s;
        s << std::round(dragStrength() * 1000) / 10 << "%";
        return s.str();
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Drag strength <" + percent() + ">";
        p.options = {{"10%", {}}, {"25%", {}}, {"50%", {}}, {"100%", {}}};
        p.noSnap = true;
        return p;
    }
    Step set(CommandContext&, std::string text)
    {
        text.erase(std::remove(text.begin(), text.end(), '%'), text.end());
        const auto v = parseNumber(text);
        if (!v || *v < 1 || *v > 100) return cont(prompt(), "The drag strength is a percentage from 1 to 100.");
        setDragStrength(*v / 100.0);
        return {Step::State::Done, {}, "Drag strength " + percent() + (*v < 100 ? ": drags go only this share of the way." : ".")};
    }
};

// ---------------------------------------------------------------- Slide

class SlideCommand : public Command {
public:
    const char* name() const override { return "Slide"; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        m_stage = ctx.doc.hasSelectedPoints() ? Stage::From : Stage::Select;
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        std::optional<ON_3dPoint> point;
        if (in.kind == Input::Kind::Point) point = in.point;
        switch (m_stage) {
        case Stage::Select:
            if (in.kind != Input::Kind::Enter) return cont(prompt(), "Pick control points, then press Enter.");
            if (!ctx.doc.hasSelectedPoints())
                return {Step::State::Cancelled, {}, "No control points picked: turn them on (PointsOn) and pick the ones to slide."};
            m_stage = Stage::From;
            return cont(prompt());
        case Stage::From:
            if (!point && in.kind == Input::Kind::Text) point = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            if (!point) return cont(prompt(), "Click the point to slide from, or type it.");
            m_from = *point;
            ctx.lastPoint = m_from;
            m_stage = Stage::To;
            return cont(prompt());
        case Stage::To: {
            if (!point && in.kind == Input::Kind::Text) point = parsePoint(in.text, ctx.cplane, m_from);
            if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
            if (!point) return cont(prompt(), "Click where to slide to, or type it.");
            return finish(ctx, *point - m_from);
        }
        }
        return cont(prompt());
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage != Stage::To || !cursor.IsValid()) return pv;
        pv.markers = {m_from};
        pv.guides.push_back({m_from, cursor});
        for (const auto& [id, idx] : ctx.doc.selectedPoints())
            if (auto g = slidPoints(*ctx.doc.find(id)->geometry, idx, cursor - m_from, ctx.doc.absoluteTolerance())) {
                for (auto& piece : wireframe(*g)) pv.shapes.push_back(std::move(piece));
                for (auto& line : controlPolygons(*g)) pv.guides.push_back(std::move(line));
                const auto pts = controlPoints(*g);
                for (int i : idx) pv.markers.push_back(pts[size_t(i)]);
                pv.quiet.push_back(id);
            }
        pv.highlight = true;
        pv.readout = lengthText(ctx.doc, (cursor - m_from).Length());
        return pv;
    }

private:
    enum class Stage { Select, From, To };
    Prompt prompt() const
    {
        Prompt p;
        switch (m_stage) {
        case Stage::Select:
            p.text = "Pick control points to slide. Press Enter when done";
            p.selectObjects = true;
            p.pickPoints = true;
            break;
        case Stage::From: p.text = "Point to slide from"; break;
        case Stage::To:
            p.text = "Point to slide to";
            p.dragThrough = m_from;
            break;
        }
        return p;
    }

    Step finish(CommandContext& ctx, const ON_3dVector& move)
    {
        if (move.Length() <= ctx.doc.absoluteTolerance()) return {Step::State::Done, {}, "The points did not move. Nothing was changed."};
        size_t objects = 0, points = 0, failed = 0;
        std::vector<std::pair<ObjectId, std::unique_ptr<ON_Geometry>>> made;
        for (const auto& [id, idx] : ctx.doc.selectedPoints()) {
            auto g = slidPoints(*ctx.doc.find(id)->geometry, idx, move, ctx.doc.absoluteTolerance());
            if (!g) {
                ++failed;
                continue;
            }
            points += idx.size();
            made.emplace_back(id, std::move(g));
        }
        for (const auto& [id, g] : made) {
            ctx.doc.replace(id, *g);
            ++objects;
        }
        std::string msg;
        if (objects) msg = "Slid " + count(points, "control point", "control points") + " of " + count(objects, "object", "objects") + " along the control net.";
        if (failed) msg += std::string(msg.empty() ? "" : " ") + count(failed, "object", "objects") + " not changed: " + pointsNotMovedWhy();
        return {Step::State::Done, {}, msg};
    }

    Stage m_stage = Stage::Select;
    ON_3dPoint m_from = ON_3dPoint::UnsetPoint;
};

}  // namespace

}  // namespace dn

DN_COMMAND("SoftTransform", dn::SoftTransformCommand())
DN_COMMAND("ToggleSoftTransform", dn::ToggleSoftTransformCommand())
DN_COMMAND("DragStrength", dn::DragStrengthCommand())
DN_COMMAND("Slide", dn::SlideCommand())
