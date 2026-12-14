// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61A (docs/commands/batch61_form_styles.md): the Form Style node (form.style) and Apply Form Style (form.apply),
// in the Form category. A form language is data (core/FormStyle.h): its name or JSON goes in, the whole language comes
// out as JSON text; Apply Form Style runs its operations on a shape with the move executor (core/FormMoves.h) and gives
// the result, each step's shape, what each step did, the gaps and how well the result fits the language's criteria.
#include <algorithm>
#include <map>

#include "core/FormMoves.h"
#include "core/FormStyle.h"
#include "core/StyleFit.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {
namespace kindlib {
namespace {

namespace fs = dn::style;

// The form languages to pick from (Port::choices): neutral, then by family, then this document's and the user's own.
std::vector<std::pair<std::string, std::string>> formChoices()
{
    std::vector<std::pair<std::string, std::string>> out;
    out.push_back({"neutral", "Neutral (as given)"});
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> byFamily;
    for (const std::string& id : fs::forms().libraryIds()) {
        if (id == "neutral") continue;
        const fs::Json* v = fs::forms().written(id);
        const fs::Json* about = v ? fs::layerOf(*v, "about") : nullptr;
        const std::string name = about ? about->str("name", id) : id, zh = about ? about->str("name_zh") : std::string();
        byFamily[about ? about->str("family", "other") : std::string("other")].push_back({id, zh.empty() || zh == name ? name : zh + "  " + name});
    }
    const std::pair<const char*, const char*> heads[] = {{"hard-surface", "## Hard surface"}, {"organic-hard-surface", "## Organic hard surface"},
                                                         {"sculpture", "## Sculpture"}, {"other", "## Other"}};
    for (const auto& [family, head] : heads) {
        const auto it = byFamily.find(family);
        if (it == byFamily.end()) continue;
        out.push_back({"", head});
        for (const auto& row : it->second) out.push_back(row);
    }
    std::vector<std::string> own = fs::forms().ownStyleIds(fs::Origin::Document);
    for (const std::string& id : fs::forms().ownStyleIds(fs::Origin::User)) own.push_back(id);
    if (!own.empty()) {
        out.push_back({"", "## My form languages"});
        for (const std::string& id : own) out.push_back({id, id});
    }
    return out;
}

[[maybe_unused]] const char* const kFormWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Form Style"),      QT_TRANSLATE_NOOP("DNURBS", "Apply Form Style"), QT_TRANSLATE_NOOP("DNURBS", "Form"),
    QT_TRANSLATE_NOOP("DNURBS", "Shape"),           QT_TRANSLATE_NOOP("DNURBS", "Params"),           QT_TRANSLATE_NOOP("DNURBS", "Steps"),
    QT_TRANSLATE_NOOP("DNURBS", "Result"),          QT_TRANSLATE_NOOP("DNURBS", "Report"),           QT_TRANSLATE_NOOP("DNURBS", "Gaps"),
    QT_TRANSLATE_NOOP("DNURBS", "Fit"),             QT_TRANSLATE_NOOP("DNURBS", "Criteria"),
    QT_TRANSLATE_NOOP("DNURBS", "Hard surface"),    QT_TRANSLATE_NOOP("DNURBS", "Organic hard surface"), QT_TRANSLATE_NOOP("DNURBS", "Sculpture"),
    QT_TRANSLATE_NOOP("DNURBS", "Other"),           QT_TRANSLATE_NOOP("DNURBS", "My form languages"), QT_TRANSLATE_NOOP("DNURBS", "Neutral (as given)"),
};

// The language a node is given: a name or JSON, mixed when asked.
bool languageOf(const std::string& name, const std::string& mixText, fs::Json& style, std::string& error)
{
    std::string why;
    if (!fs::forms().resolve(name, style, why)) return error = tr("Style: %1.", why), false;
    fs::Mix m;
    if (!fs::forms().readMix(mixText, m, why)) return error = why + ".", false;
    if (!m.parts.empty() || !m.layerFrom.empty()) {
        fs::Json mixed;
        if (!fs::forms().mix(style, m, mixed, why)) return error = why + ".", false;
        style = mixed;
    }
    return true;
}

NodeKind formStyleKind()
{
    NodeKind k = kind("form.style", "Form Style", "Form");
    k.inputs = {in("Style", Type::Text, text("neutral")), in("Mix", Type::Text, text(""))};
    k.inputs[0].choices = [] { return formChoices(); };
    k.outputs = {out("Style", Type::Text), out("Name", Type::Text), out("Summary", Type::Text), out("Steps", Type::Text), out("Criteria", Type::Text)};
    k.outputs[3].list = true;
    k.outputs[4].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        fs::Json style;
        if (!languageOf(words(a.in[0]), words(a.in[1]), style, error)) return false;
        a.out[0].push_back(Value::text(dn::json::write(style)));
        a.out[1].push_back(Value::text(fs::text(style, "about", "name", style.str("id"))));
        a.out[2].push_back(Value::text(fs::forms().oneLine(style)));
        if (const fs::Json* seq = fs::layerOf(style, "sequence"))
            if (const fs::Json* ops = seq->get("ops"); ops && ops->isArray())
                for (const fs::Json& o : ops->items) a.out[3].push_back(Value::text(fs::valueText(o)));
        if (const fs::Json* rec = fs::layerOf(style, "recognition"))
            if (const fs::Json* c = rec->get("criteria"); c && c->isArray())
                for (const fs::Json& x : c->items) a.out[4].push_back(Value::text(fs::valueText(x)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A form language as data (hard surface, organic hard surface, abstract sculpture): Style is a language's name (neutral, restrained-industrial, pierced-mass ...; describe_style kind=form and find_styles kind=form list them) or one written as JSON (the format: describe_style kind=form name=schema); Mix mixes languages by weight (\"pierced-mass 0.3\") or takes a layer whole from one (\"; sequence=restrained-industrial\"). Style out is the whole language as JSON: wire it into Apply Form Style. Steps lists its operations in order, Criteria its recognition criteria"));
    return k;
}

NodeKind formApplyKind()
{
    NodeKind k = kind("form.apply", "Apply Form Style", "Form");
    k.inputs = {in("Shape", Type::Geometry), in("Style", Type::Text, text("neutral")), in("Params", Type::Text, text("")), in("Steps", Type::Integer, integer(-1))};
    k.inputs[1].choices = [] { return formChoices(); };
    k.outputs = {out("Result", Type::Geometry), out("Steps", Type::Geometry), out("Report", Type::Text), out("Gaps", Type::Text), out("Fit", Type::Text)};
    k.outputs[1].list = true;
    k.outputs[2].list = true;
    k.outputs[3].list = true;
    k.mainThread = true;  // runs commands in scratch documents
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("Shape: give a solid (a box, a cylinder, a closed polysurface)."), false;
        fs::Json style;
        if (!languageOf(words(a.in[1]), "", style, error)) return false;
        fs::Json params;
        if (const std::string p = words(a.in[2]); !p.empty()) {
            std::string err;
            const auto v = dn::json::parse(p, &err);
            if (!v || !v->isObject()) return error = tr("Params: a JSON group {\"2\": {\"size\": 0.2}} (%1).", err.empty() ? std::string("not a group") : err), false;
            params = *v;
        }
        dn::json::Value ops;
        std::string why;
        if (!dn::form::opsOf(style, params, ops, why)) return error = why + ".", false;
        dn::form::RunOptions o;
        o.tol = tolerance(a.ctx);
        if (a.ctx.model) o.units = a.ctx.model->units();
        o.upTo = int(integerOf(a.in[3]));
        const dn::form::MovesRun run = dn::form::runMoves(*g, ops, style, o);
        if (!run.error.empty()) return error = run.error + ".", false;
        a.out[0].push_back(Value::geometry(run.result));
        for (const auto& st : run.steps) {
            if (st.geometry) a.out[1].push_back(Value::geometry(st.geometry));
            a.out[2].push_back(Value::text(std::to_string(st.index) + ". " + st.op + ": " + st.status + (st.summary.empty() ? "" : " - " + st.summary) +
                                           (st.why.empty() ? "" : " (" + st.why + ")")));
        }
        for (const auto& gp : run.gaps.items) a.out[3].push_back(Value::text("step " + std::to_string(int(gp.num("step"))) + " " + gp.str("op") + ": " + gp.str("missing")));
        const dn::form::FitResult fit = dn::form::styleFit(*run.result, style, o.tol);
        a.out[4].push_back(Value::text(fit.text()));
        if (!run.gaps.items.empty()) a.warnings.push_back(tr("%1 step(s) could not be made: see Gaps.", std::to_string(run.gaps.items.size())));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Applies a form language to a shape: its operations (sequence.ops) one by one with the existing commands (fillets in tiers, split lines, recessed panels, holes through, cuts, twists ...), each on the shape the steps before it left. Result is the last shape, Steps each step's shape, Report what each step did (done, skipped, a gap or failed, and why), Gaps what could not be made and what is missing, Fit how the result meets the language's recognition criteria (check style_fit). Params changes steps by number or name ({\"2\": {\"size\": 0.2}}); Steps stops after that many (-1: all). Sizes are shares of the shape's own size"));
    return k;
}

[[maybe_unused]] const bool kFormAdded = addKindSource([] { return std::vector<NodeKind>{formStyleKind(), formApplyKind()}; });

}  // namespace
}  // namespace kindlib
}  // namespace dn::nodes
