// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49A (docs/commands/arch_styles.md): the Architectural Style node (arch.style, Architecture category) and the
// Style input it feeds into Building Rules, Roof and Tiles (StyleInput.h). A style is data (core/arch/ArchStyle.h): its
// name or its JSON goes in, the whole style (parents laid under it, mixed when asked) comes out as JSON text.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <mutex>
#include <set>

#include "core/Tr.h"
#include "core/Wfc.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStrength.h"  // card 65F
#include "core/nodes/InputSections.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/StyleInput.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {

namespace {

namespace st = dn::arch::style;

struct Scope {
    const dn::json::Value* style = nullptr;
    std::set<std::string> byHand;
    Scope* prev = nullptr;
};
thread_local Scope* tScope = nullptr;

struct Enter {
    Scope s;
    explicit Enter() { s.prev = tScope, tScope = &s; }
    ~Enter() { tScope = s.prev; }
};

// The styles to pick from for a Style input (Port::choices): headings, then each style's id with its names in both
// languages, the styles and movements first, then the architects (card 49E), then the user's and the document's own.
std::vector<std::pair<std::string, std::string>> styleChoices(bool withNone)
{
    struct Row {
        std::string id, label, name;  // sorted by the English name (byte order of Chinese text is no order)
    };
    static std::once_flag once;
    static std::vector<Row> styles, architects;
    std::call_once(once, [] {
        for (const std::string& id : st::libraryIds()) {
            if (id == "neutral") continue;
            const auto v = dn::json::parse(st::libraryText(id));
            if (!v || !v->isObject()) continue;
            const dn::json::Value* about = v->get("about");
            const std::string name = about ? about->str("name", id) : id, zh = about ? about->str("name_zh") : std::string();
            Row r{id, zh.empty() || zh == name ? name : zh + "  " + name, name};
            (v->str("_note").find("49E architect") != std::string::npos ? architects : styles).push_back(r);
        }
        const auto byLabel = [](const Row& a, const Row& b) { return a.name < b.name; };
        std::sort(styles.begin(), styles.end(), byLabel);
        std::sort(architects.begin(), architects.end(), byLabel);
    });
    std::vector<std::pair<std::string, std::string>> out;
    if (withNone) out.push_back({"", "(no style)"});
    out.push_back({"neutral", "Neutral (by function)"});
    out.push_back({"", "## Styles and movements"});
    for (const Row& r : styles) out.push_back({r.id, r.label});
    out.push_back({"", "## Architects"});
    for (const Row& r : architects) out.push_back({r.id, r.label});
    std::vector<std::string> own = st::ownStyleIds(st::Origin::Document);
    for (const std::string& id : st::ownStyleIds(st::Origin::User)) own.push_back(id);
    if (!own.empty()) {
        out.push_back({"", "## My styles"});
        for (const std::string& id : own) {
            const auto v = dn::json::parse(st::ownStyleText(id));
            const dn::json::Value* about = v && v->isObject() ? v->get("about") : nullptr;
            out.push_back({id, about ? about->str("name", id) : id});
        }
    }
    return out;
}

}  // namespace

const dn::json::Value* styleNow() { return tScope ? tScope->style : nullptr; }
bool styleSetByHand(const std::string& input) { return tScope && tScope->byHand.count(input) > 0; }

void withStyleInput(NodeKind& k)
{
    if (k.inputIndex("Style") < 0) k.inputs.push_back(kindlib::maybe(kindlib::in("Style", Type::Text, kindlib::text(""))));  // may stay empty: no style
    k.inputs[size_t(k.inputIndex("Style"))].choices = [] { return styleChoices(true); };
    // A kind whose inputs stand under section titles (Building Rules) gets one more: Style.
    if (InputSections secs = inputSections(k.key); !secs.empty() && secs.back().first != "Style") {
        secs.push_back({"Style", "Style"});
        setInputSections(k.key, secs);
    }
    const size_t si = size_t(k.inputIndex("Style"));
    const auto run = k.run;
    const std::vector<Port> ports = k.inputs;
    k.run = [run, si, ports](RunArgs& a, std::string& error) {
        const std::string text = si < a.in.size() ? kindlib::words(a.in[si]) : std::string();
        if (text.empty()) return run(a, error);
        Enter scope;
        dn::json::Value style;
        std::string why;
        if (!st::resolve(text, style, why)) return error = tr("Style: %1.", why), false;
        scope.s.style = &style;
        // Inputs set by hand: typed on the node, or linked with something other than the default.
        for (size_t i = 0; i < ports.size() && i < a.in.size(); ++i) {
            if (i == si) continue;
            const Port& p = ports[i];
            bool set = a.node.values.count(p.name) > 0;
            if (!set && a.in[i].size() == p.defaults.size()) {
                for (size_t j = 0; j < p.defaults.size() && !set; ++j)
                    if (a.in[i][j].asGeometry() || toText(a.in[i][j]) != toText(p.defaults[j])) set = true;
            } else if (!set && !p.defaults.empty()) {
                set = true;
            }
            if (set) scope.s.byHand.insert(p.name);
        }
        return run(a, error);
    };
}

void styleFacadeTiles(const dn::json::Value& style, dn::wfc::Rules& rules, double& width, double& height)
{
    if (!styleSetByHand("Width")) width = st::number(style, "proportion", "bay", width);
    if (!styleSetByHand("Height")) height = st::number(style, "proportion", "typical_height", height);
    std::string w = st::text(style, "composition", "window");
    for (char& c : w) c = char(std::tolower(static_cast<unsigned char>(c)));
    const std::string balconies = st::text(style, "elements", "balconies");
    const double wwr = st::number(style, "composition", "window_ratio", 0.35);
    for (auto& t : rules.tiles) {
        double k = 1;
        if (w == "ribbon") k = t.name.rfind("ribbon", 0) == 0 ? 12 : t.name == "window" || t.name == "french_window" ? 0.15 : 1;
        else if (w == "french" || w == "curtain" || w == "lattice") k = t.name == "french_window" ? 5 : t.name == "window" ? 0.4 : 1;
        else if (w == "punched") k = t.name.rfind("ribbon", 0) == 0 ? 0.05 : 1;
        if (balconies == "none" && t.name.rfind("balcony", 0) == 0) k *= 0.02;
        if (t.name == "pier") k *= wwr < 0.3 ? 2.0 : wwr > 0.5 ? 0.4 : 1.0;
        t.weight *= k;
    }
}

namespace kindlib {
namespace {

[[maybe_unused]] const char* const kStyleWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Architectural Style"), QT_TRANSLATE_NOOP("DNURBS", "Style"), QT_TRANSLATE_NOOP("DNURBS", "Mix"),
    QT_TRANSLATE_NOOP("DNURBS", "Work"),                 QT_TRANSLATE_NOOP("DNURBS", "Name"),  QT_TRANSLATE_NOOP("DNURBS", "Summary"),
    QT_TRANSLATE_NOOP("DNURBS", "Layers"), QT_TRANSLATE_NOOP("DNURBS", "Strength"), QT_TRANSLATE_NOOP("DNURBS", "(no work)"),
    // styleChoices: the list's headings and first rows (the editor translates them)
    QT_TRANSLATE_NOOP("DNURBS", "Styles and movements"), QT_TRANSLATE_NOOP("DNURBS", "Architects"),
    QT_TRANSLATE_NOOP("DNURBS", "My styles"), QT_TRANSLATE_NOOP("DNURBS", "(no style)"),
    QT_TRANSLATE_NOOP("DNURBS", "Neutral (by function)"),
};

NodeKind styleKind()
{
    NodeKind k = kind("arch.style", "Architectural Style", "Architecture");
    k.inputs = {in("Style", Type::Text, text("neutral")), in("Mix", Type::Text, text("")), in("Work", Type::Text, text(""))};
    k.inputs[0].choices = [] { return styleChoices(false); };
    // Card 65F: Work lists the works of the style on Style (as it is now on the node, or what its link brings).
    k.inputs[2].choicesFrom = [](const Port::InputText& inputText) {
        std::vector<std::pair<std::string, std::string>> out{{"", "(no work)"}};
        for (const std::string& w : st::worksOf(inputText("Style"))) out.push_back({w, w});
        return out;
    };
    // Card 65F (after Work: old graphs keep their wires): the style at a strength, 0-100 % (ArchStrength.h).
    k.inputs.push_back(in("Strength", Type::Number, num(100)));
    k.outputs = {out("Style", Type::Text), out("Name", Type::Text), out("Summary", Type::Text), out("Layers", Type::Text)};
    k.outputs[3].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const std::string name = words(a.in[0]), mixText = words(a.in[1]), work = words(a.in[2]);
        const double strength = a.in.size() > 3 ? number(a.in[3]) : 100;
        if (!std::isfinite(strength) || strength < 0 || strength > 100) return error = tr("Strength is 0 to 100 (%)."), false;
        dn::json::Value style;
        std::string why;
        if (!st::resolve(name, style, why)) return error = tr("Style: %1.", why), false;
        st::Mix m;
        if (!st::readMix(mixText, m, why)) return error = why + ".", false;
        if (!m.parts.empty() || !m.layerFrom.empty()) {
            dn::json::Value mixed;
            // The Style input is the base: it keeps what the Mix weights leave of 1 ("modernist 0.3": 70 % of it).
            if (!st::mix(style, m, mixed, why)) return error = why + ".", false;
            style = mixed;
        }
        if (!work.empty()) {
            // A representative work: its own features laid over the style (about.works[].overrides). Card 49E: with
            // no style named (or the default), the work finds its style: the architect's (or the period's) that lists it.
            std::string names;
            bool found = st::applyWork(style, work, names);
            if (!found && (name.empty() || name == "neutral") && m.parts.empty() && m.layerFrom.empty())
                if (const auto ids = st::stylesWithWork(work); !ids.empty() && st::resolve(ids.front(), style, why))
                    found = st::applyWork(style, work, names);
            if (!found) return error = tr("Work: the style has no work \"%1\" (it has: %2).", work, names.empty() ? std::string("none") : names), false;
        }
        if (strength < 99.95) style = st::atStrength(style, strength / 100);  // card 65F
        a.out[0].push_back(Value::text(dn::json::write(style)));
        a.out[1].push_back(Value::text(st::text(style, "about", "name", style.str("id"))));
        a.out[2].push_back(Value::text(st::oneLine(style)));
        for (const auto& [layer, zh] : st::layers())
            if (const auto* g = style.get(layer); g && g->isObject() && !g->fields.empty()) a.out[3].push_back(Value::text(layer));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "An architectural style as data: Style is a style's name (neutral, classical, beaux-arts, modernist, chinese-courtyard ...; describe_style and find_styles list them) or a style written as JSON (the format: describe_style name=schema); Mix mixes styles by weight (\"classical 0.7, modernist 0.3\") or takes a layer whole from one (\"; roof=chinese-courtyard\"); Work lays one representative work's features over it (its list follows the style on Style); Strength (0-100 %) uses the style at that share: its numbers toward Building Rules' plain ones and fewer of its features. Style out is the whole style as JSON: wire it into the Style input of Building Rules, Roof or Tiles, where it gives their defaults (what is set on those nodes still wins). Lengths in metres"));
    return k;
}

[[maybe_unused]] const bool kStyleAdded = addKindSource([] { return std::vector<NodeKind>{styleKind()}; });

}  // namespace
}  // namespace kindlib

}  // namespace dn::nodes
