// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65F: a style at a strength, its works, a style composed as the window composes it (ArchStrength.h).
#include "core/arch/ArchStrength.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <mutex>

#include "core/arch/ArchStyleOwn.h"

namespace dn::arch::style {

namespace {

// Building Rules' plain values (45C's defaults for homes): what a number moves toward as the strength goes down.
struct Plain {
    const char* layer;
    const char* field;
    double value;
    bool integer;
};
const Plain kPlain[] = {
    {"proportion", "ground_height", 3.6, false}, {"proportion", "typical_height", 3.0, false}, {"proportion", "top_height", 3.0, false},
    {"proportion", "bay", 3.6, false},           {"proportion", "wall", 0.3, false},           {"proportion", "slab", 0.3, false},
    {"composition", "window_ratio", 0.35, false}, {"composition", "sill", 0.9, false},         {"composition", "base_projection", 0, false},
    {"composition", "cornice", 0, false},        {"composition", "cornice_height", 0.7, false}, {"composition", "base_storeys", 0, true},
    {"composition", "base_height", 0, false},    {"composition", "attic_storeys", 0, true},    {"composition", "curtain_fins", 0, false},
    {"elements", "balcony_depth", 1.5, false},   {"elements", "canopy", 2.0, false},           {"elements", "colonnade_depth", 2.0, false},
    {"elements", "column", 0.5, false},          {"roof", "pitch", 30, false},                 {"roof", "overhang", 0.5, false},
    {"roof", "fascia", 0.2, false},              {"roof", "parapet", 1.1, false},              {"site", "plinth_height", 0, false},
    {"site", "plinth_margin", 1.5, false},
};

// The switches a style may write: the feature is the field (left out when it no longer applies).
struct Switch {
    const char* layer;
    const char* field;
};
const Switch kSwitches[] = {
    {"composition", "tripartite"}, {"composition", "string_course"}, {"elements", "colonnade"},   {"composition", "symmetry"},
    {"composition", "entrance"},   {"composition", "vertical_align"}, {"composition", "ends"},      {"composition", "corners"},
    {"site", "grounding"},         {"composition", "base_window"},    {"composition", "attic_window"}, {"proportion", "window_shape"},
    {"proportion", "bay_rule"},
};

// Card 65F's moves: each one feature (its words and its numbers together).
struct Move {
    const char* layer;
    const char* field;
    std::vector<const char*> with;
};
const std::vector<Move>& moves()
{
    static const std::vector<Move> v = {
        {"composition", "entry", {"entry_width", "entry_depth", "entry_reach"}},
        {"massing", "ground", {"ground_depth"}},
        {"massing", "top", {"top_depth", "top_storeys"}},
        {"massing", "section", {"section_storeys", "section_share"}},
        {"roof", "edge", {"edge_depth"}},
        {"plan", "group", {"group_secondary", "group_links", "group_enclosure", "group_wall"}},
    };
    return v;
}

Json* layerIn(Json& style, const char* layer)
{
    for (auto& [k, v] : style.fields)
        if (k == layer) return v.isObject() ? &v : nullptr;
    return nullptr;
}

Json* fieldIn(Json& style, const char* layer, const char* field)
{
    Json* l = layerIn(style, layer);
    if (!l) return nullptr;
    for (auto& [k, v] : l->fields)
        if (k == field) return &v;
    return nullptr;
}

void erase(Json& style, const char* layer, const char* field)
{
    if (Json* l = layerIn(style, layer)) l->fields.erase(std::remove_if(l->fields.begin(), l->fields.end(), [&](const auto& f) { return f.first == field; }), l->fields.end());
}

std::vector<std::pair<std::string, StrengthHook>>& hooks()
{
    static std::vector<std::pair<std::string, StrengthHook>> h;
    return h;
}
std::mutex& hooksLock()
{
    static std::mutex m;
    return m;
}

std::string slug(const std::string& name)
{
    std::string out;
    bool dash = false;
    for (unsigned char c : name) {
        if (std::isalnum(c) && c < 128) {
            if (dash && !out.empty()) out += '-';
            out += char(std::tolower(c));
            dash = false;
        } else {
            dash = true;
        }
    }
    return out;
}

}  // namespace

size_t featuresAt(size_t n, double s)
{
    if (n == 0 || !(s > 0)) return 0;
    if (s >= 1) return n;
    return std::clamp<size_t>(size_t(std::lround(double(n) * s)), 1, n);
}

void addStrengthHook(const std::string& name, StrengthHook hook)
{
    std::lock_guard<std::mutex> g(hooksLock());
    for (auto& [n, h] : hooks())
        if (n == name) {
            h = std::move(hook);
            return;
        }
    hooks().push_back({name, std::move(hook)});
}

Json atStrength(const Json& styleIn, double s)
{
    if (!(s < 1)) return styleIn;
    s = std::max(0.0, std::isfinite(s) ? s : 1.0);
    Json style = styleIn;
    // Numbers toward the plain values.
    for (const Plain& p : kPlain)
        if (Json* v = fieldIn(style, p.layer, p.field); v && v->isNumber()) {
            double x = p.value + s * (v->n - p.value);
            if (p.integer) x = std::round(x);
            v->n = x;
        }
    // The features, most telling first: the form, the mass operations, the moves, the components, the switches.
    struct Feature {
        std::function<void()> drop;
    };
    std::vector<Feature> fs;
    if (fieldIn(style, "massing", "form")) fs.push_back({[&style] { erase(style, "massing", "form"); }});
    if (Json* ops = fieldIn(style, "massing", "ops"); ops && ops->isArray()) {
        const size_t n = ops->items.size();
        for (size_t i = 0; i < n; ++i)
            fs.push_back({[&style, i] {
                if (Json* o = fieldIn(style, "massing", "ops"); o && o->isArray() && i < o->items.size()) o->items[i] = Json();  // emptied; removed after
            }});
    }
    for (const Move& mv : moves())
        if (fieldIn(style, mv.layer, mv.field)) {
            const Move* p = &mv;
            fs.push_back({[&style, p] {
                erase(style, p->layer, p->field);
                for (const char* w : p->with) erase(style, p->layer, w);
            }});
        }
    if (Json* list = fieldIn(style, "elements", "list"); list && list->isArray()) {
        const size_t n = list->items.size();
        for (size_t i = 0; i < n; ++i)
            fs.push_back({[&style, i] {
                if (Json* l = fieldIn(style, "elements", "list"); l && l->isArray() && i < l->items.size()) l->items[i] = Json();
            }});
    }
    for (const Switch& sw : kSwitches)
        if (fieldIn(style, sw.layer, sw.field)) {
            const Switch* p = &sw;
            fs.push_back({[&style, p] { erase(style, p->layer, p->field); }});
        }
    const size_t keep = featuresAt(fs.size(), s);
    for (size_t i = keep; i < fs.size(); ++i) fs[i].drop();
    // Lists: the emptied items taken out.
    for (const auto& [layer, field] : {std::pair<const char*, const char*>{"massing", "ops"}, {"elements", "list"}})
        if (Json* l = fieldIn(style, layer, field); l && l->isArray()) {
            l->items.erase(std::remove_if(l->items.begin(), l->items.end(), [](const Json& x) { return x.isNull(); }), l->items.end());
            if (l->items.empty()) erase(style, layer, field);
        }
    // The form's own numbers, when it stays: its sways and twists by the strength.
    if (Json* f = fieldIn(style, "massing", "form"); f && f->isObject())
        for (auto& [k, v] : f->fields)
            if (v.isNumber() && (k == "swell" || k == "sway" || k == "twist" || k == "amount" || k == "fold" || k == "billow")) v.n *= s;
    // What makes it read as itself at all: under a quarter, the window type, the facade and the roof type go too.
    if (s < 0.25) {
        erase(style, "composition", "window");
        erase(style, "composition", "facade");
        erase(style, "roof", "type");
    }
    // Card 65B's signature moves (moves.ops, in the order they run): the first featuresAt(n, s) are kept.
    if (Json* ops = fieldIn(style, "moves", "ops"); ops && ops->isArray()) {
        const size_t keep = featuresAt(ops->items.size(), s);
        if (keep < ops->items.size()) ops->items.resize(keep);
    }
    std::vector<std::pair<std::string, StrengthHook>> hs;
    {
        std::lock_guard<std::mutex> g(hooksLock());
        hs = hooks();
    }
    for (const auto& [name, h] : hs)
        if (h) h(style, s);
    style.set("_strength", Json::number(s));
    return style;
}

std::vector<std::string> worksOf(const Json& style)
{
    std::vector<std::string> out;
    const Json* about = style.get("about");
    const Json* works = about ? about->get("works") : nullptr;
    if (works && works->isArray())
        for (const Json& w : works->items)
            if (const std::string n = w.str("name"); !n.empty()) out.push_back(n);
    return out;
}

std::vector<std::string> worksOf(const std::string& nameOrId)
{
    Json s;
    std::string why;
    if (nameOrId.empty() || !resolve(nameOrId, s, why)) return {};
    return worksOf(s);
}

bool compose(const Composed& c, Json& out, std::string& why, bool* tuned)
{
    if (!resolve(c.style, out, why)) return false;
    bool changed = false;
    // The work first (it is the picked style's), then the mix, then the strength.
    if (!c.work.empty()) {
        std::string names;
        if (!applyWork(out, c.work, names)) {
            why = "the style has no work \"" + c.work + "\" (it has: " + (names.empty() ? std::string("none") : names) + ")";
            return false;
        }
        changed = true;
    }
    if (!c.with.empty() && c.weight > 0) {
        Mix m;
        m.parts.push_back({c.with, std::min(1.0, c.weight)});
        Json mixed;
        if (!mix(out, m, mixed, why)) return false;
        // The name stays the picked style's (the mix is said in the note).
        if (const Json* a = out.get("about")) {
            Json about = mixed.get("about") && mixed.get("about")->isObject() ? *mixed.get("about") : Json::object();
            for (const char* k : {"name", "name_zh", "works"})
                if (const Json* v = a->get(k)) about.set(k, *v);
            mixed.set("about", about);
        }
        mixed.set("id", Json::string(out.str("id")));
        mixed.set("_mix", Json::string(c.with + " " + std::to_string(int(std::lround(c.weight * 100))) + "%"));
        out = mixed;
        changed = true;
    }
    if (c.strength < 0.999) {
        out = atStrength(out, std::clamp(c.strength, 0.0, 1.0));
        changed = true;
    }
    if (tuned) *tuned = changed;
    return true;
}

std::string composedOptions(const Composed& c)
{
    std::string s = "Style=" + c.style;
    if (!c.with.empty() && c.weight > 0) s += " Mix=" + c.with + ":" + std::to_string(int(std::lround(c.weight * 100)) / 100.0).substr(0, 4);
    if (!c.work.empty()) {
        std::string w = c.work;
        std::replace(w.begin(), w.end(), ' ', '_');
        s += " Work=" + w;
    }
    if (c.strength < 0.999) s += " Strength=" + std::to_string(int(std::lround(std::clamp(c.strength, 0.0, 1.0) * 100)));
    return s;
}

bool asOwnStyle(const Json& composed, const std::string& name, Json& out, std::string& why)
{
    std::string id = slug(name);
    if (id.empty()) id = "my-" + slug(composed.str("id", "style"));
    if (id.empty() || id == "my-") id = "my-style";
    // A library id cannot be taken: "my-" in front.
    for (const std::string& lib : libraryIds())
        if (lib == id) {
            id = "my-" + id;
            break;
        }
    out = Json::object();
    out.set("id", Json::string(id));
    for (const auto& [k, v] : composed.fields) {
        if (k == "id" || k == "parent" || (!k.empty() && k[0] == '_')) continue;
        out.set(k, v);
    }
    Json about = out.get("about") && out.get("about")->isObject() ? *out.get("about") : Json::object();
    about.set("name", Json::string(name.empty() ? id : name));
    about.set("name_zh", Json::string(name.empty() ? id : name));
    out.set("about", about);
    std::string note = "Card 65F: saved from the style window (" + composed.str("id");
    if (const Json* m = composed.get("_mix")) note += ", mixed with " + m->s;
    if (const Json* st = composed.get("_strength")) note += ", strength " + std::to_string(int(std::lround(st->n * 100))) + "%";
    out.set("_note", Json::string(note + ")"));
    Json cleaned;
    if (!checkOwn(out, cleaned, why)) return false;
    out = cleaned;
    return true;
}

}  // namespace dn::arch::style
