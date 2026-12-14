// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47C (docs/commands/tracery.md section 14): Tracery makes a tracery design from a motif: the frame (circle,
// pointed arch, rectangle), the motif in it (foils, petals, mouchettes, star, polygon, fill, none), the bars trimmed
// clean where they meet, flat or extruded. Its construction, centre lines and bars go to their own layers; the design is
// a 47A graph that TraceryGraph and dn.tracery edit step by step, and the bars carry history when it records.
#include <cmath>
#include <cstdio>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/PointInput.h"
#include "core/TraceryDesign.h"
#include "core/TraceryPanels.h"
#include "core/Tr.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, x) x
#endif

namespace dn {

namespace {

using namespace tracery;

std::string num(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.4f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}
std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string title(std::string s)
{
    if (!s.empty()) s[0] = char(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed), n = lower(name);
    return !t.empty() && n.rfind(t, 0) == 0 && t.size() >= std::min<size_t>(n.size(), 3);
}
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
// One of `names` by what was typed (its start will do when only one fits).
std::optional<std::string> pickWord(const std::vector<std::string>& names, const std::string& typed)
{
    const std::string t = lower(typed);
    std::optional<std::string> found;
    for (const std::string& n : names) {
        if (n == t) return n;
        if (!t.empty() && n.rfind(t, 0) == 0) {
            if (found) return std::nullopt;
            found = n;
        }
    }
    return found;
}
std::string joined(const std::vector<std::string>& v)
{
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i ? (i + 1 == v.size() ? " or " : ", ") : "") + title(v[i]);
    return s;
}

// The options, kept while the program runs.
MotifSpec& settings()
{
    static MotifSpec s;
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

class TraceryCommand : public Command {
public:
    const char* name() const override { return "Tracery"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        if (args.rfind("Edit=", 0) == 0) {  // a design opened again (a double click on it)
            std::string w;
            words >> w;
            if (!edit(ctx, w.substr(5))) return {Step::State::Cancelled, {}, tr("That is not a design made by Tracery.")};
        }
        m_big = std::max(m_s.size, 1e-3);
        std::string msg;
        for (std::string w; words >> w;)
            if (!option(w)) msg = m_why.empty() ? trArgs("Unknown option \"%1\".", {w}) : m_why;
        return again(ctx, msg.empty() ? m_why : msg);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return {Step::State::Cancelled, {}, {}};
        }
        if (!m_asking.empty() && in.kind == Input::Kind::Text) {
            const std::string o = m_asking;
            m_asking.clear();
            option(o + "=" + in.text);
            return again(ctx, m_why);
        }
        if (in.kind == Input::Kind::Text && m_edit.empty()) {
            if (const auto [name, value] = splitOption(in.text); isOption(name, "Edit"))  // typed: Tracery Edit=Tracery1
                return edit(ctx, value) ? again(ctx, {}) : Step{Step::State::Cancelled, {}, tr("That is not a design made by Tracery.")};
        }
        if (in.kind == Input::Kind::Text && option(in.text)) return again(ctx, m_why);
        if (!m_edit.empty()) {
            if (in.kind == Input::Kind::Enter) return change(ctx);
            return cont(prompt(), in.kind == Input::Kind::Text ? "Unknown input: \"" + in.text + "\"" : std::string());
        }
        if (in.kind == Input::Kind::Enter) return make(ctx, ctx.cplane.origin);
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Curve) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p || !p->IsValid()) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return make(ctx, *p);
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_edit.empty()) return m_ghost.show(pv), pv;
        const ON_Plane at(cursor.IsValid() ? cursor : ctx.cplane.origin, ctx.cplane.xaxis, ctx.cplane.yaxis);
        ON_Xform move;
        move.Rotation(ON_xy_plane, at);
        m_ghost.show(pv, &move);
        return pv;
    }

private:
    std::string m_asking, m_why;
    MotifSpec m_s = settings();  // this run's options: started from the remembered ones, written back when changed
    std::string m_edit;          // the design opened again
    ON_Plane m_plane = ON_xy_plane;
    Covered m_covered;
    Ghost m_ghost;
    double m_big = 100;          // the size it started with: the sliders' ends

    bool edit(CommandContext& ctx, const std::string& name)
    {
        const auto g = loadGraph(ctx.doc, name);
        const auto spec = g ? specOf(*g) : std::nullopt;
        if (!spec || !barsOf(ctx.doc, name)) return false;
        m_edit = name, m_s = *spec, m_plane = g->plane;
        std::vector<std::uint64_t> ids{barsOf(ctx.doc, name)};
        for (const auto& [id, key] : productObjects(ctx.doc, name)) ids.push_back(id);
        ctx.doc.clearSelection();
        m_covered.hide(ctx.doc, ids);
        m_big = std::max(m_s.size, 1e-3);
        return true;
    }

    // The ghost made again when the options changed, then the prompt.
    Step again(CommandContext& ctx, const std::string& msg)
    {
        if (!ctx.optionsWaiting && m_asking.empty())
            if (const std::string key = motifText(m_s); key != m_ghost.key) {
                m_ghost.clear();
                m_ghost.key = key;
                if (auto g = motifGraph(m_s, "Ghost", &m_ghost.why)) {
                    if (!m_edit.empty()) g->plane = m_plane;
                    if (const auto b = makeBars(*g, evaluate(*g), ctx.doc.absoluteTolerance(), m_ghost.why)) m_ghost.add(*b, kGhostColor);
                }
            }
        return cont(prompt(), msg);
    }

    std::shared_ptr<const PanelSpec> panel() const
    {
        using namespace tracery::panel;
        auto titles = [](std::vector<std::string> v) {
            for (auto& w : v) w = title(w);
            return v;
        };
        const double z = m_big;
        std::string hint = !m_why.empty() ? m_why : m_ghost.why;
        if (!hint.empty()) hint += "\n\n";
        hint += m_edit.empty() ? tr("Click in the view where it goes (Done: at the origin). Double-click it later to change it.") : tr("Done or Enter keeps the changes, Esc cancels.");
        return tracery::panel::panel("Tracery", QT_TRANSLATE_NOOP("DNURBS", "Tracery"), "curve.tracery", {
            gallery("Example", QT_TRANSLATE_NOOP("DNURBS", "Start from an example"), QT_TRANSLATE_NOOP("DNURBS", "Sets everything below; change it from there"), titles(motifExampleNames()), motifExamplePictures(),
                    {QT_TRANSLATE_NOOP("DNURBS", "Six circles"), QT_TRANSLATE_NOOP("DNURBS", "Whirling rose"), QT_TRANSLATE_NOOP("DNURBS", "Gothic window"), QT_TRANSLATE_NOOP("DNURBS", "Two mouchettes"), QT_TRANSLATE_NOOP("DNURBS", "Three whirls"), QT_TRANSLATE_NOOP("DNURBS", "Five-point star"), QT_TRANSLATE_NOOP("DNURBS", "Packed circles"), QT_TRANSLATE_NOOP("DNURBS", "Square quatrefoil")}),
            gallery("Frame", QT_TRANSLATE_NOOP("DNURBS", "Outer frame"), QT_TRANSLATE_NOOP("DNURBS", "The outline it fills"), titles(frameNames()), framePictures(), {QT_TRANSLATE_NOOP("DNURBS", "Round window"), QT_TRANSLATE_NOOP("DNURBS", "Pointed arch"), QT_TRANSLATE_NOOP("DNURBS", "Rectangle")}),
            gallery("Motif", QT_TRANSLATE_NOOP("DNURBS", "Pattern inside"), QT_TRANSLATE_NOOP("DNURBS", "What fills the frame"), titles(motifNames()), motifPictures(),
                    {QT_TRANSLATE_NOOP("DNURBS", "Foils"), QT_TRANSLATE_NOOP("DNURBS", "Turning petals"), QT_TRANSLATE_NOOP("DNURBS", "Mouchettes"), QT_TRANSLATE_NOOP("DNURBS", "Star"), QT_TRANSLATE_NOOP("DNURBS", "Polygon"), QT_TRANSLATE_NOOP("DNURBS", "Packed circles"), QT_TRANSLATE_NOOP("DNURBS", "Frame alone")}),
            slider("Count", QT_TRANSLATE_NOOP("DNURBS", "Number round"), QT_TRANSLATE_NOOP("DNURBS", "How many foils, petals or points"), 3, 24, 0),
            toggle("Cusps", QT_TRANSLATE_NOOP("DNURBS", "Cusps"), QT_TRANSLATE_NOOP("DNURBS", "Foils run together with points between them; off: separate round openings")),
            slider("Levels", QT_TRANSLATE_NOOP("DNURBS", "Filling rounds"), QT_TRANSLATE_NOOP("DNURBS", "How many times the gaps are filled with smaller circles"), 0, 4, 0),
            slider("Hub", QT_TRANSLATE_NOOP("DNURBS", "Hub"), QT_TRANSLATE_NOOP("DNURBS", "The round middle, as a part of the radius"), 0, 0.7, 2),
            length("Size", QT_TRANSLATE_NOOP("DNURBS", "Size"), QT_TRANSLATE_NOOP("DNURBS", "The circle's radius, the arch's span, the rectangle's width"), 4 * z, false),
            length("Height", QT_TRANSLATE_NOOP("DNURBS", "Height"), QT_TRANSLATE_NOOP("DNURBS", "The rectangle's height (left end: square)"), 6 * z, true, "Square"),
            choice("Arch", QT_TRANSLATE_NOOP("DNURBS", "Arch"), QT_TRANSLATE_NOOP("DNURBS", "How pointed the arch is"), titles(archNames()), {QT_TRANSLATE_NOOP("DNURBS", "Equilateral"), QT_TRANSLATE_NOOP("DNURBS", "Lancet (taller)"), QT_TRANSLATE_NOOP("DNURBS", "Drop (lower)")}),
            choice("Lights", QT_TRANSLATE_NOOP("DNURBS", "Lights"), QT_TRANSLATE_NOOP("DNURBS", "2: two lancets with a round opening over them; 0: one circle in the head"), {"0", "2"}),
            length("Jambs", QT_TRANSLATE_NOOP("DNURBS", "Jambs"), QT_TRANSLATE_NOOP("DNURBS", "The arch's straight sides below the curve"), 3 * z, true),
            length("BarWidth", QT_TRANSLATE_NOOP("DNURBS", "Bar width"), QT_TRANSLATE_NOOP("DNURBS", "How wide the bars are"), z / 4, false),
            slider("Layers", QT_TRANSLATE_NOOP("DNURBS", "Moulding layers"), QT_TRANSLATE_NOOP("DNURBS", "Bars stepped like a stone moulding"), 1, 6, 0),
            length("Depth", QT_TRANSLATE_NOOP("DNURBS", "Depth"), QT_TRANSLATE_NOOP("DNURBS", "0: flat. Above 0: a solid this deep"), z, true),
        }, std::move(hint));
    }

    Step change(CommandContext& ctx)
    {
        m_covered.show(ctx.doc);
        std::string why;
        if (!changeDesign(ctx.doc, m_edit, m_s, "Tracery", why)) return {Step::State::Cancelled, {}, trArgs("Not taken: %1.", {why})};
        return {Step::State::Done, {}, trArgs("%1 changed.", {m_edit})};
    }

    Prompt prompt() const
    {
        const MotifSpec& s = m_s;
        Prompt p;
        if (!m_asking.empty()) {
            if (m_asking == "Frame") p.text = trArgs("Frame: %1", {joined(frameNames())});
            else if (m_asking == "Motif") p.text = trArgs("Motif: %1", {joined(motifNames())});
            else if (m_asking == "Arch") p.text = trArgs("Arch: %1", {joined(archNames())});
            else if (m_asking == "Example") p.text = trArgs("Example: %1", {joined(motifExampleNames())});
            else p.text = m_asking;
            return p;
        }
        p.text = m_edit.empty() ? tr("Centre of the tracery (Enter: at the origin)") : trArgs("Change %1, then press Enter", {m_edit});
        p.options = {{"Frame", title(s.frame)},
                     {"Motif", title(s.motif)},
                     {"Count", std::to_string(s.count)},
                     {"Size", num(s.size)},
                     {"BarWidth", num(s.bar)},
                     {"Layers", std::to_string(s.layers)},
                     {"Cusps", s.cusps ? "Yes" : "No"},
                     {"Depth", num(s.depth)}};
        if (s.frame == "arch") {
            p.options.push_back({"Arch", title(s.arch)});
            p.options.push_back({"Lights", std::to_string(s.lights)});
            p.options.push_back({"Jambs", num(s.jambs)});
        }
        if (s.frame == "rectangle") p.options.push_back({"Height", s.height > 0 ? num(s.height) : std::string("Square")});
        if (s.motif == "fill") p.options.push_back({"Levels", std::to_string(s.levels)});
        if (s.motif == "mouchettes") p.options.push_back({"Hub", num(s.hub)});
        p.options.push_back({"Example", ""});
        p.panel = panel();
        return p;
    }

    // An option typed (Name or Name=Value). True when it was one (m_why says what was wrong with its value).
    bool option(const std::string& text)
    {
        m_why.clear();
        const auto [name, value] = splitOption(text);
        MotifSpec next = m_s;
        auto words = [&](const char* opt, const std::vector<std::string>& names, std::string& field) {
            if (value.empty()) return m_asking = opt, true;
            auto w = pickWord(names, value);
            if (!w) return m_why = std::string(opt) + ": " + joined(names) + ".", true;
            field = *w;
            return true;
        };
        auto number = [&](const char* opt, double& field, double lo, bool zeroOk) {
            if (value.empty()) return m_asking = opt, true;
            auto v = parseNumber(value);
            if (!v || *v < lo || (!zeroOk && *v == 0)) return m_why = std::string(opt) + " must be a number" + (zeroOk ? " not below 0." : " above 0."), true;
            field = *v;
            return true;
        };
        auto count = [&](const char* opt, int& field, int lo, int hi) {
            if (value.empty()) return m_asking = opt, true;
            auto v = parseNumber(value);
            if (!v || *v < lo || *v > hi) return m_why = std::string(opt) + " must be " + std::to_string(lo) + " to " + std::to_string(hi) + ".", true;
            field = int(std::lround(*v));
            return true;
        };
        bool taken = false;
        if (isOption(name, "Frame")) taken = words("Frame", frameNames(), next.frame);
        else if (isOption(name, "Motif")) taken = words("Motif", motifNames(), next.motif);
        else if (isOption(name, "Arch")) taken = words("Arch", archNames(), next.arch);
        else if (isOption(name, "Count")) taken = count("Count", next.count, 2, 24);
        else if (isOption(name, "Size")) taken = number("Size", next.size, 0, false);
        else if (isOption(name, "BarWidth")) taken = number("BarWidth", next.bar, 0, false);
        else if (isOption(name, "Layers")) taken = count("Layers", next.layers, 1, 6);
        else if (isOption(name, "Depth")) taken = number("Depth", next.depth, 0, true);
        else if (isOption(name, "Lights")) taken = count("Lights", next.lights, 0, 2);
        else if (isOption(name, "Jambs")) taken = number("Jambs", next.jambs, 0, true);
        else if (isOption(name, "Levels")) taken = count("Levels", next.levels, 0, 4);
        else if (isOption(name, "Hub")) taken = number("Hub", next.hub, 0, true);
        else if (isOption(name, "Height")) {
            if (!value.empty() && isOption(value, "Square")) next.height = 0, taken = true;
            else taken = number("Height", next.height, 0, true);
        } else if (isOption(name, "Cusps")) {
            const std::string v = lower(value);
            if (v.empty()) next.cusps = !next.cusps;
            else if (v == "yes" || v == "y" || v == "on" || v == "1") next.cusps = true;
            else if (v == "no" || v == "n" || v == "off" || v == "0") next.cusps = false;
            else m_why = "Cusps: Yes or No.";
            taken = true;
        } else if (isOption(name, "Example")) {
            if (value.empty()) return m_asking = "Example", true;
            auto w = pickWord(motifExampleNames(), value);
            auto ex = w ? motifExample(*w) : std::nullopt;
            if (!ex) {
                m_why = "Examples: " + joined(motifExampleNames()) + ".";
                return true;
            }
            next = *ex;
            m_why = title(*w) + ": " + motifExampleNote(*w) + ".";
            taken = true;
        }
        if (!taken) return false;
        if (!m_why.empty() && !isOption(name, "Example")) return true;  // a value not taken
        // a count the motif cannot take is put right (mouchettes take 2, the rest 3 and more)
        if (next.motif != "mouchettes" && next.count < 3) next.count = 3;
        const auto problems = checkSpec(next);
        if (!problems.empty()) {
            m_why = trArgs("Not taken: %1.", {problems.front()});
            return true;
        }
        m_s = next;
        if (m_edit.empty()) settings() = next;
        return true;
    }

    Step make(CommandContext& ctx, const ON_3dPoint& at)
    {
        const MotifSpec& s = m_s;
        const std::string gname = nextDesignName(ctx.doc);
        std::string why;
        auto g = motifGraph(s, gname, &why);
        if (!g) return cont(prompt(), "The motif could not be written: " + why + ".");
        g->plane = ON_Plane(at, ctx.cplane.xaxis, ctx.cplane.yaxis);
        const DesignResult r = addDesign(ctx.doc, *g, "Tracery", historyRecording());
        if (!r.ok) return {Step::State::Done, {}, r.summary};
        ctx.doc.setSelection({r.bars});
        const Object* o = ctx.doc.find(r.bars);
        const bool recorded = o && historyOf(*o);
        std::string msg = title(s.motif) + " in a " + (s.frame == "arch" ? std::string("pointed arch") : s.frame) + " (n = " + std::to_string(s.count) +
                          ", bars " + num(s.bar) + "): " + r.summary;
        msg += " " + trArgs("Edit it step by step with TraceryGraph (use %1).", {gname});
        if (recorded) msg += " " + tr("History recorded.");
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Tracery", dn::TraceryCommand())
