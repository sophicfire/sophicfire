// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61A (docs/commands/batch61_form_styles.md): the FormStyle command. A selected solid is made again in a form
// language (data/form_styles): its operations run one by one with the existing commands (core/FormMoves.h), each its
// own undo step; the result is a new object (the shape is hidden) that remembers how it was made, so running FormStyle
// on it again with other settings makes it again from the hidden shape.
//   FormStyle Style=restrained-industrial      the selected solid (or select it, Enter)
//   FormStyle Style=pierced-mass Steps=2       only the first 2 operations (to see the process)
//   FormStyle Params={"2":{"size":0.2}}         a step's settings changed (by number or name), on a result: made again
//   FormStyle Mix=pierced-mass:0.3             a mix (language:weight, comma separated; ;layer=language)
//   FormStyle List                             the languages
//   FormStyle Describe=pierced-mass            a language's every layer (Describe=moves: the operations; =criteria: the measures)
//   FormStyle Fit                              how the selected object meets the language's recognition criteria
//   Shape=Hide (default) / Keep                what becomes of the shape
#include <algorithm>
#include <cctype>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/FormMoves.h"
#include "core/FormStyle.h"
#include "core/StyleFit.h"

namespace dn {

namespace {

namespace fs = dn::style;

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string& rememberedLanguage()
{
    static std::string s = "restrained-industrial";
    return s;
}

class FormStyleCommand : public Command {
public:
    const char* name() const override { return "FormStyle"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_style = rememberedLanguage();
        std::string said;
        std::istringstream is(args);
        std::string w;
        while (is >> w) {
            const Step s = option(ctx, w, said);
            if (s.state != Step::State::Continue) return s;
        }
        if (m_listedOnly) return {Step::State::Done, {}, said};
        // A typed option it could not take (an unknown language, a bad Steps=) waits rather than running with the old one.
        if (said.find("FormStyle: ") != std::string::npos) return cont(said);
        if (!selectedShapes(ctx).empty() && !ctx.optionsWaiting) return make(ctx, said);
        return cont(said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            const Step s = option(ctx, in.text, said);
            if (s.state != Step::State::Continue) return s;
            if (m_listedOnly) return {Step::State::Done, {}, said};
            return cont(said);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_listedOnly) return {Step::State::Done, {}, {}};
            if (selectedShapes(ctx).empty()) {
                if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
                return cont("Select a solid: a closed polysurface (a box, a cylinder, a pipe ...) or a SubD base.");
            }
            return make(ctx, {});
        }
        return cont({});
    }

private:
    std::string m_style, m_mix, m_params;
    int m_steps = -1;
    bool m_styleTyped = false, m_paramsTyped = false, m_stepsTyped = false, m_mixTyped = false;
    bool m_hide = true, m_listedOnly = false, m_fit = false;

    Prompt prompt() const
    {
        Prompt p;
        p.text = "Select a solid to make in the form language. Press Enter when done";
        p.selectObjects = true;
        p.enterAfterOptions = true;
        p.options = {{"Style", m_style}, {"Mix", m_mix},     {"Steps", m_steps < 0 ? std::string("All") : std::to_string(m_steps)},
                     {"Params", m_params}, {"Shape", m_hide ? "Hide" : "Keep"}, {"List", ""}, {"Describe", ""}, {"Fit", ""}};
        return p;
    }
    Step cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    std::vector<ObjectId> selectedShapes(const CommandContext& ctx) const
    {
        std::vector<ObjectId> out;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const ON_Geometry* g = o ? o->geometry.get() : nullptr;
            if (ON_Brep::Cast(g) || ON_Extrusion::Cast(g) || ON_SubD::Cast(g)) out.push_back(id);  // card FORMUSE: a SubD base too
        }
        return out;
    }

    Step option(CommandContext& ctx, const std::string& text, std::string& said)
    {
        const size_t eq = text.find('=');
        const std::string key = lowerOf(eq == std::string::npos ? text : text.substr(0, eq)), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        if (key == "list") {
            said += "Form languages (FormStyle Style=ID; FormStyle Describe=ID for one):";
            for (const std::string& id : fs::forms().allIds()) {
                fs::Json s;
                std::string why;
                if (fs::forms().resolve(id, s, why)) said += "\n  " + fs::forms().oneLine(s);
            }
            m_listedOnly = true;
            return cont(said);
        }
        if (key == "describe") {
            const std::string v = lowerOf(value);
            if (v == "moves") said += form::movesText();
            else if (v == "criteria") said += form::criteriaText();
            else {
                fs::Json s;
                std::string why;
                if (!fs::forms().resolve(value.empty() ? m_style : value, s, why)) {
                    said += "FormStyle: " + why + ".";
                    return cont(said);
                }
                said += fs::describeForm(s);
            }
            m_listedOnly = true;
            return cont(said);
        }
        if (key == "fit") {
            m_fit = true;
            return selectedShapes(ctx).empty() || ctx.optionsWaiting ? cont(said) : fitOnly(ctx, said);
        }
        if (key == "style") {
            fs::Json s;
            std::string why;
            if (!fs::forms().resolve(value, s, why)) {
                said += "FormStyle: " + why + ".";
                return cont(said);
            }
            m_style = value;
            m_styleTyped = true;
            rememberedLanguage() = value;
            m_listedOnly = false;
            return cont(said);
        }
        if (key == "mix") {
            fs::Mix m;
            std::string why;
            if (!fs::forms().readMix(value, m, why)) {
                said += "FormStyle: " + why + ".";
                return cont(said);
            }
            m_mix = value;
            m_mixTyped = true;
            return cont(said);
        }
        if (key == "steps") {
            const std::string v = lowerOf(value);
            if (v.empty() || v == "all" || v == "yes" || v == "-1") m_steps = -1;
            else {
                char* end = nullptr;
                const long n = std::strtol(v.c_str(), &end, 10);
                if (!end || *end || n < 0) {
                    said += "FormStyle: Steps is a number of steps (0 or more) or All.";
                    return cont(said);
                }
                m_steps = int(n);
            }
            m_stepsTyped = true;
            return cont(said);
        }
        if (key == "params") {
            if (!value.empty()) {
                std::string err;
                const auto v = json::parse(value, &err);
                if (!v || !v->isObject()) {
                    said += "FormStyle: Params is a JSON group {\"2\":{\"size\":0.2}} without spaces (" + (err.empty() ? std::string("not a group") : err) + ").";
                    return cont(said);
                }
            }
            m_params = value;
            m_paramsTyped = true;
            return cont(said);
        }
        if (key == "shape") {
            const std::string v = lowerOf(value);
            if (v == "hide" || v == "keep") m_hide = v == "hide";
            else said += "FormStyle: Shape is Hide or Keep.";
            return cont(said);
        }
        said += "FormStyle: unknown input \"" + text + "\" (Style=, Mix=, Steps=, Params=, Shape=Hide|Keep, List, Describe=, Fit).";
        return cont(said);
    }

    bool language(fs::Json& style, const std::string& name, const std::string& mixText, std::string& why) const
    {
        if (!fs::forms().resolve(name, style, why)) return false;
        if (!mixText.empty()) {
            fs::Mix m;
            fs::Json mixed;
            if (!fs::forms().readMix(mixText, m, why) || !fs::forms().mix(style, m, mixed, why)) return false;
            style = mixed;
        }
        return true;
    }

    Step fitOnly(CommandContext& ctx, std::string said)
    {
        const ObjectId id = selectedShapes(ctx).front();
        form::RunRecord rec;
        const bool isResult = form::runRecordOf(ctx.doc, id, rec);
        fs::Json style;
        std::string why;
        if (!language(style, m_styleTyped || !isResult ? m_style : rec.style, m_mixTyped || !isResult ? m_mix : rec.mix, why))
            return {Step::State::Done, {}, said + "FormStyle: " + why + "."};
        const Object* o = ctx.doc.find(id);
        return {Step::State::Done, {}, said + form::styleFit(*o->geometry, style, ctx.doc.absoluteTolerance()).text()};
    }

    Step make(CommandContext& ctx, std::string said)
    {
        if (m_fit) return fitOnly(ctx, said);
        const ObjectId id = selectedShapes(ctx).front();
        // A result of an earlier run: its own settings unless new ones are typed.
        form::RunRecord rec;
        const bool rerun = form::runRecordOf(ctx.doc, id, rec);
        const std::string styleName = rerun && !m_styleTyped ? rec.style : m_style;
        const std::string mixText = rerun && !m_mixTyped ? rec.mix : m_mix;
        fs::Json style;
        std::string why;
        if (!language(style, styleName, mixText, why)) return cont(said + "FormStyle: " + why + ".");
        form::ApplyOptions o;
        o.styleText = styleName;
        o.mixText = mixText;
        o.keepSource = !m_hide;
        o.run.tol = ctx.doc.absoluteTolerance();
        o.run.units = ctx.doc.units();
        o.run.upTo = rerun && !m_stepsTyped ? rec.steps : m_steps;
        o.run.params = rec.params;
        if (!rerun || m_paramsTyped) {
            o.run.params = json::Value::object();
            if (!m_params.empty())
                if (const auto v = json::parse(m_params)) o.run.params = *v;
        }
        const form::ApplyResult r = form::applyToDocument(ctx.doc, id, style, o);
        if (!r.why.empty()) return cont(said + "FormStyle: " + r.why + ".");
        std::string msg = said + "FormStyle " + fs::text(style, "about", "name", style.str("id")) + (rerun ? " (made again from its shape)" : "") + ": " +
                          std::to_string(r.run.done()) + " of " + std::to_string(r.run.steps.size()) + " steps done, " + std::to_string(r.undoSteps) +
                          " undo steps (each operation its own); the result is object " + std::to_string(r.result) +
                          (rerun ? "." : m_hide ? ", the shape is hidden." : ".") + "\n" + r.run.report(false);
        msg += form::styleFit(*ctx.doc.find(r.result)->geometry, style, ctx.doc.absoluteTolerance()).text();
        msg += r.baseText;  // card FORMUSE: on a base, its likeness and loops kept
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("FormStyle", dn::FormStyleCommand())
