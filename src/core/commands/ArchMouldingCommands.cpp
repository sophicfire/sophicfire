// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48A (docs/commands/arches_mouldings.md): Arch, Volute and Moulding, the rule-geometry library on the construction
// step graph (core/Tracery.h). Each makes a graph (kept in the document, editable with TraceryGraph and draggable by its
// handles) and its curves as exact arcs; Moulding can also sweep its closed section along a curve into a solid. Every
// option is typed as Name=Value; the last input is a point (Enter: the construction plane's origin) or, for a sweep, a
// curve. One undo step each.
//   Arch Type=ogee Span=100 Rise=70 0,0        Arch Type=All Span=100 (the comparison sheet: all nine side by side)
//   Volute Turns=3 Ratio=0.65 Radius=80 Eye=10 0,0
//   Moulding Profile=cornice Module=10 0,0     Moulding Profile=cornice Module=10 Path=Pick (then the curve)
#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/PointInput.h"
#include "core/SolidOrientation.h"
#include "core/Tr.h"
#include "core/TraceryArches.h"
#include "core/TraceryDoc.h"
#include "core/TraceryMouldings.h"
#include "core/TraceryPanels.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, x) x
#endif

namespace dn {

namespace {

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string fmtNum(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

std::vector<std::string> tokens(const std::string& s)
{
    std::istringstream in(s);
    std::vector<std::string> w;
    for (std::string t; in >> t;) w.push_back(t);
    return w;
}

// A free graph name from a base ("Ogee" -> "Ogee1", "Ogee2" ...).
std::string freeName(const Document& doc, std::string base)
{
    std::string b;
    bool up = true;
    for (char c : base) {
        if (std::isalnum(static_cast<unsigned char>(c))) {
            b += up ? char(std::toupper(static_cast<unsigned char>(c))) : c;
            up = false;
        } else
            up = true;
    }
    if (b.empty() || !std::isalpha(static_cast<unsigned char>(b[0]))) b = "G" + b;
    const auto names = tracery::graphNames(doc);
    for (int i = 1;; ++i) {
        const std::string n = b + std::to_string(i);
        if (std::find(names.begin(), names.end(), n) == names.end()) return n;
    }
}

ON_Plane planeAt(const ON_Plane& cplane, const ON_3dPoint& p) { return ON_Plane(p, cplane.xaxis, cplane.yaxis); }

// What the options and a point have in common: Name=Value read by `set`, a typed point, Enter for the origin.
class RuleCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::string said;
        std::optional<ON_3dPoint> pt;
        for (const std::string& w : tokens(args)) {
            if (w.find('=') != std::string::npos) {
                if (!option(ctx, w, said)) return {Step::State::Continue, prompt(ctx), said};
                continue;
            }
            if (auto p = parsePoint(w, ctx.cplane, ctx.lastPoint)) pt = p;
            else if (!word(ctx, w, said)) return {Step::State::Continue, prompt(ctx), said + unknown(w)};
        }
        if (m_done) return {Step::State::Done, {}, said};
        if (pt) {
            if (ctx.optionsWaiting) {  // the options typed with the name come first, then Enter makes it here
                m_point = pt;
                Prompt p = prompt(ctx);
                p.enterAfterOptions = true;
                return {Step::State::Continue, p, said};
            }
            return finish(ctx, *pt, said);
        }
        return {Step::State::Continue, prompt(ctx), said};
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Point) return finish(ctx, in.point, {});
        if (in.kind == Input::Kind::Curve) return curve(ctx, in);
        if (in.kind == Input::Kind::Enter) return enter(ctx);
        if (in.kind == Input::Kind::Text) {
            std::string said;
            const std::string t = in.text;
            if (t.find('=') != std::string::npos) {
                const bool took = option(ctx, t, said);
                if (m_done) return {Step::State::Done, {}, said};
                if (took && !ctx.optionsWaiting)
                    if (auto st = ready(ctx)) return *st;
                return {Step::State::Continue, prompt(ctx), said};
            }
            if (auto p = parsePoint(t, ctx.cplane, ctx.lastPoint)) return finish(ctx, *p, {});
            if (word(ctx, t, said)) {
                if (m_done) return {Step::State::Done, {}, said};
                return {Step::State::Continue, prompt(ctx), said};
            }
            return {Step::State::Continue, prompt(ctx), unknown(t)};
        }
        return {Step::State::Continue, prompt(ctx), {}};
    }

    // The ghost stands at the cursor; worked out again only when the options changed.
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        std::string key;
        for (const OptionState& o : prompt(ctx).options) key += o.name + "=" + o.value + " ";
        if (key != m_ghost.key) {
            m_ghost.clear();
            m_ghost.key = key;
            ghost(m_ghost);
        }
        if (!placed()) return pv;
        ON_Xform move;
        move.Rotation(ON_xy_plane, planeAt(ctx.cplane, cursor.IsValid() ? cursor : m_point ? *m_point : ctx.cplane.origin));
        m_ghost.show(pv, &move);
        return pv;
    }

protected:
    mutable tracery::Ghost m_ghost;
    // What would be made, at the world origin.
    virtual void ghost(tracery::Ghost& g) const = 0;
    virtual bool placed() const { return true; }  // it goes where a point is given
    static void ghostOf(tracery::Ghost& out, const std::optional<tracery::Graph>& g, double x = 0)
    {
        if (!g) return;
        const ON_Xform move = ON_Xform::TranslationTransformation(x, 0, 0);
        for (const tracery::ProductResult& r : tracery::evaluate(*g).products)
            for (const tracery::ProductCurve& c : r.curves) {
                ON_NurbsCurve n = tracery::toNurbs(*g, c);
                n.Transform(move);
                out.add(n);
            }
    }
    std::optional<ON_3dPoint> m_point;
    bool m_done = false;

    virtual Prompt prompt(const CommandContext& ctx) const = 0;
    // Name=Value; false (with said) when the value is refused.
    virtual bool option(CommandContext& ctx, const std::string& text, std::string& said) = 0;
    // A bare word (an option without a value); false when it is not one.
    virtual bool word(CommandContext&, const std::string&, std::string&) { return false; }
    virtual Step make(CommandContext& ctx, const ON_3dPoint& at, std::string said) = 0;
    virtual Step curve(CommandContext& ctx, const Input&) { return {Step::State::Continue, prompt(ctx), {}}; }
    virtual Step enter(CommandContext& ctx) { return finish(ctx, m_point ? *m_point : ctx.cplane.origin, {}); }
    virtual std::string unknown(const std::string& t) const = 0;
    // After an option, when no more are waiting: a step to take at once (Moulding with a path given), or nothing.
    virtual std::optional<Step> ready(CommandContext&) { return std::nullopt; }
    Step finish(CommandContext& ctx, const ON_3dPoint& at, std::string said) { return make(ctx, at, std::move(said)); }

    static bool number(const std::string& v, double& out)
    {
        if (auto n = parseNumber(v)) {
            out = *n;
            return true;
        }
        return false;
    }
    static std::pair<std::string, std::string> split(const std::string& text)
    {
        const size_t eq = text.find('=');
        return {lowerOf(text.substr(0, eq)), eq == std::string::npos ? std::string() : text.substr(eq + 1)};
    }
};

// ---------------------------------------------------------------- Arch

tracery::ArchSpec& rememberedArch()
{
    static tracery::ArchSpec s;
    return s;
}

class ArchCommand : public RuleCommand {
public:
    ArchCommand() : m_spec(rememberedArch()) { m_spec.depth = 0; }  // the ring is asked for each time
    const char* name() const override { return "Arch"; }

private:
    tracery::ArchSpec m_spec;
    bool m_all = false;

    Prompt prompt(const CommandContext&) const override
    {
        Prompt p;
        p.text = tr("Left springing point (Enter: the construction plane's origin)");
        p.options = {{"Type", m_all ? "All" : m_spec.type},
                     {"Span", fmtNum(m_spec.span)},
                     {"Rise", m_spec.rise > 0 ? fmtNum(m_spec.rise) : "Auto"},
                     {"Ratio", m_spec.ratio > 0 ? fmtNum(m_spec.ratio) : "Auto"},
                     {"Lower", m_spec.lower > 0 ? fmtNum(m_spec.lower) : "Auto"},
                     {"Depth", fmtNum(m_spec.depth)},
                     {"Types", ""}};
        {
            using namespace tracery::panel;
            const double z = m_big;
            std::string why;
            if (!m_all) tracery::archRise(m_spec, &why);
            p.panel = panel("Arch", QT_TRANSLATE_NOOP("DNURBS", "Arch"), "curve.arch", {
                gallery("Type", QT_TRANSLATE_NOOP("DNURBS", "Type"), QT_TRANSLATE_NOOP("DNURBS", "The construction the arch is drawn by"), tracery::archTypes(), archPictures(),
                    {QT_TRANSLATE_NOOP("DNURBS", "Semicircular"), QT_TRANSLATE_NOOP("DNURBS", "Equilateral"), QT_TRANSLATE_NOOP("DNURBS", "Lancet (taller)"), QT_TRANSLATE_NOOP("DNURBS", "Drop (lower)"), QT_TRANSLATE_NOOP("DNURBS", "Segmental"), QT_TRANSLATE_NOOP("DNURBS", "Three-centred"), QT_TRANSLATE_NOOP("DNURBS", "Five-centred"), QT_TRANSLATE_NOOP("DNURBS", "Ogee"), QT_TRANSLATE_NOOP("DNURBS", "Tudor")}),
                length("Span", QT_TRANSLATE_NOOP("DNURBS", "Span"), QT_TRANSLATE_NOOP("DNURBS", "The width between the springing points"), 4 * z, false),
                length("Rise", QT_TRANSLATE_NOOP("DNURBS", "Rise"), QT_TRANSLATE_NOOP("DNURBS", "The height from the springing line to the top (left end: the type's usual)"), 2 * z, true, "Auto"),
                slider("Ratio", QT_TRANSLATE_NOOP("DNURBS", "Radius ratio"), QT_TRANSLATE_NOOP("DNURBS", "Lancet, drop and tudor: the arcs' radius against the span (left end: usual)"), 0, 3, 2, "Auto"),
                slider("Lower", QT_TRANSLATE_NOOP("DNURBS", "Lower arcs"), QT_TRANSLATE_NOOP("DNURBS", "Ogee and tudor: the springing arcs' radius against the span (left end: usual)"), 0, 1, 2, "Auto"),
                length("Depth", QT_TRANSLATE_NOOP("DNURBS", "Ring depth"), QT_TRANSLATE_NOOP("DNURBS", "Above 0: the stone ring's outer edge as well"), z / 2, true),
            }, (why.empty() ? std::string() : why + "\n\n") + tr("Click in the view where the left end goes (Done: at the origin)."));
        }
        return p;
    }
    double m_big = std::max(m_spec.span, 1e-3);
    void ghost(tracery::Ghost& g) const override
    {
        double x = 0;
        for (const std::string& t : m_all ? tracery::archTypes() : std::vector<std::string>{m_spec.type}) {
            tracery::ArchSpec s = m_spec;
            s.type = t;
            s.at = {0, 0};
            if (m_all) s.rise = s.ratio = s.lower = 0;
            ghostOf(g, tracery::archGraph(s, "Ghost"), x);
            x += s.span * 1.45 + 2 * s.depth;
        }
    }
    std::string unknown(const std::string& t) const override
    {
        return "Arch: unknown input \"" + t + "\" (Type=, Span=, Rise=, Ratio=, Lower=, Depth=, Types, or a point).";
    }
    bool word(CommandContext&, const std::string& w, std::string& said) override
    {
        if (lowerOf(w) != "types") return false;
        said = tr("Arch types: semicircular, equilateral, lancet (Ratio > 1), drop (Ratio 1/2 to 1), segmental (Rise < Span/2), "
                  "three-centred, five-centred, ogee (Lower=), tudor (Lower=, Ratio=); Type=All draws them all side by side.");
        return true;
    }
    bool option(CommandContext&, const std::string& text, std::string& said) override
    {
        auto [k, v] = split(text);
        auto positive = [&](double& slot, bool autoOk) {
            if (autoOk && (lowerOf(v) == "auto" || v == "0")) {
                slot = 0;
                return true;
            }
            double x;
            if (!number(v, x) || !(x > 0)) {
                said = "Arch: " + k + " is a number above 0" + (autoOk ? " (or Auto)" : "") + ".";
                return false;
            }
            slot = x;
            return true;
        };
        if (k == "type") {
            if (lowerOf(v) == "all") {
                m_all = true;
                return true;
            }
            const std::string t = tracery::canonicalArchType(v);
            if (t.empty()) {
                said = "Arch: no type '" + v + "' (semicircular, equilateral, lancet, drop, segmental, three-centred, five-centred, ogee, tudor, All).";
                return false;
            }
            m_all = false;
            if (t != m_spec.type) m_spec.rise = m_spec.ratio = m_spec.lower = 0;  // another type: its own usual values
            m_spec.type = t;
            return true;
        }
        if (k == "span") return positive(m_spec.span, false);
        if (k == "rise") return positive(m_spec.rise, true);
        if (k == "ratio") return positive(m_spec.ratio, true);
        if (k == "lower") return positive(m_spec.lower, true);
        if (k == "depth") {
            double x;
            if (!number(v, x) || x < 0) {
                said = "Arch: Depth is 0 (no ring) or more.";
                return false;
            }
            m_spec.depth = x;
            return true;
        }
        said = unknown(text);
        return false;
    }

    Step make(CommandContext& ctx, const ON_3dPoint& at, std::string said) override
    {
        rememberedArch() = m_spec;
        std::vector<std::string> types = m_all ? tracery::archTypes() : std::vector<std::string>{m_spec.type};
        std::string msg;
        int made = 0;
        double x = 0;
        for (const std::string& t : types) {
            tracery::ArchSpec s = m_spec;
            s.type = t;
            s.at = {0, 0};
            if (m_all) s.rise = s.ratio = s.lower = 0;  // each at its usual shape
            std::string why;
            auto rise = tracery::archRise(s, &why);
            auto g = rise ? tracery::archGraph(s, freeName(ctx.doc, t), &why) : std::nullopt;
            if (!g) {
                msg += (msg.empty() ? "" : "\n") + std::string("Arch ") + t + ": " + why + ".";
                continue;
            }
            g->plane = planeAt(ctx.cplane, at + ctx.cplane.xaxis * x);
            const tracery::ApplyResult r = tracery::applyGraph(ctx.doc, *g, "Arch");
            const tracery::ArchJoints j = tracery::archJoints(t);
            const long tangent = std::count(j.tangent.begin(), j.tangent.end(), true);
            msg += (msg.empty() ? "" : "\n") + std::string("Arch ") + r.graph.name + ": " + t + ", span " + fmtNum(s.span) + ", rise " + fmtNum(*rise) + ", " +
                   std::to_string(j.arcs.size()) + (j.arcs.size() == 1 ? " arc" : " arcs") +
                   (tangent ? " (tangent at " + std::to_string(tangent) + (tangent == 1 ? " joint)" : " joints)") : std::string()) +
                   (s.depth > 0 ? ", ring " + fmtNum(s.depth) + " deep" : std::string()) + "; " + std::to_string(r.objects.size()) + " curves" +
                   (r.eval.ok() ? std::string() : ". " + r.summary);
            ++made;
            x += s.span * 1.45 + 2 * s.depth;
        }
        if (!made) return {Step::State::Continue, prompt(ctx), said + msg};
        msg += "\n" + tr("Edit it step by step with TraceryGraph (use NAME), or select a curve and drag its handles (B: the span; the rise grip).");
        return {Step::State::Done, {}, said + msg};
    }
};

// ---------------------------------------------------------------- Volute

tracery::VoluteSpec& rememberedVolute()
{
    static tracery::VoluteSpec s = [] {
        tracery::VoluteSpec v;
        v.radius = 80;
        v.eye = 10;
        return v;
    }();
    return s;
}

class VoluteCommand : public RuleCommand {
public:
    VoluteCommand() : m_spec(rememberedVolute()) {}
    const char* name() const override { return "Volute"; }

private:
    tracery::VoluteSpec m_spec;

    Prompt prompt(const CommandContext&) const override
    {
        Prompt p;
        p.text = tr("Centre of the eye (Enter: the construction plane's origin)");
        p.options = {{"Turns", std::to_string(m_spec.turns)},
                     {"Ratio", fmtNum(m_spec.ratio)},
                     {"Radius", fmtNum(m_spec.radius)},
                     {"Eye", fmtNum(m_spec.eye)},
                     {"Hand", m_spec.left ? "Left" : "Right"}};
        {
            using namespace tracery::panel;
            const double z = m_big;
            p.panel = panel("Volute", QT_TRANSLATE_NOOP("DNURBS", "Volute"), "curve.volute", {
                slider("Turns", QT_TRANSLATE_NOOP("DNURBS", "Turns"), QT_TRANSLATE_NOOP("DNURBS", "Whole turns round the eye"), 1, 6, 0),
                slider("Ratio", QT_TRANSLATE_NOOP("DNURBS", "Tightening"), QT_TRANSLATE_NOOP("DNURBS", "How wide each turn is against the turn before"), 0.2, 0.95, 2),
                length("Radius", QT_TRANSLATE_NOOP("DNURBS", "Radius"), QT_TRANSLATE_NOOP("DNURBS", "From the centre to the top of the scroll"), 4 * z, false),
                length("Eye", QT_TRANSLATE_NOOP("DNURBS", "Eye"), QT_TRANSLATE_NOOP("DNURBS", "The radius of the round eye"), z / 2, false),
                choice("Hand", QT_TRANSLATE_NOOP("DNURBS", "Winds to the"), QT_TRANSLATE_NOOP("DNURBS", "Which way the scroll turns"), {"Right", "Left"}),
            }, tr("Click in the view where the eye goes (Done: at the origin)."));
        }
        return p;
    }
    double m_big = std::max(m_spec.radius, 1e-3);
    void ghost(tracery::Ghost& g) const override
    {
        tracery::VoluteSpec s = m_spec;
        s.at = {0, 0};
        ghostOf(g, tracery::voluteGraph(s, "Ghost"));
    }
    std::string unknown(const std::string& t) const override
    {
        return "Volute: unknown input \"" + t + "\" (Turns=, Ratio=, Radius=, Eye=, Hand=Right|Left, or a point).";
    }
    bool option(CommandContext&, const std::string& text, std::string& said) override
    {
        auto [k, v] = split(text);
        double x = 0;
        if (k == "hand") {
            const std::string h = lowerOf(v);
            if (h != "left" && h != "right") {
                said = "Volute: Hand is Right (clockwise) or Left.";
                return false;
            }
            m_spec.left = h == "left";
            return true;
        }
        if (k != "turns" && k != "ratio" && k != "radius" && k != "eye") {
            said = unknown(text);
            return false;
        }
        if (!number(v, x) || !(x > 0)) {
            said = "Volute: " + k + " is a number above 0.";
            return false;
        }
        if (k == "turns") {
            if (x != std::floor(x) || x < 1 || x > 6) {
                said = "Volute: Turns is a whole number, 1 to 6.";
                return false;
            }
            m_spec.turns = int(x);
        } else if (k == "ratio") {
            if (x < 0.2 || x > 0.95) {
                said = "Volute: Ratio (each turn's steps over the turn before) between 0.2 and 0.95.";
                return false;
            }
            m_spec.ratio = x;
        } else if (k == "radius")
            m_spec.radius = x;
        else
            m_spec.eye = x;
        return true;
    }
    Step make(CommandContext& ctx, const ON_3dPoint& at, std::string said) override
    {
        rememberedVolute() = m_spec;
        tracery::VoluteSpec s = m_spec;
        s.at = {0, 0};
        std::string why;
        auto g = tracery::voluteGraph(s, freeName(ctx.doc, "Volute"), &why);
        if (!g) return {Step::State::Continue, prompt(ctx), said + "Volute: " + why + "."};
        g->plane = planeAt(ctx.cplane, at);
        const tracery::ApplyResult r = tracery::applyGraph(ctx.doc, *g, "Volute");
        return {Step::State::Done, {},
                said + trArgs("Volute %1: %2 turns, %3 quarter arcs chained tangent into the eye (radius %4); %5 curves.",
                              {r.graph.name, std::to_string(s.turns), std::to_string(4 * s.turns), fmtNum(s.eye), std::to_string(r.objects.size())}) +
                    (r.eval.ok() ? std::string() : " " + r.summary) + " " + trArgs("Edit with TraceryGraph (use %1).", {r.graph.name})};
    }
};

// ---------------------------------------------------------------- Moulding

struct MouldingState {
    tracery::MouldingSpec spec;
    bool left = false;
};
MouldingState& rememberedMoulding()
{
    static MouldingState s;
    return s;
}

class MouldingCommand : public RuleCommand {
public:
    MouldingCommand() : m_state(rememberedMoulding()) {}
    const char* name() const override { return "Moulding"; }

private:
    MouldingState m_state;
    int m_path = 0;           // 0 none, 1 pick, 2 by id
    ObjectId m_pathId = 0;

    Prompt prompt(const CommandContext&) const override
    {
        Prompt p;
        if (m_path == 1) {
            p.text = tr("Curve to sweep the section along");
            p.pickCurve = true;
        } else
            p.text = m_path == 2 ? tr("Press Enter to sweep along the curve") : tr("Section origin: the wall at the bottom (Enter: the construction plane's origin)");
        p.options = {{"Profile", m_state.spec.stack.empty() ? m_state.spec.profile : "Custom"},
                     {"Stack", m_state.spec.stack},
                     {"Module", fmtNum(m_state.spec.module)},
                     {"Path", m_path == 0 ? "None" : m_path == 1 ? "Pick" : std::to_string(m_pathId)},
                     {"Side", m_state.left ? "Left" : "Right"},
                     {"Profiles", ""}};
        {
            using namespace tracery::panel;
            p.panel = panel("Moulding", QT_TRANSLATE_NOOP("DNURBS", "Moulding"), "curve.moulding", {
                gallery("Profile", QT_TRANSLATE_NOOP("DNURBS", "Profile"), QT_TRANSLATE_NOOP("DNURBS", "Cornice and base are stacks of members; the others are one member alone"), tracery::mouldingProfiles(), mouldingPictures(),
                    {QT_TRANSLATE_NOOP("DNURBS", "Cornice"), QT_TRANSLATE_NOOP("DNURBS", "Column base"), QT_TRANSLATE_NOOP("DNURBS", "Fillet (square)"), QT_TRANSLATE_NOOP("DNURBS", "Flat band"), QT_TRANSLATE_NOOP("DNURBS", "Bevel"), QT_TRANSLATE_NOOP("DNURBS", "Ovolo (quarter round)"), QT_TRANSLATE_NOOP("DNURBS", "Cavetto (hollow)"), QT_TRANSLATE_NOOP("DNURBS", "Cyma recta"), QT_TRANSLATE_NOOP("DNURBS", "Cyma reversa"), QT_TRANSLATE_NOOP("DNURBS", "Torus (half round)"), QT_TRANSLATE_NOOP("DNURBS", "Scotia (deep hollow)")}),
                length("Module", QT_TRANSLATE_NOOP("DNURBS", "Module"), QT_TRANSLATE_NOOP("DNURBS", "The unit every member is sized by"), 4 * m_big, false),
                choice("Path", QT_TRANSLATE_NOOP("DNURBS", "Run along a curve"), QT_TRANSLATE_NOOP("DNURBS", "None: the section alone. Pick: click a curve and the section runs along it into a solid"), {"None", "Pick"}, {QT_TRANSLATE_NOOP("DNURBS", "No: the section alone"), QT_TRANSLATE_NOOP("DNURBS", "Yes: pick the curve")}),
                choice("Side", QT_TRANSLATE_NOOP("DNURBS", "Side"), QT_TRANSLATE_NOOP("DNURBS", "Which side of the curve it stands out to"), {"Right", "Left"}),
            }, m_path == 1 ? tr("Click the curve to run the section along.") : tr("Click in the view where the section goes (Done: at the origin)."));
        }
        return p;
    }
    double m_big = std::max(m_state.spec.module, 1e-3);
    bool placed() const override { return m_path == 0; }
    void ghost(tracery::Ghost& g) const override
    {
        tracery::MouldingSpec s = m_state.spec;
        s.at = {0, 0};
        ghostOf(g, tracery::mouldingGraph(s, "Ghost"));
    }
    std::string unknown(const std::string& t) const override
    {
        return "Moulding: unknown input \"" + t + "\" (Profile=, Stack=, Module=, Path=None|Pick|ID, Side=Left|Right, Profiles, or a point).";
    }
    bool word(CommandContext&, const std::string& w, std::string& said) override
    {
        if (lowerOf(w) != "profiles") return false;
        said = trArgs("Moulding profiles: cornice (%1), base (%2), or one member: fillet, band, bevel, ovolo, cavetto, cyma_recta, cyma_reversa, torus, "
                      "scotia. Stack=KIND[:HEIGHT[:STEP]],... stacks your own (modules; STEP: a level step out, or in when negative).",
                      {tracery::profileStack("cornice"), tracery::profileStack("base")});
        return true;
    }
    bool option(CommandContext& ctx, const std::string& text, std::string& said) override
    {
        auto [k, v] = split(text);
        if (k == "profile") {
            if (lowerOf(v) == "custom") return true;
            if (tracery::profileStack(v).empty()) {
                said = "Moulding: no profile '" + v + "' (cornice, base, fillet, band, bevel, ovolo, cavetto, cyma_recta, cyma_reversa, torus, scotia).";
                return false;
            }
            m_state.spec.profile = tracery::canonicalMoulding(v);
            m_state.spec.stack.clear();
            return true;
        }
        if (k == "stack") {
            std::vector<tracery::MouldingMember> mm;
            std::string why;
            if (!tracery::readStack(v, mm, &why)) {
                said = "Moulding: " + why + ".";
                return false;
            }
            m_state.spec.stack = tracery::stackText(mm);
            return true;
        }
        if (k == "module") {
            double x;
            if (!number(v, x) || !(x > 0)) {
                said = "Moulding: Module is a length above 0.";
                return false;
            }
            m_state.spec.module = x;
            return true;
        }
        if (k == "side") {
            const std::string s = lowerOf(v);
            if (s != "left" && s != "right") {
                said = "Moulding: Side is Left or Right (of the path's direction, seen from above).";
                return false;
            }
            m_state.left = s == "left";
            return true;
        }
        if (k == "path") {
            const std::string s = lowerOf(v);
            if (s == "none" || s == "no") {
                m_path = 0;
                return true;
            }
            if (s == "pick" || s == "yes") {
                m_path = 1;
                return true;
            }
            double id;
            if (number(v, id) && id > 0 && id == std::floor(id)) {
                const Object* o = ctx.doc.find(ObjectId(id));
                if (!o || !ON_Curve::Cast(o->geometry.get())) {
                    said = "Moulding: object " + v + " is not a curve.";
                    return false;
                }
                m_path = 2;
                m_pathId = ObjectId(id);
                return true;
            }
            said = "Moulding: Path is None, Pick, or a curve's id.";
            return false;
        }
        said = unknown(text);
        return false;
    }

    std::optional<Step> ready(CommandContext& ctx) override
    {
        if (m_path == 2) return sweep(ctx, m_pathId);  // the path given by its id: swept at once
        return std::nullopt;
    }
    Step enter(CommandContext& ctx) override
    {
        if (m_path == 2) return sweep(ctx, m_pathId);
        if (m_path == 1) return {Step::State::Continue, prompt(ctx), "Moulding: pick the curve to sweep along (or Path=None)."};
        return RuleCommand::enter(ctx);
    }
    Step curve(CommandContext& ctx, const Input& in) override
    {
        if (!in.object) return {Step::State::Continue, prompt(ctx), {}};
        return sweep(ctx, ObjectId(in.object));
    }

    std::optional<tracery::Graph> graph(CommandContext& ctx, std::string& why)
    {
        tracery::MouldingSpec s = m_state.spec;
        s.at = {0, 0};
        const std::string base = s.stack.empty() ? s.profile : std::string("moulding");
        return tracery::mouldingGraph(s, freeName(ctx.doc, base == "cornice" || base == "base" ? base : "moulding"), &why);
    }

    std::string sizeText(const tracery::Graph& g, const tracery::Evaluation& e) const
    {
        auto sz = tracery::sectionSize(g, e);
        return sz ? trArgs("%1 high, %2 deep", {fmtNum(sz->height), fmtNum(sz->projection)}) : tr("not closed");
    }

    Step make(CommandContext& ctx, const ON_3dPoint& at, std::string said) override
    {
        if (m_path == 1) return {Step::State::Continue, prompt(ctx), said + "Moulding: pick the curve to sweep along (or Path=None)."};
        rememberedMoulding() = m_state;
        std::string why;
        auto g = graph(ctx, why);
        if (!g) return {Step::State::Continue, prompt(ctx), said + "Moulding: " + why + "."};
        g->plane = planeAt(ctx.cplane, at);
        const tracery::ApplyResult r = tracery::applyGraph(ctx.doc, *g, "Moulding");
        return {Step::State::Done, {},
                said + trArgs("Moulding %1: a closed section, %2 (module %3).", {r.graph.name, sizeText(r.graph, r.eval), fmtNum(m_state.spec.module)}) +
                    (r.eval.ok() ? std::string() : " " + r.summary) + " " + trArgs("Sweep it with Moulding Path=, or edit with TraceryGraph (use %1).", {r.graph.name})};
    }

    Step sweep(CommandContext& ctx, ObjectId pathId)
    {
        rememberedMoulding() = m_state;
        const Object* o = ctx.doc.find(pathId);
        const ON_Curve* path = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!path) return {Step::State::Continue, prompt(ctx), "Moulding: that is not a curve."};
        std::unique_ptr<ON_Curve> pathCopy(path->DuplicateCurve());
        std::string why;
        auto g = graph(ctx, why);
        if (!g) return {Step::State::Continue, prompt(ctx), "Moulding: " + why + "."};
        ON_Plane pl;
        if (!tracery::sectionPlaneAt(*pathCopy, m_state.left, ctx.cplane.zaxis, pl))
            return {Step::State::Continue, prompt(ctx), "Moulding: the path has no level direction at its start (it runs straight up?)."};
        g->plane = pl;
        const tracery::ApplyResult r = tracery::applyGraph(ctx.doc, *g, "Moulding");
        const tracery::ProductResult* sec = r.eval.product("section");
        if (!sec || sec->status != tracery::Status::Ok || sec->curves.empty())
            return {Step::State::Done, {}, "Moulding " + r.graph.name + ": the section did not close (" + r.summary + "); nothing swept."};
        const ON_NurbsCurve section = tracery::toNurbs(r.graph, sec->curves[0]);
        auto solid = tracery::sweepSection(section, *pathCopy, ctx.cplane.zaxis, ctx.doc.absoluteTolerance(), &why);
        if (!solid) return {Step::State::Done, {}, "Moulding " + r.graph.name + ": the section is made, but the sweep: " + why + "."};
        const ObjectId id = ctx.doc.add(*solid);
        const double vol = std::fabs(signedSolidVolume(*solid));
        return {Step::State::Done, {},
                trArgs("Moulding %1: section %2, swept along the curve into a closed solid (id %3, %4 faces, volume %5).",
                       {r.graph.name, sizeText(r.graph, r.eval), std::to_string(id), std::to_string(solid->m_F.Count()), fmtNum(vol)})};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Arch", dn::ArchCommand())
DN_COMMAND("Volute", dn::VoluteCommand())
DN_COMMAND("Moulding", dn::MouldingCommand())
