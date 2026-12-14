// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47E (docs/commands/tracery.md section 16): growing tracery into solids and checking it for making.
//   TracerySolid  a design's or pattern's bars grown into a solid: Method=Steps|Sweep|SDF.
//   TraceryCheck  manufacturing checks: Use=Jewellery|Panel, and the cut lines exported (Export=path.svg / .dxf).
// TracerySolid is one undo step; the solid stays live: change its source (the cell's graph, the pattern) and it is made
// again at the end of that step.
#include <cmath>
#include <cstdio>
#include <sstream>

#include "core/Command.h"
#include "core/nodes/Json.h"
#include "core/Document.h"
#include "core/PointInput.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryPattern.h"
#include "core/TraceryPanels.h"
#include "core/TracerySolid.h"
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
bool isOption(const std::string& typed, const char* name) { return !typed.empty() && lower(typed) == lower(name); }
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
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
std::optional<bool> yesNo(const std::string& v)
{
    const std::string l = lower(v);
    if (l == "yes" || l == "y" || l == "on" || l == "1" || l == "true") return true;
    if (l == "no" || l == "n" || l == "off" || l == "0" || l == "false") return false;
    return std::nullopt;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}
std::string methodTitle(const std::string& m) { return m == "sdf" ? "SDF" : title(m); }
std::string outputTitle(const std::string& m) { return m == "sdf" ? "SDF" : m == "nurbs" ? "NURBS" : title(m); }

// What a selected object is part of: a solid, a pattern or a design ("" for none), and which.
std::pair<std::string, std::string> traceryOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return {};
    if (std::string n = userString(*o, kSolidKey); !n.empty()) return {"solid", n};
    if (std::string v = userString(*o, kPatternKey); !v.empty()) return {"pattern", v.substr(0, v.find('|'))};
    if (std::string g = userString(*o, kBarsKey); !g.empty()) return {"design", g};
    if (std::string g = productOf(doc, id).first; !g.empty() && barsOf(doc, g)) return {"design", g};
    return {};
}

std::string lastSource(const Document& doc)
{
    const auto p = patternNames(doc);
    if (!p.empty()) return p.back();
    const auto d = designNames(doc);
    return d.empty() ? std::string() : d.back();
}

// ---------------------------------------------------------------- TracerySolid

SolidSpec& solidSettings()
{
    static SolidSpec s;
    return s;
}

class TracerySolidCommand : public Command {
public:
    const char* name() const override { return "TracerySolid"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        for (ObjectId id : ctx.doc.selected()) {
            const auto [kind, n] = traceryOf(ctx.doc, id);
            if (kind == "solid") {
                m_solid = n;
                if (auto ld = loadSolid(ctx.doc, n)) {
                    m_source = ld->first;
                    m_set = ld->second;  // the solid's own spec, for this run
                }
            } else if (!kind.empty() && m_source.empty())
                m_source = n;
        }
        if (m_source.empty()) m_source = lastSource(ctx.doc);
        std::istringstream words(args);
        std::string msg;
        for (std::string w; words >> w;)
            if (!option(ctx, w)) msg = trArgs("Unknown option \"%1\".", {w});
        Step st = again(ctx, msg.empty() ? m_why : msg);
        st.prompt.enterAfterOptions = true;
        return st;
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text && option(ctx, in.text)) return again(ctx, m_why);
        if (in.kind == Input::Kind::Enter) return make(ctx, m_at);
        if (!m_example.empty()) {
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Point) p = in.point;
            else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (p && p->IsValid()) return make(ctx, *p);
        }
        if (in.kind == Input::Kind::Text) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt(), tr("Press Enter to grow the solid."));
    }

    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_example.empty()) m_ghost.show(pv);
        return pv;
    }

private:
    Covered m_covered;
    Ghost m_ghost;
    double m_bar = 6;  // the source's bar width

    // The solid as it would be: an SDF on a coarse grid; the sweep along centre lines (slow) only when made.
    Step again(CommandContext& ctx, const std::string& msg)
    {
        if (!ctx.optionsWaiting && m_example.empty() && !m_source.empty()) {
            SolidSpec s = m_set;
            if (s.method == "sdf") s.output = "mesh", s.resolution = std::min(s.resolution > 0 ? s.resolution : 120, 120);
            std::string key = m_source + " " + json::write(solidJson(s));
            if (key != m_ghost.key) {
                m_ghost.clear();
                m_ghost.key = std::move(key);
                const SolidSource src = solidSource(ctx.doc, m_source);
                if (src.ok()) m_bar = std::max(src.barWidth(), 1e-6);
                if (!src.ok()) m_ghost.why = src.why;
                else if (const auto problems = checkSolid(s); !problems.empty()) m_ghost.why = problems.front();
                else if (s.method == "sweep" && s.path == "centre") m_ghost.why = tr("No preview for a sweep along the centre lines: it is made when you finish.");
                else {
                    const SolidResult r = growSolid(src, s, ctx.doc.absoluteTolerance());
                    if (r.brep) m_ghost.add(*r.brep, kGhostColor);
                    else if (r.mesh) m_ghost.add(*r.mesh, kGhostColor);
                    else m_ghost.why = r.why;
                }
            }
            m_covered.show(ctx.doc);
            if (!m_ghost.empty()) {  // the bars it stands on would hide it
                std::vector<std::uint64_t> under{barsOf(ctx.doc, m_source)};
                for (const auto& [id, key] : patternObjects(ctx.doc, m_source)) under.push_back(id);
                if (!m_solid.empty()) under.push_back(solidObject(ctx.doc, m_solid));
                m_covered.hide(ctx.doc, under);
            }
        }
        return cont(prompt(), msg);
    }
    std::shared_ptr<const PanelSpec> panel() const
    {
        using namespace tracery::panel;
        const double w = m_bar;
        std::vector<std::string> examples, sections = sectionNames(), paths, profiles;
        for (const auto& e : solidExampleNames()) examples.push_back(title(e));
        examples.insert(examples.begin(), std::string());
        for (const auto& x : sweepPathNames()) paths.push_back(title(x));
        for (const auto& x : sdfProfileNames()) profiles.push_back(title(x));
        if (std::find(sections.begin(), sections.end(), m_set.section) == sections.end()) sections.push_back(m_set.section);
        std::string hint = !m_why.empty() ? m_why : m_source.empty() ? tr("No tracery to make solid yet: make one with Tracery first, or choose an example.") : m_ghost.why;
        if (!hint.empty()) hint += "\n\n";
        hint += !m_example.empty() ? tr("Click in the view where the example goes (Done: at the origin).") : tr("Done or Enter makes the solid, Esc cancels. Double-click it later to change it.");
        return tracery::panel::panel("TracerySolid", QT_TRANSLATE_NOOP("DNURBS", "Tracery Solid"), "curve.tracery_solid", {
            choice("Example", QT_TRANSLATE_NOOP("DNURBS", "Example"), QT_TRANSLATE_NOOP("DNURBS", "A whole piece made for you: ring, pendant ..."), examples,
                   {"", QT_TRANSLATE_NOOP("DNURBS", "Ring"), QT_TRANSLATE_NOOP("DNURBS", "Pendant"), QT_TRANSLATE_NOOP("DNURBS", "Square relief panel")}),
            choice("Method", QT_TRANSLATE_NOOP("DNURBS", "Shape of the bars"), QT_TRANSLATE_NOOP("DNURBS", "Steps: stepped like stone. Sweep: a section run along the bars. SDF: rounded and melted together"), {"Steps", "Sweep", "SDF"},
                   {QT_TRANSLATE_NOOP("DNURBS", "Stepped"), QT_TRANSLATE_NOOP("DNURBS", "Section along the bars"), QT_TRANSLATE_NOOP("DNURBS", "Rounded, melted together")}),
            length("Height", QT_TRANSLATE_NOOP("DNURBS", "Height"), QT_TRANSLATE_NOOP("DNURBS", "How far it stands up (left end: as high as the bars are wide)"), 6 * w, true, "Bar"),
            slider("Steps", QT_TRANSLATE_NOOP("DNURBS", "Steps"), QT_TRANSLATE_NOOP("DNURBS", "How many steps up to the top (left end: the tracery's moulding layers)"), 0, 8, 0, "Layers"),
            length("StepWidth", QT_TRANSLATE_NOOP("DNURBS", "Step width"), QT_TRANSLATE_NOOP("DNURBS", "How far each step is set in"), w / 2, true, "Auto"),
            choice("Section", QT_TRANSLATE_NOOP("DNURBS", "Section"), QT_TRANSLATE_NOOP("DNURBS", "The bar's cross-section"), sections),
            choice("Path", QT_TRANSLATE_NOOP("DNURBS", "Along"), QT_TRANSLATE_NOOP("DNURBS", "Outline: round every opening, clean corners. Centre: along the bars' centre lines, slower"), paths, {QT_TRANSLATE_NOOP("DNURBS", "Along every opening"), QT_TRANSLATE_NOOP("DNURBS", "Along the centre lines")}),
            length("SectionWidth", QT_TRANSLATE_NOOP("DNURBS", "Section width"), QT_TRANSLATE_NOOP("DNURBS", "How far in from the edge the section reaches"), w / 2, true, "Auto"),
            choice("Profile", QT_TRANSLATE_NOOP("DNURBS", "Profile"), QT_TRANSLATE_NOOP("DNURBS", "Dome: flat back. Round: a whole round wire. Ridge: a sharp crest"), profiles, {QT_TRANSLATE_NOOP("DNURBS", "Half round, flat back"), QT_TRANSLATE_NOOP("DNURBS", "Round wire"), QT_TRANSLATE_NOOP("DNURBS", "Sharp ridge")}),
            length("Blend", QT_TRANSLATE_NOOP("DNURBS", "Blend"), QT_TRANSLATE_NOOP("DNURBS", "How softly bars melt into each other where they meet"), w, true, "Auto"),
            slider("Resolution", QT_TRANSLATE_NOOP("DNURBS", "Resolution"), QT_TRANSLATE_NOOP("DNURBS", "Grid cells across: finer and slower (the preview is coarser)"), 0, 640, 0, "Auto"),
            choice("Output", QT_TRANSLATE_NOOP("DNURBS", "Output"), QT_TRANSLATE_NOOP("DNURBS", "What is made"), {"SDF", "Mesh", "NURBS"}),
            toggle("StepOuter", QT_TRANSLATE_NOOP("DNURBS", "Outer edge shaped too"), QT_TRANSLATE_NOOP("DNURBS", "Off: the outer edge goes straight up")),
            toggle("Inward", QT_TRANSLATE_NOOP("DNURBS", "Grow inwards"), QT_TRANSLATE_NOOP("DNURBS", "On a surface: to its other side")),
        }, std::move(hint));
    }

    SolidSpec m_set = solidSettings();  // this run's own options (two runs at once don't share them)
    std::string m_source, m_solid, m_why, m_example;
    std::optional<ON_3dPoint> m_at;  // At=: where an example goes (typed on one line with the options)

    Prompt prompt() const
    {
        const SolidSpec& s = m_set;
        Prompt p;
        if (!m_example.empty()) {
            p.text = trArgs("Where the example %1 goes (Enter: at the origin)", {title(m_example)});
            p.options = {{"Example", title(m_example)}, {"At", m_at ? "typed" : "Origin"}};
            p.panel = panel();
            return p;
        }
        p.text = m_source.empty() ? tr("No tracery design or pattern: make one with Tracery or TraceryField first (Escape)")
                                  : trArgs("Press Enter to grow %1 into a solid", {m_source});
        p.options = {{"Source", m_source}, {"Method", methodTitle(s.method)}, {"Height", s.height > 0 ? num(s.height) : std::string("Bar")}};
        if (s.method == "steps") {
            p.options.push_back({"Steps", s.steps > 0 ? std::to_string(s.steps) : std::string("Layers")});
            p.options.push_back({"StepWidth", s.stepWidth > 0 ? num(s.stepWidth) : std::string("Auto")});
            p.options.push_back({"StepOuter", s.stepOuter ? "Yes" : "No"});
            p.options.push_back({"Inward", s.inward ? "Yes" : "No"});
        }
        if (s.method == "sweep") {
            p.options.push_back({"Section", s.section});
            p.options.push_back({"Path", title(s.path)});
            if (s.path == "outline") {
                p.options.push_back({"SectionWidth", s.sectionWidth > 0 ? num(s.sectionWidth) : std::string("Auto")});
                p.options.push_back({"StepOuter", s.stepOuter ? "Yes" : "No"});
            }
        }
        if (s.method == "sdf") {
            p.options.push_back({"Profile", title(s.profile)});
            p.options.push_back({"Blend", s.blend > 0 ? num(s.blend) : std::string("Auto")});
            p.options.push_back({"Resolution", s.resolution > 0 ? std::to_string(s.resolution) : std::string("Auto")});
            p.options.push_back({"Output", outputTitle(s.output)});
        }
        p.options.push_back({"Solid", m_solid.empty() ? std::string("New") : m_solid});
        p.options.push_back({"Example", ""});
        p.panel = panel();
        return p;
    }

    bool option(CommandContext& ctx, const std::string& text)
    {
        m_why.clear();
        const auto [name, value] = splitOption(text);
        SolidSpec next = m_set;
        auto number = [&](const char* opt, double& field, const char* autoWord) {
            if (autoWord && lower(value) == lower(autoWord)) return void(field = 0);
            if (lower(value) == "auto") return void(field = 0);
            auto v = parseNumber(value);
            if (!v || *v < 0) m_why = std::string(opt) + " must be a number not below 0.";
            else field = *v;
        };
        auto flag = [&](const char* opt, bool& field) {
            if (value.empty()) return void(field = !field);
            auto b = yesNo(value);
            if (!b) m_why = std::string(opt) + ": Yes or No.";
            else field = *b;
        };
        if (isOption(name, "Example")) {
            auto w = pickWord(solidExampleNames(), value);
            if (!w) m_why = "Example: " + joined(solidExampleNames()) + ".";
            else {
                m_example = *w;
                m_why = title(*w) + ": " + solidExampleNote(*w) + ".";
            }
            return true;
        }
        if (isOption(name, "At")) {
            auto p = parsePoint(value, ctx.cplane, ctx.lastPoint);
            if (!p) m_why = "At: a point x,y,z.";
            else m_at = *p;
            return true;
        }
        if (isOption(name, "Source")) {
            const SolidSource src = solidSource(ctx.doc, value);
            if (barsOf(ctx.doc, value) == 0 && patternBars(ctx.doc, value) == 0) m_why = "No tracery design or pattern " + value + ".";
            else m_source = value;
            (void)src;
            return true;
        }
        if (isOption(name, "Solid")) {
            if (lower(value) == "new") m_solid.clear();
            else if (!solidObject(ctx.doc, value)) m_why = "No tracery solid " + value + ".";
            else {
                m_solid = value;
                if (auto ld = loadSolid(ctx.doc, value)) {
                    m_source = ld->first;
                    m_set = ld->second;
                }
            }
            return true;
        }
        if (isOption(name, "Method")) {
            auto w = pickWord(solidMethodNames(), value);
            if (!w) m_why = "Method: Steps, Sweep or SDF.";
            else next.method = *w;
        } else if (isOption(name, "Height") || isOption(name, "Thickness"))
            number("Height", next.height, "bar");
        else if (isOption(name, "Steps")) {
            auto v = parseNumber(value);
            if (lower(value) == "layers" || (v && *v == 0)) next.steps = 0;
            else if (!v || *v < 1 || *v > 8) m_why = "Steps: 1 to 8 (Layers: the source's).";
            else next.steps = int(std::lround(*v));
        } else if (isOption(name, "StepWidth"))
            number("StepWidth", next.stepWidth, nullptr);
        else if (isOption(name, "StepOuter"))
            flag("StepOuter", next.stepOuter);
        else if (isOption(name, "Inward"))
            flag("Inward", next.inward);
        else if (isOption(name, "Section")) {
            std::string why;
            const std::string v = lower(value);
            SolidSpec probe = next;
            probe.method = "sweep";
            probe.section = v;
            if (const auto p = checkSolid(probe); !p.empty()) m_why = "Section: " + joined(sectionNames()) + ", or Moulding:<profile> (" + p.front() + ").";
            else next.section = v;
        } else if (isOption(name, "Path")) {
            const std::string v = lower(value) == "center" || lower(value) == "centreline" || lower(value) == "centerline" ? "centre" : value;
            auto w = pickWord(sweepPathNames(), v);
            if (!w) m_why = "Path: Outline or Centre.";
            else next.path = *w;
        } else if (isOption(name, "SectionWidth"))
            number("SectionWidth", next.sectionWidth, nullptr);
        else if (isOption(name, "Profile")) {
            auto w = pickWord(sdfProfileNames(), value);
            if (!w) m_why = "Profile: " + joined(sdfProfileNames()) + ".";
            else next.profile = *w;
        } else if (isOption(name, "Blend"))
            number("Blend", next.blend, nullptr);
        else if (isOption(name, "Resolution")) {
            auto v = parseNumber(value);
            if (lower(value) == "auto" || (v && *v == 0)) next.resolution = 0;
            else if (!v || *v < 32 || *v > 640) m_why = "Resolution: 32 to 640 cells across (Auto).";
            else next.resolution = int(std::lround(*v));
        } else if (isOption(name, "Output")) {
            auto w = pickWord(sdfOutputNames(), value);
            if (!w) m_why = "Output: SDF, Mesh or NURBS.";
            else next.output = *w;
        } else
            return false;
        if (m_why.empty()) m_set = next, solidSettings() = next;
        return true;
    }

    Step make(CommandContext& ctx, std::optional<ON_3dPoint> at)
    {
        if (!m_example.empty()) {
            std::string why;
            SolidApplied a;
            const std::string name = makeSolidExample(ctx.doc, m_example, at ? *at : ctx.cplane.origin, "TracerySolid", why, &a);
            if (name.empty()) return {Step::State::Done, {}, why};
            ctx.doc.setSelection({a.id});
            return {Step::State::Done, {}, a.summary + " " + trArgs("Check it with TraceryCheck (Target=%1).", {name})};
        }
        if (m_source.empty()) return cont(prompt(), tr("No tracery design or pattern: make one with Tracery or TraceryField, or name one with Source=."));
        m_covered.show(ctx.doc);
        const std::string name = m_solid.empty() ? nextSolidName(ctx.doc) : m_solid;
        const SolidApplied a = applySolid(ctx.doc, name, m_source, m_set, "TracerySolid");
        if (!a.ok) return {Step::State::Done, {}, a.summary};
        ctx.doc.setSelection({a.id});
        return {Step::State::Done, {}, a.summary + " " + trArgs("Check it with TraceryCheck (Target=%1).", {name})};
    }
};

// ---------------------------------------------------------------- TraceryCheck

CheckSpec& checkSettings()
{
    static CheckSpec s;
    return s;
}

class TraceryCheckCommand : public Command {
public:
    const char* name() const override { return "TraceryCheck"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        for (ObjectId id : ctx.doc.selected()) {
            const auto [kind, n] = traceryOf(ctx.doc, id);
            if (!kind.empty()) {
                m_target = n;
                break;
            }
        }
        if (m_target.empty()) {
            const auto s = solidNames(ctx.doc);
            m_target = s.empty() ? lastSource(ctx.doc) : s.back();
        }
        std::istringstream words(args);
        std::string msg;
        for (std::string w; words >> w;)
            if (!option(ctx, w)) msg = trArgs("Unknown option \"%1\".", {w});
        if (!m_target.empty() && !ctx.optionsWaiting) return run(ctx);
        Prompt p = prompt();
        p.enterAfterOptions = true;
        return cont(p, msg.empty() ? m_why : msg);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text && option(ctx, in.text)) return cont(prompt(), m_why);
        if (in.kind == Input::Kind::Enter) return run(ctx);
        return cont(prompt(), tr("Press Enter to check."));
    }

private:
    CheckSpec m_set = checkSettings();  // this run's own options
    std::string m_target, m_why, m_export;

    Prompt prompt() const
    {
        const CheckSpec& c = m_set;
        Prompt p;
        p.text = m_target.empty() ? tr("No tracery solid, design or pattern to check (Escape)") : trArgs("Press Enter to check %1", {m_target});
        const bool jewel = c.use != "panel";
        p.options = {{"Target", m_target}, {"Use", jewel ? "Jewellery" : "Panel"}};
        if (jewel) {
            p.options.push_back({"MinWire", c.minWire > 0 ? num(c.minWire) : std::string("Auto")});
            p.options.push_back({"MinHole", c.minHole > 0 ? num(c.minHole) : std::string("Auto")});
            p.options.push_back({"Metal", title(c.metal)});
        } else {
            p.options.push_back({"MinRib", c.minRib > 0 ? num(c.minRib) : std::string("Auto")});
            p.options.push_back({"Tool", c.tool > 0 ? num(c.tool) : std::string("Auto")});
        }
        p.options.push_back({"Export", m_export.empty() ? std::string("None") : m_export});
        return p;
    }

    bool option(CommandContext& ctx, const std::string& text)
    {
        m_why.clear();
        const auto [name, value] = splitOption(text);
        CheckSpec next = m_set;
        auto number = [&](const char* opt, double& field) {
            if (lower(value) == "auto") return void(field = 0);
            auto v = parseNumber(value);
            if (!v || *v < 0) m_why = std::string(opt) + " must be a length not below 0 (Auto).";
            else field = *v;
        };
        if (isOption(name, "Target")) {
            if (!solidObject(ctx.doc, value) && !barsOf(ctx.doc, value) && !patternBars(ctx.doc, value)) m_why = "No tracery solid, design or pattern " + value + ".";
            else m_target = value;
            return true;
        }
        if (isOption(name, "Export")) {
            const std::string l = lower(value);
            if (l == "none" || l.empty()) m_export.clear();
            else if (l.size() < 5 || (l.substr(l.size() - 4) != ".svg" && l.substr(l.size() - 4) != ".dxf")) m_why = "Export: a file path ending in .svg or .dxf (None).";
            else m_export = value;
            return true;
        }
        if (isOption(name, "Use")) {
            auto w = pickWord({"jewellery", "jewelry", "panel"}, value);
            if (!w) m_why = "Use: Jewellery or Panel.";
            else next.use = *w == "panel" ? "panel" : "jewellery";
        } else if (isOption(name, "MinWire")) number("MinWire", next.minWire);
        else if (isOption(name, "MinHole")) number("MinHole", next.minHole);
        else if (isOption(name, "MinRib")) number("MinRib", next.minRib);
        else if (isOption(name, "Tool")) number("Tool", next.tool);
        else if (isOption(name, "Metal")) {
            auto w = pickWord(metalNames(), value);
            if (!w) m_why = "Metal: " + joined(metalNames()) + ".";
            else next.metal = *w;
        } else
            return false;
        if (m_why.empty()) m_set = next, checkSettings() = next;
        return true;
    }

    Step run(CommandContext& ctx)
    {
        if (m_target.empty()) return {Step::State::Done, {}, tr("No tracery solid, design or pattern to check.")};
        std::string source = m_target;
        const ON_Geometry* solid = nullptr;
        if (auto ld = loadSolid(ctx.doc, m_target)) {
            source = ld->first;
            if (const Object* o = ctx.doc.find(solidObject(ctx.doc, m_target))) solid = o->geometry.get();
        }
        const SolidSource src = solidSource(ctx.doc, source);
        if (!src.ok()) return {Step::State::Done, {}, src.why + "."};
        CheckSpec cs = m_set;
        cs.unitsPerMm = ON::UnitScale(ON::LengthUnitSystem::Millimeters, ctx.doc.units());
        const CheckResult C = checkSource(src, cs, solid);
        std::string msg = m_target + " " + C.summary;
        if (!m_export.empty()) {
            const bool dxf = lower(m_export).substr(m_export.size() - 4) == ".dxf";
            const std::string text = dxf ? cutLinesDxf(src) : cutLinesSvg(src, cs.unitsPerMm);
            FILE* fp = std::fopen(m_export.c_str(), "wb");
            if (!fp) msg += " " + trArgs("Could not write %1.", {m_export});
            else {
                std::fwrite(text.data(), 1, text.size(), fp);
                std::fclose(fp);
                msg += " " + trArgs("Cut lines written to %1.", {m_export});
            }
        }
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("TracerySolid", dn::TracerySolidCommand())
DN_COMMAND("TraceryCheck", dn::TraceryCheckCommand())
