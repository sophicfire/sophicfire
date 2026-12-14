// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48B (docs/commands/proportions.md): Proportions. Analyze (the default): the selected facade (its objects seen in
// a view), rectangles typed in (Rects=, e.g. read off an image), or a building generated in a style (Building=classical)
// is read as an outline, storeys, bays, windows and parts; the relations found are reported with their errors and with
// what random layouts of the same parts find; the best ones are drawn as red lines on the layer Proportions::Analysis and
// as a diagram. Generate: a system's control lines on a frame, as a construction step graph (TraceryGraph edits it,
// 47B drags it). Systems: the systems there are. Every option can be typed (run_command).
//   Proportions [Mode=Analyze|Generate|Systems] [Systems=All|golden,root2,...] [Style=classical] [View=Front|Back|Left|
//               Right|Top|CPlane] [Tolerance=1] [Trials=200] [Grade=Auto|1..8] [Rects=kind:x0,y0,x1,y1;...]
//               [Building=<style>] [Draw=Yes|No] [Diagram=Show|No|<file.svg|png|pdf>] [Output=Text|Json]
//               [System=golden] [Width=] [Height=] [Levels=] [At=x,y,z] [Example=Gothic|Classical]
// Card 48D (docs/commands/proportions.md section 10): System=dynamic, root rectangles and armatures:
//               [Root=phi|rootphi|root2..root9|3:2|5:4|4:3|square|1.6|7:5] [Armature=basic|mad|stacked|rebated|overlapping|
//               overlapping_mad|theme|reciprocals|whirling|side_by_side] [Increment=] [MAD=] [N=] [Eye=UR|UL|LR|LL]
//               [Portrait=Yes|No] [Pick=names,globs,groups] [Crop=left|right|top|bottom|x0,y0,x1,y1] [Show=All|Picked];
//               Analyze with Systems=dynamic (or Armature=) also reads the layout against the armatures.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <set>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/DynamicSymmetry.h"
#include "core/PointInput.h"
#include "core/Proportion.h"
#include "core/TraceryDoc.h"
#include "core/Tr.h"
#include "core/arch/ArchStyle.h"

namespace dn {

namespace {

namespace pr = dn::proportion;

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lowerOf(typed), n = lowerOf(name);
    return t.size() >= 2 && n.rfind(t, 0) == 0;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
std::string fmt(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

// Kept while the program runs.
struct Settings {
    std::string mode = "analyze";
    std::string systems = "all";
    std::string style;
    std::string view = "front";
    double tolerance = 1;  // percent
    int trials = 200;
    int grade = 0;
    bool draw = true;
    std::string diagram = "show";
    bool json = false;
    std::string system = "golden";
    double width = 0, height = 0;
    int levels = 0;
    // card 48D: dynamic symmetry
    std::string root = "auto", armature = "basic", eye = "UR", show = "all";  // root auto: phi to draw, the outline's own to analyse
    int increment = 1, mad = 4, n = 4;
    bool portrait = false;
};
Settings& settings()
{
    static Settings s;
    return s;
}

class ProportionsCommand : public Command {
public:
    const char* name() const override { return "Proportions"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        std::string msg;
        for (std::string w; words >> w;)
            if (!option(w)) msg = "Unknown option \"" + w + "\".";
        Prompt p = prompt(ctx);
        // options typed with the name: then Enter runs it (one line through run_command)
        if (ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p, msg.empty() ? m_why : msg);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_corner) return m_corner = false, cont(prompt(ctx));
            return {Step::State::Cancelled, {}, {}};
        }
        if (in.kind == Input::Kind::Text && option(in.text)) {
            if (!m_why.empty()) return cont(prompt(ctx), m_why);
            if (m_listNow) return m_listNow = false, listSystems();
            return cont(prompt(ctx), m_said);
        }
        const Settings& s = m_s;
        if (s.mode == "systems") return listSystems();
        if (s.mode == "generate" || !m_example.empty()) {
            if (in.kind == Input::Kind::Enter) {
                if (m_at) return generate(ctx, *m_at);
                // at the selection's box (in the view plane), else the origin
                return generate(ctx, ON_3dPoint::UnsetPoint);
            }
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Point) p = in.point;
            else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p || !p->IsValid()) return cont(prompt(ctx), "Unknown input: \"" + in.text + "\"");
            return generate(ctx, *p);
        }
        if (in.kind == Input::Kind::Enter) return analyze(ctx);
        return cont(prompt(ctx), "Select the facade's objects and press Enter, or give Rects= / Building=.");
    }

private:
    Settings m_s = settings();
    std::string m_why, m_said, m_rects, m_building, m_example;
    std::string m_pick, m_crop, m_armatures;  // card 48D: this run's picks, crop, armatures to analyse against
    std::optional<ON_3dPoint> m_at;
    bool m_corner = false, m_listNow = false;

    Prompt prompt(CommandContext& ctx) const
    {
        const Settings& s = m_s;
        Prompt p;
        auto yes = [](bool b) { return std::string(b ? "Yes" : "No"); };
        if (s.mode == "generate" || !m_example.empty()) {
            p.text = m_example.empty() ? tr("Lower left corner of the frame (Enter: the selection's box, or the origin)")
                                       : tr("Where the example goes (Enter: the origin)");
            p.options = {{"Mode", "Generate"}, {"System", s.system}, {"Width", s.width > 0 ? fmt(s.width) : std::string("Auto")},
                         {"Height", s.height > 0 ? fmt(s.height) : std::string("Auto")}, {"Levels", s.levels > 0 ? std::to_string(s.levels) : std::string("Auto")},
                         {"View", s.view}, {"Diagram", s.diagram}, {"Example", m_example}};
            if (lowerOf(s.system) == "dynamic") {  // card 48D
                p.options.insert(p.options.begin() + 2, {{"Root", s.root}, {"Armature", s.armature}, {"Increment", std::to_string(s.increment)},
                                                         {"MAD", std::to_string(s.mad)}, {"N", std::to_string(s.n)}, {"Eye", s.eye},
                                                         {"Portrait", yes(s.portrait)}, {"Pick", m_pick}, {"Crop", m_crop},
                                                         {"Show", s.show == "picked" ? "Picked" : "All"}});
            }
            return p;
        }
        p.text = tr("Select the facade's objects, then Enter to analyse (or Rects= / Building=; Mode=Generate draws a system)");
        p.selectObjects = true;
        p.options = {{"Mode", "Analyze"},
                     {"Systems", s.systems},
                     {"Style", s.style.empty() ? std::string("None") : s.style},
                     {"View", s.view},
                     {"Tolerance", fmt(s.tolerance)},
                     {"Trials", std::to_string(s.trials)},
                     {"Grade", s.grade > 0 ? std::to_string(s.grade) : std::string("Auto")},
                     {"Draw", yes(s.draw)},
                     {"Diagram", s.diagram},
                     {"Output", s.json ? "Json" : "Text"},
                     {"Rects", m_rects.empty() ? std::string() : std::string("given")},
                     {"Building", m_building},
                     {"Example", ""},
                     {"Armature", m_armatures.empty() ? std::string("All") : m_armatures},  // card 48D (with Systems=dynamic)
                     {"Root", s.root == "auto" ? std::string("Auto") : s.root}};
        (void)ctx;
        return p;
    }

    // Name=Value (or a name alone where it means something). True when it was one of ours. The run's options are
    // its own copy (m_s), so two runs at once don't share them; a change is remembered for the next run.
    bool option(const std::string& text)
    {
        const bool r = optionOf(text);
        settings() = m_s;
        return r;
    }

    bool optionOf(const std::string& text)
    {
        m_why.clear();
        m_said.clear();
        const auto eq = text.find('=');
        const std::string name = eq == std::string::npos ? text : text.substr(0, eq);
        const std::string value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        const std::string v = lowerOf(value);
        Settings& s = m_s;
        auto yesNo = [&](bool& field) {
            if (v.empty()) field = !field;
            else if (v == "yes" || v == "y" || v == "on" || v == "true") field = true;
            else if (v == "no" || v == "n" || v == "off" || v == "false") field = false;
            else m_why = name + ": Yes or No.";
            return true;
        };
        auto number = [&](double& field, double lo, double hi, bool autoOk) {
            if (autoOk && (v == "auto" || v.empty())) return field = 0, true;
            auto n = parseNumber(value);
            if (!n || *n < lo || *n > hi) m_why = name + " must be a number from " + fmt(lo) + " to " + fmt(hi) + (autoOk ? " (or Auto)." : ".");
            else field = *n;
            return true;
        };
        if (isOption(name, "Mode")) {
            if (v.rfind("an", 0) == 0) s.mode = "analyze";
            else if (v.rfind("gen", 0) == 0) s.mode = "generate";
            else if (v.rfind("sys", 0) == 0 || v == "list") s.mode = "systems", m_listNow = true;
            else m_why = "Mode: Analyze, Generate or Systems.";
            return true;
        }
        // "System" (Generate's one) before "Systems" (Analyze's list): "System" is also the start of "Systems", so it went
        // to the list before card 48D found it
        if (lowerOf(name) == "system") {
            if (!pr::resolveSystemName(value)) return m_why = "No proportion system \"" + value + "\" (Mode=Systems lists them).", true;
            s.system = value;
            return true;
        }
        if (isOption(name, "Systems")) {
            if (v.empty() || v == "all") return s.systems = "all", true;
            std::stringstream ss(value);
            for (std::string x; std::getline(ss, x, ',');)
                if (!pr::resolveSystemName(x)) return m_why = "No proportion system \"" + x + "\" (Mode=Systems lists them).", true;
            s.systems = value;
            return true;
        }
        if (isOption(name, "System")) {
            if (!pr::resolveSystemName(value)) return m_why = "No proportion system \"" + value + "\" (Mode=Systems lists them).", true;
            s.system = value;
            return true;
        }
        if (isOption(name, "Style")) {
            if (v.empty() || v == "none") return s.style.clear(), true;
            json::Value st;
            std::string why;
            if (!arch::style::resolve(value, st, why)) return m_why = "Style: " + why, true;
            s.style = value;
            return true;
        }
        if (isOption(name, "View")) {
            if (!pr::viewPlane(v)) return m_why = "View: Front, Back, Left, Right, Top or CPlane.", true;
            s.view = v;
            return true;
        }
        if (isOption(name, "Tolerance")) return number(s.tolerance, 0.01, 20, false);
        if (isOption(name, "Trials")) {
            double t = s.trials;
            number(t, 0, 2000, false);
            s.trials = int(t);
            return true;
        }
        if (isOption(name, "Grade")) {
            double g = s.grade;
            number(g, 1, 8, true);
            s.grade = int(g);
            return true;
        }
        if (isOption(name, "Draw")) return yesNo(s.draw);
        if (isOption(name, "Diagram")) {
            if (v.empty() || v == "show" || v == "yes") s.diagram = "show";
            else if (v == "no" || v == "none" || v == "off") s.diagram = "no";
            else s.diagram = value;  // a file
            return true;
        }
        if (isOption(name, "Output")) {
            if (v == "json") s.json = true;
            else if (v == "text" || v.empty()) s.json = false;
            else m_why = "Output: Text or Json.";
            return true;
        }
        if (isOption(name, "Rects")) {
            pr::Layout l;
            std::string why;
            if (!pr::readLayoutText(value, l, why)) return m_why = "Rects: " + why + ".", true;
            m_rects = value;
            m_said = std::to_string(l.rects.size()) + " rectangles given.";
            return true;
        }
        if (isOption(name, "Building")) {
            json::Value st;
            std::string why;
            if (!arch::style::resolve(value.empty() ? "classical" : value, st, why)) return m_why = "Building: " + why, true;
            m_building = value.empty() ? "classical" : value;
            return true;
        }
        // card 48D: dynamic symmetry
        if (isOption(name, "Root")) {
            if (v.empty() || v == "auto") return s.root = "auto", true;
            if (!pr::dynamic::findRoot(value)) return m_why = "Root: phi, rootphi, root2 ... root9, 3:2, 5:4, 4:3, square, or a ratio (1.6, 7:5).", true;
            s.root = value;
            return true;
        }
        if (isOption(name, "Armature")) {
            // Generate draws one; Analyze reads against these (All: the ten)
            if (v.empty() || v == "all" || v == "auto") return m_armatures = "all", true;
            std::stringstream ss(value);
            int count = 0;
            for (std::string x; std::getline(ss, x, ',');) {
                if (!pr::dynamic::findArmature(x))
                    return m_why = "Armature: no \"" + x + "\" (basic, mad, stacked, rebated, overlapping, overlapping_mad, theme, reciprocals, whirling, side_by_side, or All).", true;
                ++count;
            }
            m_armatures = value;
            if (count == 1) s.armature = pr::dynamic::findArmature(value)->id;
            return true;
        }
        if (isOption(name, "Increment")) {
            double x = s.increment;
            number(x, 1, 8, false);
            s.increment = int(x);
            return true;
        }
        if (lowerOf(name) == "mad") {
            double x = s.mad;
            number(x, 2, 20, false);
            s.mad = int(x);
            return true;
        }
        if (lowerOf(name) == "n" || isOption(name, "Count")) {
            double x = s.n;
            number(x, 2, 20, false);
            s.n = int(x);
            return true;
        }
        if (isOption(name, "Eye")) {
            if (v != "ur" && v != "ul" && v != "lr" && v != "ll") return m_why = "Eye: UR, UL, LR or LL (the eye the whirling squares turn round).", true;
            s.eye = value;
            for (char& c : s.eye) c = char(std::toupper(static_cast<unsigned char>(c)));
            return true;
        }
        if (isOption(name, "Portrait")) return yesNo(s.portrait);
        if (isOption(name, "Pick")) return m_pick = value, true;
        if (isOption(name, "Crop")) return m_crop = (v == "none" || v == "no") ? std::string() : value, true;
        if (isOption(name, "Show")) {
            if (v.rfind("pick", 0) == 0) s.show = "picked";
            else if (v.empty() || v == "all") s.show = "all";
            else m_why = "Show: All (the rest faint) or Picked (only what is picked).";
            return true;
        }
        if (isOption(name, "Width")) return number(s.width, 0, 1e12, true);
        if (isOption(name, "Height")) return number(s.height, 0, 1e12, true);
        if (isOption(name, "Levels")) {
            double l = s.levels;
            number(l, 0, 8, true);
            s.levels = int(l);
            return true;
        }
        if (isOption(name, "At")) {
            auto p = parsePoint(value, ON_xy_plane, std::nullopt);
            if (!p) return m_why = "At: a point x,y,z.", true;
            m_at = *p;
            return true;
        }
        if (isOption(name, "Example")) {
            if (v.rfind("goth", 0) == 0) m_example = "gothic";
            else if (v.rfind("class", 0) == 0) m_building = "classical", m_example.clear();
            else if (v.empty()) m_example.clear();
            else m_why = "Example: Gothic (a section set out ad quadratum) or Classical (a classical facade analysed).";
            return true;
        }
        return false;
    }

    Step listSystems()
    {
        std::ostringstream o;
        o << "Proportion systems (data/proportion_systems):\n";
        for (const pr::System& s : pr::systems()) {
            o << "  " << s.id << " (" << s.family << "): " << s.name << " / " << s.nameZh;
            if (!s.ratios.empty()) {
                o << " [";
                for (size_t i = 0; i < s.ratios.size(); ++i) o << (i ? ", " : "") << s.ratios[i].name << " " << fmt(s.ratios[i].value);
                o << "]";
            }
            o << "\n";
        }
        if (m_s.json) {
            json::Value dummyArgs = json::Value::object();
            Document* none = nullptr;
            (void)none;
            json::Value a = json::Value::array();
            for (const pr::System& s : pr::systems()) a.push(s.json);
            return {Step::State::Done, {}, json::write(a)};
        }
        return {Step::State::Done, {}, o.str()};
    }

    Step analyze(CommandContext& ctx)
    {
        const Settings& s = m_s;
        pr::Layout layout;
        std::string why;
        std::string what;
        if (!m_building.empty()) {
            if (!pr::styledFacade(m_building, layout, why)) return cont(prompt(ctx), "Building: " + why);
            // put the generated facade's lines where the analysis is drawn: at the origin in the view plane
            layout.plane = *pr::viewPlane(s.view, ctx.cplane);
            layout.metersPerUnit = 1;
            // its lengths are metres: shown in the model's units
            const double upm = 1.0 / std::max(1e-12, ON::UnitScale(ctx.doc.units(), ON::LengthUnitSystem::Meters));
            for (pr::Rect& r : layout.rects) r.x0 *= upm, r.y0 *= upm, r.x1 *= upm, r.y1 *= upm;
            layout.metersPerUnit = 1.0 / upm;
            what = "the " + m_building + " facade";
        } else if (!m_rects.empty()) {
            if (!pr::readLayoutText(m_rects, layout, why)) return cont(prompt(ctx), "Rects: " + why);
            layout.plane = *pr::viewPlane(s.view, ctx.cplane);
            layout.metersPerUnit = ON::UnitScale(ctx.doc.units(), ON::LengthUnitSystem::Meters);
            layout.source = std::to_string(layout.rects.size()) + " rectangles given";
            what = "the rectangles given";
        } else {
            const auto ids = ctx.doc.selected();
            if (ids.empty()) return cont(prompt(ctx), "Select the facade's objects first (or give Rects= / Building=).");
            layout = pr::layoutFromObjects(ctx.doc, ids, *pr::viewPlane(s.view, ctx.cplane));
            layout.source = std::to_string(layout.rects.size()) + " objects seen from the " + s.view;
            what = "the selection";
            if (layout.rects.empty()) return cont(prompt(ctx), "Nothing in the selection has an area seen from the " + s.view + " (try another View).");
        }
        json::Value args = json::Value::object();
        if (s.systems != "all") args.set("systems", json::Value::string(s.systems));
        if (!s.style.empty()) args.set("style", json::Value::string(s.style));
        else if (!m_building.empty()) args.set("style", json::Value::string(m_building));
        args.set("tolerance", json::Value::number(s.tolerance));
        args.set("trials", json::Value::number(s.trials));
        if (s.grade > 0) args.set("grade", json::Value::number(s.grade));
        pr::Options o;
        std::vector<std::string> notes;
        if (!pr::optionsFrom(args, o, why, &notes)) return cont(prompt(ctx), why);
        pr::Analysis a = pr::analyze(layout, o);
        if (!a.ok) return cont(prompt(ctx), a.why);
        for (const std::string& n : notes) a.notes.insert(a.notes.begin(), n);
        std::vector<ObjectId> drawn;
        if (s.draw) drawn = pr::addAnalysisLines(ctx.doc, a);
        const bool zh = languageStore().current && languageStore().current() == "zh_CN";
        // card 48D: the layout against the armatures too, when dynamic symmetry is asked for
        std::optional<pr::dynamic::Analysis> dyn;
        if (!m_armatures.empty() || std::any_of(o.systems.begin(), o.systems.end(), [](const pr::SystemRef& r) { return r.system && r.system->id == "dynamic"; })) {
            pr::dynamic::AnalyzeOptions dopt;
            if (!m_armatures.empty() && lowerOf(m_armatures) != "all") {
                std::stringstream ss(m_armatures);
                for (std::string x; std::getline(ss, x, ',');) dopt.armatures.push_back(x);
            }
            dopt.root = s.root.empty() ? std::string("auto") : s.root;
            dopt.trials = s.trials, dopt.increment = s.increment, dopt.mad = s.mad, dopt.n = s.n;
            dyn = pr::dynamic::analyze(layout, dopt);
            if (s.draw && dyn->ok) {
                const auto more = drawArmatureHits(ctx.doc, *dyn, layout);
                drawn.insert(drawn.end(), more.begin(), more.end());
            }
        }
        std::string diagramNote;
        if (s.diagram != "no") diagramNote = showDiagram(ctx, dyn && dyn->ok ? pr::dynamic::analysisSheet(*dyn) : pr::analysisSheet(a), "Proportions", s.diagram);
        if (s.json) {
            json::Value j = pr::analysisJson(a);
            if (!drawn.empty()) {
                json::Value ids = json::Value::array();
                for (ObjectId id : drawn) ids.push(json::Value::number(double(id)));
                j.set("objects", ids);
            }
            if (!diagramNote.empty()) j.set("diagram", json::Value::string(diagramNote));
            if (dyn) j.set("dynamic", pr::dynamic::analysisJson(*dyn));
            return {Step::State::Done, {}, json::write(j)};
        }
        std::string text = pr::reportText(a, zh);
        if (dyn) text += "\n" + pr::dynamic::reportText(*dyn);
        if (!drawn.empty()) text += (zh ? "  画出 " : "  Drawn: ") + std::to_string(drawn.size()) + (zh ? " 条线和标记，图层 Proportions::Analysis。" : " lines and marks on Proportions::Analysis.");
        if (!diagramNote.empty()) text += "\n  " + diagramNote;
        (void)what;
        return {Step::State::Done, {}, text};
    }

    // Card 48D: the best armature's lines and points the design uses, red on Proportions::Analysis (replaced with the
    // analysis' own lines next time).
    std::vector<ObjectId> drawArmatureHits(Document& doc, const pr::dynamic::Analysis& d, const pr::Layout& layout)
    {
        std::vector<ObjectId> made;
        if (d.armatures.empty() || !d.armatures.front().set) return made;
        const auto& best = d.armatures.front();
        const pr::dynamic::Set& set = *best.set;
        const pr::Rect* outline = nullptr;
        for (const pr::Rect& r : d.layout.rects)
            if (r.kind == "outline") outline = &r;
        if (!outline) return made;
        int li = -1;
        for (const Object& o : doc.objects())
            for (const auto& [k, v] : o.userStrings)
                if (k == "DNURBS.Proportion" && v.rfind("analysis", 0) == 0) li = o.layer;
        if (li < 0) {
            const auto& L = doc.layers();
            for (size_t i = 0; i < L.size(); ++i)
                if (L[i].name == "Analysis" && L[i].parent >= 0 && L[size_t(L[i].parent)].name == "Proportions") li = int(i);
        }
        const ON_Plane& pl = layout.plane;
        const double ox = outline->x0, oy = outline->y0, diag = std::hypot(outline->w(), outline->h());
        int n = 0;
        std::set<std::string> done;
        for (const auto& h : best.hits) {
            ++n;
            if (!done.insert(h.element).second) continue;
            auto tag = [&](ObjectId id) {
                if (!id) return;
                doc.setObjectUserStrings(id, {{"DNURBS.Proportion", "analysis|d" + std::to_string(n) + "|armature"}, {"DNURBS.Proportion.Text", h.text}});
                doc.setObjectColor(id, ON_Color(232, 71, 43));
                made.push_back(id);
            };
            if (const auto* l = set.line(h.element)) {
                ON_LineCurve lc(ON_Line(pl.PointAt(l->a.x + ox, l->a.y + oy), pl.PointAt(l->b.x + ox, l->b.y + oy)));
                tag(doc.add(lc, li));
            } else if (const auto* p = set.point(h.element)) {
                ON_Circle c(ON_Plane(pl.PointAt(p->p.x + ox, p->p.y + oy), pl.xaxis, pl.yaxis), diag * 0.008);
                ON_ArcCurve ac(c);
                tag(doc.add(ac, li));
            }
        }
        return made;
    }

    // The diagram: shown, written, or (no window: tests) an .svg written here.
    std::string showDiagram(CommandContext& ctx, const DiagramSheet& sheet, const std::string& title, const std::string& where)
    {
        const bool show = where == "show";
        if (show && !ctx.windows()) return {};  // MCP and scripts: give a file to have it
        if (ctx.diagramOut) {
            const std::string e = ctx.diagramOut(sheet, title, show ? std::string() : where);
            if (!e.empty()) return "Diagram not written: " + e;
            return show ? std::string() : "Diagram written to " + where;
        }
        if (show) return {};
        const std::string svg = diagramSvg(sheet);
        if (where.size() < 4 || lowerOf(where.substr(where.size() - 4)) != ".svg") return "Diagram: only .svg can be written here";
        std::ofstream f(where);
        if (!f) return "Diagram not written: cannot open " + where;
        f << svg;
        return "Diagram written to " + where;
    }

    // Card 48D: an armature on a root rectangle, everything named, the picked red and the rest faint, as a step graph.
    Step generateDynamic(CommandContext& ctx, ON_3dPoint at, ON_Plane plane)
    {
        const Settings& s = m_s;
        const double upm = 1.0 / std::max(ON::UnitScale(ctx.doc.units(), ON::LengthUnitSystem::Meters), 1e-12);
        pr::dynamic::Spec spec;
        spec.root = s.root == "auto" || s.root.empty() ? "phi" : s.root;
        spec.armature = s.armature, spec.increment = s.increment, spec.mad = s.mad, spec.n = s.n, spec.eye = s.eye, spec.show = s.show;
        spec.portrait = s.portrait, spec.pick = m_pick, spec.crop = m_crop;
        spec.width = s.width, spec.height = s.height;
        // the frame: the sizes given, else the selection's box in the view plane (its width; the root gives the height
        // unless both are asked for), else 10 m wide
        ON_BoundingBox sel;
        const auto ids = ctx.doc.selected();
        if (!ids.empty()) {
            ON_Xform toPlane;
            toPlane.ChangeBasis(ON_Plane::World_xy, plane);
            for (ObjectId id : ids)
                if (const Object* o = ctx.doc.find(id); o && o->geometry) {
                    ON_BoundingBox b;
                    if (o->geometry->GetTightBoundingBox(b, false, &toPlane)) sel.Union(b);
                }
        }
        if (!(spec.width > 0) && !(spec.height > 0) && sel.IsValid()) {
            if (spec.portrait) spec.height = sel.m_max.y - sel.m_min.y;
            else spec.width = sel.m_max.x - sel.m_min.x;
        }
        if (!(spec.width > 0) && !(spec.height > 0)) spec.width = 10 * upm;
        if (!at.IsValid()) at = sel.IsValid() ? plane.PointAt(sel.m_min.x, sel.m_min.y) : ON_3dPoint::Origin;
        plane.origin = at;
        plane.UpdateEquation();
        std::string why;
        auto set = pr::dynamic::build(spec, pr::nextGraphName(ctx.doc, "Armature"), &why);
        if (!set) return cont(prompt(ctx), why);
        std::string name;
        const auto made = pr::dynamic::addSet(ctx.doc, *set, plane, &name);
        std::string note;
        if (s.diagram != "no") note = showDiagram(ctx, pr::dynamic::sheet(*set), "Proportions", s.diagram);
        if (s.json) {
            json::Value j = pr::dynamic::setJson(*set);
            j.set("graph", json::Value::string(name));
            json::Value a = json::Value::array();
            for (ObjectId id : made) a.push(json::Value::number(double(id)));
            j.set("objects", a);
            if (!note.empty()) j.set("diagram", json::Value::string(note));
            return {Step::State::Done, {}, json::write(j)};
        }
        int crossings = 0;
        for (const auto& p : set->points) crossings += p.kind == "crossing";
        std::string text = set->rootName + " " + (pr::dynamic::findArmature(set->spec.armature) ? pr::dynamic::findArmature(set->spec.armature)->name : set->spec.armature) +
                           " on a " + fmt(set->W) + " x " + fmt(set->H) + " frame: " + std::to_string(set->lines.size()) + " lines, " + std::to_string(set->arcs.size()) +
                           " arcs, " + std::to_string(crossings) + " crossings, " + std::to_string(set->rects.size()) + " sub-rectangles, all named; " +
                           std::to_string(made.size()) + " curves on Proportions::dynamic, graph " + name + " (exact; TraceryGraph use " + name +
                           ", set r or W to change the root or the frame).";
        if (!set->picked.empty()) {
            text += " Picked (red): ";
            for (size_t i = 0; i < set->picked.size() && i < 16; ++i) text += (i ? ", " : "") + set->picked[i];
            if (set->picked.size() > 16) text += " ... (" + std::to_string(set->picked.size()) + ")";
            text += ".";
            for (const std::string& p : set->picked)
                if (const auto* pt = set->point(p)) text += " " + p + ": " + pr::dynamic::whereWords(*set, pt->p) + ".";
        }
        for (const std::string& n : set->pickNotes) text += " " + n + ".";
        for (const std::string& n : set->notes) text += " " + n;
        if (!note.empty()) text += " " + note;
        return {Step::State::Done, {}, text};
    }

    Step generate(CommandContext& ctx, ON_3dPoint at)
    {
        const Settings& s = m_s;
        ON_Plane plane = *pr::viewPlane(s.view, ctx.cplane);
        const double mpu = ON::UnitScale(ctx.doc.units(), ON::LengthUnitSystem::Meters);
        const double upm = 1.0 / std::max(mpu, 1e-12);
        if (m_example == "gothic") {
            if (!at.IsValid()) at = ON_3dPoint::Origin;
            plane.origin = at;
            plane.UpdateEquation();
            const double S = s.width > 0 ? s.width : 30 * upm;
            tracery::Graph g = pr::gothicSectionGraph(S, pr::nextGraphName(ctx.doc, "GothicSection"));
            g.plane = plane;
            std::string name;
            const auto ids = pr::addControlGraph(ctx.doc, g, "ad-quadratum", &name);
            std::string note;
            if (s.diagram != "no") note = showDiagram(ctx, pr::graphSheet(g, tracery::evaluate(g), "AD QUADRATUM  方形法剖面", "A nave and two aisles in a governing square of " + fmt(S) + ": piers at S/4 and 3S/4, aisle vault S/4 to S/2, nave vault S/2 to S."), "Proportions", s.diagram);
            return {Step::State::Done, {}, "A Gothic section set out ad quadratum (S = " + fmt(S) + "): " + std::to_string(ids.size()) + " curves on Proportions::ad-quadratum, graph " + name +
                                               " (TraceryGraph use " + name + "; set S to resize)." + (note.empty() ? "" : " " + note)};
        }
        const auto ref = pr::resolveSystemName(s.system);
        if (!ref) return cont(prompt(ctx), "No proportion system \"" + s.system + "\".");
        if (ref->system->id == "dynamic") return generateDynamic(ctx, at, plane);
        pr::Frame f;
        f.levels = s.levels, f.grade = s.grade, f.ratio = ref->ratio, f.metersPerUnit = mpu;
        f.width = s.width, f.height = s.height;
        // the frame: the sizes given, else the selection's box in the view plane, else 10 m by 10 m / phi
        ON_BoundingBox sel;
        const auto ids = ctx.doc.selected();
        if (!ids.empty()) {
            ON_Xform toPlane;
            toPlane.ChangeBasis(ON_Plane::World_xy, plane);
            for (ObjectId id : ids)
                if (const Object* o = ctx.doc.find(id); o && o->geometry) {
                    ON_BoundingBox b;
                    if (o->geometry->GetTightBoundingBox(b, false, &toPlane)) sel.Union(b);
                }
        }
        if (!(f.width > 0) && sel.IsValid()) f.width = sel.m_max.x - sel.m_min.x;
        if (!(f.height > 0) && sel.IsValid()) f.height = sel.m_max.y - sel.m_min.y;
        if (!(f.width > 0)) f.width = 10 * upm;
        if (!(f.height > 0)) f.height = f.width / 1.6180339887;
        if (!at.IsValid()) at = sel.IsValid() ? plane.PointAt(sel.m_min.x, sel.m_min.y) : ON_3dPoint::Origin;
        plane.origin = at;
        plane.UpdateEquation();
        std::string why;
        auto g = pr::controlGraph(*ref->system, f, pr::nextGraphName(ctx.doc, "Proportion"), &why);
        if (!g) return cont(prompt(ctx), why);
        g->plane = plane;
        std::string name;
        const auto made = pr::addControlGraph(ctx.doc, *g, ref->system->id, &name);
        std::string note;
        if (s.diagram != "no") note = showDiagram(ctx, pr::graphSheet(*g, tracery::evaluate(*g), "CONTROL LINES  控制线", ref->system->name + ": " + ref->system->summary), "Proportions", s.diagram);
        if (s.json) {
            json::Value j = json::Value::object();
            j.set("graph", json::Value::string(name));
            j.set("system", json::Value::string(ref->system->id));
            json::Value a = json::Value::array();
            for (ObjectId id : made) a.push(json::Value::number(double(id)));
            j.set("objects", a);
            j.set("text", json::Value::string(tracery::toText(*g)));
            return {Step::State::Done, {}, json::write(j)};
        }
        return {Step::State::Done, {},
                ref->system->name + " on a " + fmt(f.width) + " x " + fmt(f.height) + " frame: " + std::to_string(made.size()) + " curves on Proportions::" + ref->system->id +
                    ", graph " + name + " (exact; TraceryGraph use " + name + " to change a step, drag its points; snap to its lines)." + (note.empty() ? "" : " " + note)};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Proportions", dn::ProportionsCommand())
