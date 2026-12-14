// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48C (docs/commands/grammar.md): Grammar and IceRay.
//   Grammar [Load=<grammar | file.json>] [Name=<derivation>] [Seed=n] [Params=name:value,...] [Step[=n]] [Apply=<rule>]
//           [Shape=<id>] [Run[=n|All]] [Undo[=n]] [BarWidth=] [Frame=] [Depth=] [At=x,y,z] [List] [Rules] [Show] [Ops]
//           [Delete] [Output=Text|Json]
//     Load= starts a derivation of a grammar (the library's, or JSON) at the origin (or At=, or a point picked); without
//     it the named derivation (the last one when none is named) is worked on: Undo first, then Apply / Step, then Run.
//     Seed= or Params= on an existing derivation derive it afresh, as many steps. Every option can be typed in one line
//     (MCP run_command); Enter does it.
//   IceRay [Width=] [Height=] [Size=] [Seed=] [BarWidth=] [Frame=] [Depth=] [Steps=All|n] [At=x,y,z]
//     An ice-ray lattice panel in one go: the rectangle (or a closed polyline selected first) cracked by the ice-ray
//     grammar, its bars trimmed with a frame round it, flat or extruded.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/GrammarDoc.h"
#include "core/PointInput.h"
#include "core/Tr.h"

namespace dn {

namespace {

namespace gr = dn::grammar;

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
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}

// ---------------------------------------------------------------- Grammar

class GrammarCommand : public Command {
public:
    const char* name() const override { return "Grammar"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        std::string msg;
        for (std::string w; words >> w;)
            if (!option(w)) msg = "Unknown option \"" + w + "\".";
        if (!m_why.empty()) msg = m_why;
        Prompt p = prompt(ctx);
        if (ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p, msg);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt(ctx), m_why);
        if (in.kind == Input::Kind::Enter) return run(ctx, std::nullopt);
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p || !p->IsValid()) return cont(prompt(ctx), "Unknown input: \"" + in.text + "\"");
        if (m_load.empty()) return cont(prompt(ctx), "A point is only wanted with Load= (where the new derivation goes).");
        return run(ctx, *p);
    }

private:
    std::string m_why, m_load, m_name, m_params, m_apply, m_show;
    std::optional<long long> m_seed;
    std::optional<ON_3dPoint> m_at;
    int m_step = 0, m_undo = 0, m_shape = -1;
    std::optional<int> m_run;  // 0: all
    double m_bar = -2, m_frame = -2, m_depth = -2;
    bool m_delete = false, m_json = false;

    Prompt prompt(CommandContext& ctx) const
    {
        (void)ctx;
        Prompt p;
        p.text = m_load.empty() ? tr("Enter to apply (Step=, Apply=, Run=, Undo= on the last derivation; Load= starts one)")
                                : tr("Where the axiom's origin goes (Enter: the origin)");
        p.options = {{"Load", m_load}, {"Name", m_name}, {"Seed", m_seed ? std::to_string(*m_seed) : std::string()},
                     {"Params", m_params}, {"Step", m_step ? std::to_string(m_step) : std::string()}, {"Apply", m_apply},
                     {"Run", m_run ? (*m_run ? std::to_string(*m_run) : std::string("All")) : std::string()},
                     {"Undo", m_undo ? std::to_string(m_undo) : std::string()}, {"BarWidth", m_bar >= 0 ? fmt(m_bar) : std::string("Grammar")},
                     {"Frame", m_frame >= 0 ? fmt(m_frame) : std::string("Grammar")}, {"Depth", m_depth >= 0 ? fmt(m_depth) : std::string("0")},
                     {"List", ""}, {"Rules", ""}, {"Show", ""}, {"Ops", ""}, {"Output", m_json ? "Json" : "Text"}};
        return p;
    }

    bool option(const std::string& text)
    {
        m_why.clear();
        auto [name, value] = splitOption(text);
        const std::string v = lowerOf(value);
        auto count = [&](int& field, int fallback) {
            if (value.empty()) return field = fallback, true;
            const auto n = parseNumber(value);
            if (!n || *n < 0 || *n > 100000) return m_why = name + ": a whole number.", true;
            field = int(std::lround(*n));
            return true;
        };
        auto length = [&](double& field) {
            if (v.empty() || v == "grammar" || v == "auto") return field = -1, true;
            const auto n = parseNumber(value);
            if (!n || *n < 0) return m_why = name + ": a length of 0 or more (Grammar: the grammar's own).", true;
            field = *n;
            return true;
        };
        if (isOption(name, "Load")) {
            std::string why;
            if (!gr::resolveGrammar(value, &why)) return m_why = "Load: " + why, true;
            m_load = value;
            return true;
        }
        if (isOption(name, "Name")) return m_name = value, true;
        if (isOption(name, "Seed")) {
            const auto n = parseNumber(value);
            if (!n) return m_why = "Seed: a whole number.", true;
            m_seed = (long long)std::llround(*n);
            return true;
        }
        if (isOption(name, "Params")) {
            std::map<std::string, std::string> p;
            std::string why;
            if (!gr::readParams(value, p, &why)) return m_why = "Params: " + why + " (e.g. size:90,W:600).", true;
            m_params = value;
            return true;
        }
        if (isOption(name, "Step")) return count(m_step, 1);
        if (isOption(name, "Apply")) return m_apply = value, true;
        if (isOption(name, "Shape")) {
            const auto n = parseNumber(value);
            if (!n || *n < 0) return m_why = "Shape: a shape's id (Show lists them).", true;
            m_shape = int(std::lround(*n));
            return true;
        }
        if (isOption(name, "Run")) {
            if (v.empty() || v == "all") return m_run = 0, true;
            int n = 0;
            count(n, 0);
            m_run = n;
            return true;
        }
        if (isOption(name, "Undo")) return count(m_undo, 1);
        if (isOption(name, "BarWidth")) return length(m_bar);
        if (isOption(name, "Frame")) return length(m_frame);
        if (isOption(name, "Depth")) return length(m_depth);
        if (isOption(name, "At")) {
            auto p = parsePoint(value, ON_xy_plane, std::nullopt);
            if (!p) return m_why = "At: a point x,y,z.", true;
            m_at = *p;
            return true;
        }
        if (isOption(name, "List")) return m_show = "list", true;
        if (isOption(name, "Rules")) return m_show = "rules", true;
        if (isOption(name, "Show")) return m_show = "show", true;
        if (isOption(name, "Ops")) return m_show = "ops", true;
        if (isOption(name, "Delete")) return m_delete = true, true;
        if (isOption(name, "Output")) {
            if (v == "json") m_json = true;
            else if (v == "text" || v.empty()) m_json = false;
            else m_why = "Output: Text or Json.";
            return true;
        }
        return false;
    }

    Step done(const std::string& text) { return {Step::State::Done, {}, text}; }
    Step stay(CommandContext& ctx, const std::string& why) { return cont(prompt(ctx), why); }

    void setOutput(gr::DocDerivation& d) const
    {
        if (m_bar >= 0 || m_bar == -1) d.out.bar = m_bar >= 0 ? m_bar : -1;
        if (m_frame >= 0 || m_frame == -1) d.out.frame = m_frame >= 0 ? m_frame : -1;
        if (m_depth >= 0) d.out.depth = m_depth;
    }

    std::string report(const gr::DocDerivation& d, const gr::Applied& ap, const std::string& extra) const
    {
        if (m_json) {
            json::Value j = gr::derivationJson(d, false);
            json::Value ids = json::Value::array();
            for (ObjectId id : ap.objects) ids.push(json::Value::number(double(id)));
            j.set("objects", ids);
            j.set("summary", json::Value::string(ap.summary));
            if (!extra.empty()) j.set("note", json::Value::string(extra));
            return json::write(j);
        }
        std::string t = ap.summary;
        if (!extra.empty()) t += " " + extra;
        const std::string last = gr::derivationText(d.state, 6);
        if (!last.empty()) t += "\n" + last;
        return t;
    }

    Step run(CommandContext& ctx, std::optional<ON_3dPoint> point)
    {
        if (!m_why.empty()) return stay(ctx, m_why);
        if (m_show == "list") {
            std::string t = "Grammars (data/grammars):\n";
            for (const gr::Grammar& g : gr::library()) {
                t += "  " + g.id + ": " + g.name + " / " + g.nameZh + " (" + std::to_string(g.rules.size()) + " rules; params";
                for (const gr::Param& p : g.params) t += " " + p.name + "=" + p.value;
                t += ")\n";
            }
            const auto names = gr::derivationNames(ctx.doc);
            t += "Derivations here: " + (names.empty() ? std::string("none") : std::string());
            for (size_t i = 0; i < names.size(); ++i) t += (i ? ", " : "") + names[i];
            return done(t);
        }
        if (m_show == "ops") {
            std::string t = "Operations a rule's right side can name:\n";
            for (const gr::OpInfo& o : gr::ops()) t += std::string("  ") + o.name + " (" + o.takes + "; " + o.params + "): " + o.summary + "\n";
            return done(t);
        }
        std::map<std::string, std::string> params;
        std::string why;
        if (!m_params.empty()) gr::readParams(m_params, params, &why);

        gr::DocDerivation d;
        std::string extra;
        if (!m_load.empty()) {
            auto g = gr::resolveGrammar(m_load, &why);
            if (!g) return stay(ctx, why);
            if (m_show == "rules") return done(rulesText(*g));
            auto s = gr::begin(*g, params, m_seed.value_or(1), &why);
            if (!s) return stay(ctx, why);
            d.state = std::move(*s);
            d.name = m_name.empty() ? gr::nextDerivationName(ctx.doc, g->id == "ice-ray" ? "IceRay" : "Grammar") : m_name;
            if (!gr::derivationObjects(ctx.doc, d.name).empty()) return stay(ctx, "There is a derivation " + d.name + " already (Name= another).");
            d.plane = ctx.cplane;
            d.plane.origin = point ? *point : m_at ? *m_at : ctx.cplane.origin;
            d.plane.UpdateEquation();
        } else {
            std::string n = m_name;
            if (n.empty()) {
                const auto all = gr::derivationNames(ctx.doc);
                if (all.empty()) return stay(ctx, "No derivation here yet: Load=<grammar> starts one (List shows the grammars).");
                n = all.back();
            }
            auto x = gr::loadDerivation(ctx.doc, n, &why);
            if (!x) return stay(ctx, why);
            d = std::move(*x);
            if (m_show == "rules") return done(rulesText(d.state.g));
            if (m_delete) {
                gr::deleteDerivation(ctx.doc, d.name, "Grammar");
                return done("Deleted " + d.name + ".");
            }
            if (m_show == "show") {
                std::string t = d.name + ": grammar " + d.state.g.id + ", seed " + std::to_string(d.state.seed) + ", " + std::to_string(d.state.derivation.size()) + " applications.\n";
                t += gr::derivationText(d.state);
                t += "Live shapes:";
                int k = 0;
                for (const gr::Shape* s : gr::leaves(d.state)) {
                    if (k++ == 60) {
                        t += " ...";
                        break;
                    }
                    t += " " + s->label + "#" + std::to_string(s->id);
                }
                if (m_json) return done(json::write(gr::derivationJson(d, true)));
                return done(t);
            }
            // a new seed or parameters: derived afresh, as many steps (to the end when it had run to its end)
            auto all = d.state.overrides;
            for (const auto& [k, v] : params) all[k] = v;
            const long long seed = m_seed.value_or(d.state.seed);
            if (all != d.state.overrides || seed != d.state.seed) {
                gr::State probe = d.state;
                const bool finished = !gr::step(probe).applied;
                const int steps = int(d.state.derivation.size());
                auto s = gr::begin(d.state.g, all, seed, &why);
                if (!s) return stay(ctx, why);
                gr::run(*s, finished ? 0 : steps);
                d.state = std::move(*s);
                extra += "Derived afresh.";
            }
        }
        setOutput(d);
        if (m_undo > 0 && !gr::undo(d.state, m_undo, &why)) return stay(ctx, "Undo: " + why);
        int made = 0;
        if (!m_apply.empty() || m_shape >= 0 || m_step > 0) {
            const int n = std::max(1, m_step);
            for (int i = 0; i < n; ++i) {
                const gr::StepResult r = gr::step(d.state, m_apply, m_shape);
                if (!r.applied) {
                    if (made == 0 && !r.done) return stay(ctx, r.why);
                    extra += (extra.empty() ? "" : " ") + r.why + ".";
                    break;
                }
                ++made;
            }
        }
        if (m_run) {
            std::string w;
            made += gr::run(d.state, *m_run, 5000, &w);
            if (!w.empty()) extra += (extra.empty() ? "" : " ") + w + ".";
        }
        const gr::Applied ap = gr::applyDerivation(ctx.doc, d, "Grammar");
        if (!ap.ok) return stay(ctx, ap.why);
        if (made) extra = std::to_string(made) + " applied. " + extra;
        return done(report(d, ap, extra));
    }

    static std::string rulesText(const gr::Grammar& g)
    {
        std::string t = g.id + " (" + g.name + "), order " + g.order + ":\n";
        for (const gr::Rule& r : g.rules) {
            t += "  " + r.name + ": " + r.label + (r.kind.empty() ? "" : " (" + r.kind + ")");
            for (const std::string& c : r.when) t += " when " + c;
            t += " -> " + r.op + " ->";
            for (const std::string& o : r.out) t += " " + o;
            t += "\n";
        }
        t += "  params:";
        for (const gr::Param& p : g.params) t += " " + p.name + "=" + p.value;
        return t;
    }
};

// ---------------------------------------------------------------- IceRay

struct IceSettings {
    double width = 600, height = 900, size = 120, bar = 8, frame = 22, depth = 0;
    long long seed = 1;
    int steps = 0;  // 0: all
};
IceSettings& iceSettings()
{
    static IceSettings s;
    return s;
}

class IceRayCommand : public Command {
public:
    const char* name() const override { return "IceRay"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        std::string msg;
        for (std::string w; words >> w;)
            if (!option(w)) msg = "Unknown option \"" + w + "\".";
        if (!m_why.empty()) msg = m_why;
        Prompt p = prompt();
        if (ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p, msg);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt(), m_why);
        if (in.kind == Input::Kind::Enter) return make(ctx, std::nullopt);
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p || !p->IsValid()) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return make(ctx, *p);
    }

private:
    IceSettings m_s = iceSettings();  // this run's options (a copy: two runs at once don't share them)
    std::string m_why;
    std::optional<ON_3dPoint> m_at;

    Prompt prompt() const
    {
        const IceSettings& s = m_s;
        Prompt p;
        p.text = tr("Lower left corner of the panel (Enter: the origin; a closed polyline selected first is cracked instead)");
        p.options = {{"Width", fmt(s.width)}, {"Height", fmt(s.height)}, {"Size", fmt(s.size)}, {"Seed", std::to_string(s.seed)},
                     {"BarWidth", fmt(s.bar)}, {"Frame", fmt(s.frame)}, {"Depth", fmt(s.depth)},
                     {"Steps", s.steps ? std::to_string(s.steps) : std::string("All")}};
        return p;
    }

    // A change is remembered for the next run.
    bool option(const std::string& text)
    {
        const bool r = optionOf(text);
        iceSettings() = m_s;
        return r;
    }

    bool optionOf(const std::string& text)
    {
        m_why.clear();
        auto [name, value] = splitOption(text);
        IceSettings& s = m_s;
        auto number = [&](double& field, double lo, double hi) {
            const auto n = parseNumber(value);
            if (!n || *n < lo || *n > hi) m_why = name + " must be a number from " + fmt(lo) + " to " + fmt(hi) + ".";
            else field = *n;
            return true;
        };
        if (isOption(name, "Width")) return number(s.width, 1e-6, 1e12);
        if (isOption(name, "Height")) return number(s.height, 1e-6, 1e12);
        if (isOption(name, "Size")) return number(s.size, 1e-6, 1e12);
        if (isOption(name, "BarWidth")) return number(s.bar, 0, 1e12);
        if (isOption(name, "Frame")) return number(s.frame, 0, 1e12);
        if (isOption(name, "Depth")) return number(s.depth, 0, 1e12);
        if (isOption(name, "Seed")) {
            double v = double(s.seed);
            number(v, -1e15, 1e15);
            s.seed = (long long)std::llround(v);
            return true;
        }
        if (isOption(name, "Steps")) {
            if (lowerOf(value) == "all" || value.empty()) return s.steps = 0, true;
            double v = 0;
            number(v, 0, 100000);
            s.steps = int(std::lround(v));
            return true;
        }
        if (isOption(name, "At")) {
            auto p = parsePoint(value, ON_xy_plane, std::nullopt);
            if (!p) return m_why = "At: a point x,y,z.", true;
            m_at = *p;
            return true;
        }
        return false;
    }

    // A closed polyline among the selection, in the plane's coordinates.
    std::optional<std::vector<gr::Vec2>> selectedBoundary(CommandContext& ctx, ON_Plane& plane) const
    {
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c || !c->IsClosed()) continue;
            ON_Plane own;
            if (!c->IsPlanar(&own, ctx.doc.absoluteTolerance())) continue;
            ON_SimpleArray<ON_3dPoint> pts;
            if (!c->IsPolyline(&pts) || pts.Count() < 4) continue;
            plane = ctx.cplane;
            if (std::fabs(own.zaxis * plane.zaxis) < 1 - 1e-9) plane = ON_Plane(own.origin, own.xaxis, own.yaxis);
            plane.origin = pts[0];
            plane.UpdateEquation();
            std::vector<gr::Vec2> v;
            for (int i = 0; i + 1 < pts.Count(); ++i) {
                double x, y;
                plane.ClosestPointTo(pts[i], &x, &y);
                v.push_back({x, y});
            }
            return v;
        }
        return std::nullopt;
    }

    Step make(CommandContext& ctx, std::optional<ON_3dPoint> point)
    {
        if (!m_why.empty()) return cont(prompt(), m_why);
        const IceSettings& st = m_s;
        ON_Plane plane = ctx.cplane;
        gr::Grammar g = *gr::findGrammar("ice-ray");
        std::string what = fmt(st.width) + " x " + fmt(st.height) + " panel";
        if (auto b = selectedBoundary(ctx, plane)) {
            g = gr::iceRayOn(*b);
            what = "closed polyline";
        } else {
            plane.origin = point ? *point : m_at ? *m_at : ctx.cplane.origin;
            plane.UpdateEquation();
        }
        std::string why;
        auto s = gr::begin(g, {{"W", fmt(st.width)}, {"H", fmt(st.height)}, {"size", fmt(st.size)}}, st.seed, &why);
        if (!s) return cont(prompt(), why);
        gr::DocDerivation d;
        d.state = std::move(*s);
        gr::run(d.state, st.steps);
        d.name = gr::nextDerivationName(ctx.doc, "IceRay");
        d.plane = plane;
        d.out.bar = st.bar, d.out.frame = st.frame, d.out.depth = st.depth;
        const gr::Applied ap = gr::applyDerivation(ctx.doc, d, "IceRay");
        if (!ap.ok) return cont(prompt(), ap.why);
        return {Step::State::Done, {},
                "Ice-ray lattice on a " + what + ": " + std::to_string(d.state.liveCount()) + " pieces, " + std::to_string(d.state.derivation.size()) +
                    " cracks; " + ap.summary + " (Grammar Name=" + d.name + " Undo / Step / Seed= to change it.)"};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Grammar", dn::GrammarCommand())
DN_COMMAND("IceRay", dn::IceRayCommand())
