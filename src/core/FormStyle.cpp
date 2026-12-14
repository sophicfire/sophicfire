// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61A: the style library shared by architectural styles and form languages (FormStyle.h). Moved here from
// core/arch/ArchStyle.cpp (card 49A–49G) with the architecture left there; architectural styles behave as before.
#include "core/FormStyle.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

#include "core/FormMoves.h"  // card 61D: a mix adds only moves the executor makes

namespace dn::style {

namespace json = dn::json;

namespace {

// Card 49F: ASCII only. The app runs in a UTF-8 locale where isspace / tolower take a byte such as 0xA0 (inside 格) as a
// Latin-1 space or letter, which cut Chinese words apart.
bool asciiSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && asciiSpace(s[a])) ++a;
    while (b > a && asciiSpace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::string num(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

size_t editDistance(const std::string& a, const std::string& b)
{
    std::vector<size_t> d(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) d[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t prev = d[0];
        d[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t t = d[j];
            d[j] = std::min({d[j] + 1, d[j - 1] + 1, prev + (a[i - 1] == b[j - 1] ? 0 : 1)});
            prev = t;
        }
    }
    return d[b.size()];
}

std::string fieldList(const Json& spec)
{
    std::string s;
    for (const auto& [k, v] : spec.fields) {
        if (k.empty() || k[0] == '_') continue;
        s += (s.empty() ? "" : ", ") + k;
    }
    return s;
}

// `over` laid onto `base`: groups merged key by key, anything else (lists too) replaced.
void mergeInto(Json& base, const Json& over)
{
    if (!base.isObject() || !over.isObject()) {
        base = over;
        return;
    }
    for (const auto& [k, v] : over.fields) {
        Json* mine = nullptr;
        for (auto& [bk, bv] : base.fields)
            if (bk == k) mine = &bv;
        if (mine && mine->isObject() && v.isObject()) mergeInto(*mine, v);
        else base.set(k, v);
    }
}

std::string idIn(const std::map<std::string, Json>& own, const std::string& want)
{
    if (own.count(want)) return want;
    for (const auto& [id, v] : own) {
        const Json* a = layerOf(v, "about");
        if (!a) continue;
        if (lower(a->str("name")) == want || lower(a->str("name_zh")) == want) return id;
    }
    // card 49E: other names a style is known by (an architect's short names, both languages), its own file only
    for (const auto& [id, v] : own) {
        const Json* a = layerOf(v, "about");
        const Json* al = a ? a->get("aliases") : nullptr;
        if (al && al->isArray())
            for (const Json& x : al->items)
                if (x.isString() && lower(trim(x.s)) == want) return id;
    }
    // id with spaces or underscores for the dashes
    std::string d = want;
    for (char& c : d)
        if (c == ' ' || c == '_') c = '-';
    if (own.count(d)) return d;
    return {};
}

// Mixed layer: numbers averaged by weight over the styles that have them, anything else from the heaviest that has it.
void mixGroup(const std::vector<std::pair<const Json*, double>>& in, Json& out, const Json* spec)
{
    std::vector<std::string> keys;
    for (const auto& [g, w] : in)
        if (g && g->isObject())
            for (const auto& [k, v] : g->fields)
                if (std::find(keys.begin(), keys.end(), k) == keys.end()) keys.push_back(k);
    for (const std::string& k : keys) {
        double sum = 0, wsum = 0, bestW = -1;
        const Json* best = nullptr;
        bool allNumbers = true;
        for (const auto& [g, w] : in) {
            const Json* v = g ? g->get(k) : nullptr;
            if (!v) continue;
            if (w > bestW) bestW = w, best = v;
            if (v->isNumber()) sum += v->n * w, wsum += w;
            else allNumbers = false;
        }
        if (!best) continue;
        const Json* fs = spec ? spec->get(k) : nullptr;
        if (allNumbers && wsum > 0) {
            double x = sum / wsum;
            if (fs && fs->str("type") == "integer") x = std::round(x);
            out.set(k, Json::number(x));
        } else {
            // Anything else (a material: its colour from the heaviest; colours mixed by weight read as mud).
            out.set(k, *best);
        }
    }
}

std::mutex g_libsMutex;
std::vector<std::pair<std::string, const Library& (*)()>>& libs()
{
    static std::vector<std::pair<std::string, const Library& (*)()>> l;
    return l;
}

}  // namespace

// ---- helpers

bool isColour(const std::string& s)
{
    if (s.size() != 7 || s[0] != '#') return false;
    for (size_t i = 1; i < 7; ++i)
        if (!std::isxdigit(static_cast<unsigned char>(s[i]))) return false;
    return true;
}

const Json* layerOf(const Json& s, const std::string& layer)
{
    const Json* l = s.get(layer);
    return l && l->isObject() ? l : nullptr;
}

std::string text(const Json& style, const std::string& layer, const std::string& field, const std::string& fallback)
{
    const Json* l = layerOf(style, layer);
    const Json* v = l ? l->get(field) : nullptr;
    return v && v->isString() ? v->s : fallback;
}

double number(const Json& style, const std::string& layer, const std::string& field, double fallback)
{
    const Json* l = layerOf(style, layer);
    const Json* v = l ? l->get(field) : nullptr;
    return v && v->isNumber() ? v->n : fallback;
}

std::string valueText(const Json& v)
{
    if (v.isString()) return v.s;
    if (v.isNumber()) return num(v.n);
    if (v.isBool()) return v.b ? "yes" : "no";
    if (v.isArray()) {
        std::string s;
        for (const Json& x : v.items) s += (s.empty() ? "" : "; ") + valueText(x);
        return s;
    }
    if (v.isObject()) {
        std::string s;
        for (const auto& [k, x] : v.fields)
            if (k.empty() || k[0] != '_') s += (s.empty() ? "" : ", ") + k + " " + valueText(x);
        return s;
    }
    return "";
}

bool applyWork(Json& style, const std::string& work, std::string& names)
{
    const Json* about = style.get("about");
    const Json* works = about ? about->get("works") : nullptr;
    names.clear();
    if (!works || !works->isArray()) return false;
    const std::string want = lower(trim(work));
    for (const auto& w : works->items) names += (names.empty() ? "" : ", ") + w.str("name");
    for (const auto& w : works->items) {
        if (lower(trim(w.str("name"))) != want) continue;
        if (const auto* o = w.get("overrides"); o && o->isObject()) {
            const Json over = *o;
            for (const auto& [layer, g] : over.fields) {
                Json cur = style.get(layer) && style.get(layer)->isObject() ? *style.get(layer) : Json::object();
                for (const auto& [f, v] : g.fields) cur.set(f, v);
                style.set(layer, cur);
            }
        }
        return true;
    }
    return false;
}

// ---- the library

Library::Library(LibrarySpec spec) : m_spec(std::move(spec))
{
    for (const auto& [name, textOf] : m_spec.texts) {
        auto v = json::parse(textOf);
        if (!v || !v->isObject()) continue;
        if (name == "schema") {
            m_schema = *v;
            continue;
        }
        const std::string id = v->str("id", name);
        m_texts[id] = textOf;
        m_own[id] = *v;
    }
    m_spec.texts.clear();  // kept parsed above
}

std::vector<std::string> Library::libraryIds() const
{
    std::vector<std::string> out;
    for (const auto& [id, v] : m_own) out.push_back(id);
    return out;
}

std::string Library::libraryText(const std::string& id) const
{
    const auto it = m_texts.find(idByName(id));
    return it == m_texts.end() ? std::string() : it->second;
}

const Json* Library::written(const std::string& id) const
{
    const auto it = m_own.find(id);
    return it == m_own.end() ? nullptr : &it->second;
}

std::shared_ptr<const Library::OwnSet> Library::ownSet() const
{
    std::lock_guard<std::mutex> lk(m_ownMutex);
    return m_ownSet;
}

std::string Library::idByName(const std::string& name) const
{
    const std::string want = lower(trim(name));
    if (std::string id = idIn(m_own, want); !id.empty()) return id;
    return idIn(ownSet()->own, want);  // card 49F: the document's, then the user's
}

bool Library::writtenOf(const std::string& id, Json& out) const
{
    if (const auto it = m_own.find(id); it != m_own.end()) return out = it->second, true;
    const auto set = ownSet();
    if (const auto it = set->own.find(id); it != set->own.end()) return out = it->second, true;
    return false;
}

std::vector<std::string> Library::setOwnStyles(Origin origin, const std::vector<std::string>& texts)
{
    const int o = int(origin);
    if (origin == Origin::Library) return {};
    std::lock_guard<std::mutex> lk(m_ownMutex);
    if (texts == m_ownTexts[o]) return m_ownProblems[o];
    m_ownTexts[o] = texts;
    m_ownProblems[o].clear();
    // Rebuilt from both origins: the user's first, the document's over them.
    auto set = std::make_shared<OwnSet>();
    for (int k : {int(Origin::User), int(Origin::Document)})
        for (const std::string& t : m_ownTexts[k]) {
            std::string err;
            const auto v = json::parse(t, &err);
            std::string bad;
            if (!v || !v->isObject()) bad = "not JSON: " + err;
            const std::string id = v && v->isObject() ? lower(trim(v->str("id"))) : std::string();
            if (bad.empty() && id.empty()) bad = "no id";
            if (bad.empty() && m_own.count(id)) bad = "\"" + id + "\" is a library " + m_spec.thing + "'s id";
            if (bad.empty())
                if (const auto p = validate(*v); !p.empty()) bad = id + ": " + p.front();
            if (!bad.empty()) {
                if (k == o) m_ownProblems[o].push_back(bad);
                continue;
            }
            Json own = *v;
            own.set("id", Json::string(id));
            set->own[id] = own;
            set->texts[id] = t;
            set->origin[id] = Origin(k);
            set->ids[k].insert(id);
        }
    m_ownSet = set;
    return m_ownProblems[o];
}

std::vector<std::string> Library::ownStyleIds(Origin origin) const
{
    if (origin == Origin::Library) return libraryIds();
    const auto set = ownSet();
    return {set->ids[int(origin)].begin(), set->ids[int(origin)].end()};
}

std::string Library::ownStyleText(const std::string& id) const
{
    const auto set = ownSet();
    const auto it = set->texts.find(lower(trim(id)));
    return it == set->texts.end() ? std::string() : it->second;
}

Origin Library::originOf(const std::string& nameOrId) const
{
    const std::string id = idByName(nameOrId);
    if (id.empty() || m_own.count(id)) return Origin::Library;
    const auto set = ownSet();
    const auto it = set->origin.find(id);
    return it == set->origin.end() ? Origin::Library : it->second;
}

std::vector<std::string> Library::allIds() const
{
    std::vector<std::string> out = libraryIds();
    for (const auto& [id, v] : ownSet()->own) out.push_back(id);
    return out;
}

// ---- checking against the schema

void Library::checkFields(const Json& v, const Json& fields, const std::string& path, std::vector<std::string>& out) const
{
    if (!v.isObject()) {
        out.push_back(path + ": a group of fields {...} (" + fieldList(fields) + ")");
        return;
    }
    for (const auto& [k, x] : v.fields) {
        if (!k.empty() && k[0] == '_') continue;
        const Json* f = fields.get(k);
        const std::string p = path.empty() ? k : path + "." + k;
        if (!f) {
            std::string best;
            size_t bestD = 3;
            for (const auto& [name, unused] : fields.fields) {
                if (name.empty() || name[0] == '_') continue;
                const size_t d = editDistance(k, name);
                if (d < bestD) bestD = d, best = name;
            }
            out.push_back(p + ": no such field" + (best.empty() ? std::string() : " (did you mean " + best + "?)") + "; " +
                          (path.empty() ? "a " + m_spec.thing + " has " : path + " has ") + fieldList(fields));
            continue;
        }
        checkValue(x, *f, p, out);
    }
}

void Library::checkValue(const Json& v, const Json& spec, const std::string& path, std::vector<std::string>& out) const
{
    const std::string type = spec.str("type");
    if (type == "any") return;  // card 74C2: a value of more than one form (a facade region's bays: a word or a list), checked by its move
    if (type == "layer") {
        const std::string name = path.substr(path.rfind('.') == std::string::npos ? 0 : path.rfind('.') + 1);
        if (const Json* layer = m_schema.get("layers") ? m_schema.get("layers")->get(name) : nullptr) checkFields(v, *layer, path, out);
        return;
    }
    if (type == "string") {
        if (!v.isString()) out.push_back(path + ": a text (\"...\")");
        return;
    }
    if (type == "boolean") {
        if (!v.isBool()) out.push_back(path + ": true or false");
        return;
    }
    if (type == "colour") {
        if (!v.isString() || !isColour(v.s)) out.push_back(path + ": a colour \"#rrggbb\"" + (v.isString() ? " (not \"" + v.s + "\")" : std::string()));
        return;
    }
    if (type == "number" || type == "integer") {
        if (!v.isNumber()) {
            out.push_back(path + ": a number" + (spec.get("min") && spec.get("max") ? " from " + num(spec.num("min")) + " to " + num(spec.num("max")) : std::string()) +
                          (v.isString() ? " (not \"" + v.s + "\")" : std::string()));
            return;
        }
        if (type == "integer" && std::fabs(v.n - std::round(v.n)) > 1e-9) out.push_back(path + ": a whole number (not " + num(v.n) + ")");
        if ((spec.get("min") && v.n < spec.num("min")) || (spec.get("max") && v.n > spec.num("max")))
            out.push_back(path + ": " + num(v.n) + " is out of range (" + num(spec.num("min")) + " to " + num(spec.num("max")) + ")");
        return;
    }
    if (type == "enum") {
        std::string list;
        bool ok = false;
        if (const Json* vals = spec.get("values"))
            for (const Json& a : vals->items) {
                list += (list.empty() ? "" : ", ") + a.s;
                if (v.isString() && lower(v.s) == lower(a.s)) ok = true;
            }
        if (!ok) out.push_back(path + ": " + (v.isString() ? "\"" + v.s + "\"" : std::string("that")) + " is not one of " + list);
        return;
    }
    if (type == "array") {
        if (!v.isArray()) {
            out.push_back(path + ": a list [...]");
            return;
        }
        const Json* items = spec.get("items");
        if (!items) return;
        for (size_t i = 0; i < v.items.size(); ++i) checkValue(v.items[i], *items, path + "[" + std::to_string(i) + "]", out);
        return;
    }
    if (type == "object") {
        if (const Json* f = spec.get("fields")) checkFields(v, *f, path, out);
        else if (!v.isObject()) out.push_back(path + ": a group of fields {...}");
        return;
    }
    // A named group of the schema's own ("material": data/arch_styles/schema.json's material).
    if (const Json* g = m_schema.get(type); g && g->isObject() && !type.empty()) checkFields(v, *g, path, out);
}

std::vector<std::string> Library::validate(const Json& style) const
{
    std::vector<std::string> out;
    const Json* top = m_schema.get("top");
    if (!top) return out;
    if (!style.isObject()) {
        out.push_back("a " + m_spec.thing + " is a JSON object {\"id\": ..., \"about\": {...}, ...}");
        return out;
    }
    checkFields(style, *top, "", out);
    return out;
}

bool Library::resolveOwn(const Json& own, Json& out, std::string& why, std::vector<std::string>& chain) const
{
    if (const auto problems = validate(own); !problems.empty()) {
        why = problems.front();
        if (problems.size() > 1) why += " (and " + std::to_string(problems.size() - 1) + " more)";
        return false;
    }
    const std::string id = own.str("id");
    chain.push_back(id.empty() ? std::string("(own)") : id);
    const std::string parent = own.str("parent");
    Json merged = Json::object();
    if (!parent.empty()) {
        const std::string pid = idByName(parent);
        if (pid.empty()) {
            why = "parent: no " + m_spec.thing + " \"" + parent + "\" (" + m_spec.things + ": ";
            const auto ids = libraryIds();
            for (size_t i = 0; i < ids.size(); ++i) why += ids[i] + (i + 1 < ids.size() ? ", " : "");
            why += ")";
            return false;
        }
        if (std::find(chain.begin(), chain.end(), pid) != chain.end() || chain.size() > 16) {
            why = "parent: \"" + parent + "\" inherits from itself";
            return false;
        }
        Json parentJson;
        writtenOf(pid, parentJson);
        if (!resolveOwn(parentJson, merged, why, chain)) return false;
    }
    mergeInto(merged, own);
    out = merged;
    return true;
}

bool Library::resolve(const std::string& nameOrJson, Json& out, std::string& why) const
{
    const std::string t = trim(nameOrJson);
    std::vector<std::string> chain;
    if (!t.empty() && t[0] == '{') {
        std::string err;
        const auto v = json::parse(t, &err);
        if (!v || !v->isObject()) {
            why = "the " + m_spec.thing + " is not JSON: " + err;
            return false;
        }
        if (!resolveOwn(*v, out, why, chain)) return false;
    } else {
        const std::string id = idByName(t.empty() ? m_spec.defaultId : t);
        if (id.empty()) {
            why = "no " + m_spec.thing + " \"" + t + "\" (" + m_spec.things + ": ";
            const auto ids = libraryIds();
            for (size_t i = 0; i < ids.size(); ++i) why += ids[i] + (i + 1 < ids.size() ? ", " : "");
            why += "; or write one as JSON, see " + m_spec.schemaHint + ")";
            return false;
        }
        Json writtenJson;
        writtenOf(id, writtenJson);
        if (!resolveOwn(writtenJson, out, why, chain)) return false;
    }
    Json c = Json::array();
    for (const std::string& s : chain) c.push(Json::string(s));
    out.set("_chain", c);
    return true;
}

bool Library::readMix(const std::string& text, Mix& out, std::string& why) const
{
    out = Mix{};
    const std::string t = trim(text);
    if (t.empty()) return true;
    if (t[0] == '{') {
        std::string err;
        const auto v = json::parse(t, &err);
        if (!v || !v->isObject()) {
            why = "Mix is not JSON: " + err;
            return false;
        }
        for (const auto& [k, x] : v->fields)
            if (k != "styles" && k != "layers" && (k.empty() || k[0] != '_')) {
                why = "Mix: no such field " + k + " (Mix has styles, layers)";
                return false;
            }
        if (const Json* s = v->get("styles")) {
            if (!s->isArray()) {
                why = "Mix.styles: a list [{\"style\": \"classical\", \"weight\": 0.7}, ...]";
                return false;
            }
            for (const Json& e : s->items) {
                const Json* st = e.get("style");
                if (!st) {
                    why = "Mix.styles: each item needs style (a name or a style object) and weight";
                    return false;
                }
                out.parts.push_back({st->isObject() ? json::write(*st) : st->s, e.num("weight", 1)});
            }
        }
        if (const Json* l = v->get("layers"))
            for (const auto& [k, x] : l->fields) out.layerFrom[k] = x.isObject() ? json::write(x) : x.s;
    } else {
        // "classical 0.7, modernist 0.3; roof=chinese-courtyard" (style:weight too, for a command line without spaces)
        std::string tt = t;
        for (char& c : tt)
            if (c == ':') c = ' ';
        std::string a = tt, b;
        if (const size_t semi = tt.find(';'); semi != std::string::npos) a = tt.substr(0, semi), b = tt.substr(semi + 1);
        std::string item;
        std::istringstream ia(a);
        while (std::getline(ia, item, ',')) {
            item = trim(item);
            if (item.empty()) continue;
            if (item.find('=') != std::string::npos) {
                b += "," + item;
                continue;
            }
            double w = 1;
            const size_t sp = item.find_last_of(' ');
            if (sp != std::string::npos) {
                const std::string tail = item.substr(sp + 1);
                char* end = nullptr;
                const double x = std::strtod(tail.c_str(), &end);
                if (end && *end == '%') w = x / 100, item = trim(item.substr(0, sp));
                else if (end && *end == 0 && !tail.empty()) w = x, item = trim(item.substr(0, sp));
            }
            out.parts.push_back({item, w});
        }
        std::istringstream ib(b);
        while (std::getline(ib, item, ',')) {
            item = trim(item);
            if (item.empty()) continue;
            const size_t eq = item.find('=');
            if (eq == std::string::npos) {
                why = "Mix: after ; write layer=" + m_spec.thing + " (" + (m_spec.layers.size() > 1 ? m_spec.layers[1].first : std::string("layer")) +
                      "=...), not \"" + item + "\"";
                if (m_spec.kind == "arch") why = "Mix: after ; write layer=style (roof=chinese-courtyard), not \"" + item + "\"";
                return false;
            }
            out.layerFrom[lower(trim(item.substr(0, eq)))] = trim(item.substr(eq + 1));
        }
    }
    for (const auto& [l, s] : out.layerFrom) {
        bool known = false;
        std::string list;
        for (const auto& [name, zh] : m_spec.layers) {
            known = known || name == l || zh == l;
            list += (list.empty() ? "" : ", ") + name;
        }
        if (!known) {
            why = "Mix: no layer \"" + l + "\" (layers: " + list + ")";
            return false;
        }
    }
    for (const auto& [s, w] : out.parts)
        if (!(w >= 0) || !std::isfinite(w)) {
            why = "Mix: weights are 0 or more (" + s + " " + num(w) + ")";
            return false;
        }
    return true;
}

bool Library::mix(const Json& base, const Mix& m, Json& out, std::string& why) const
{
    std::vector<std::pair<Json, double>> styles;
    double given = 0;
    for (const auto& [s, w] : m.parts) given += std::max(0.0, w);
    if (base.isObject() && !base.fields.empty()) styles.push_back({base, std::max(0.0, 1.0 - given)});
    double total = styles.empty() ? 0.0 : styles[0].second;
    for (const auto& [s, w] : m.parts) {
        Json v;
        if (!resolve(s, v, why)) return false;
        styles.push_back({v, w});
        total += w;
    }
    if (!m.parts.empty() && !(total > 0)) {
        why = "Mix: the weights add up to 0";
        return false;
    }
    if (!(total > 0))
        for (const auto& sw : styles) total += sw.second;
    out = Json::object();
    const Json* layersSpec = m_schema.get("layers");
    std::string id = "mix", name, nameZh;
    for (const auto& [s, w] : styles) {
        if (!(w > 0)) continue;
        const std::string sid = s.str("id", "own");
        const int pct = int(std::lround(100 * w / std::max(total, 1e-12)));
        id += "-" + sid;
        name += (name.empty() ? "" : " + ") + std::to_string(pct) + "% " + text(s, "about", "name", sid);
        nameZh += (nameZh.empty() ? "" : " + ") + std::to_string(pct) + "% " + text(s, "about", "name_zh", text(s, "about", "name", sid));
    }
    if (styles.size() == 1) out = styles[0].first;
    for (const auto& [layer, zh] : m_spec.layers) {
        if (styles.size() == 1) break;
        std::vector<std::pair<const Json*, double>> in;
        for (const auto& [s, w] : styles) in.push_back({layerOf(s, layer), w});
        Json g = Json::object();
        mixGroup(in, g, layersSpec ? layersSpec->get(layer) : nullptr);
        if (!g.fields.empty()) out.set(layer, g);
    }
    // Whole layers from one style.
    for (const auto& [l, s] : m.layerFrom) {
        std::string layer = l;
        for (const auto& [n2, zh] : m_spec.layers)
            if (zh == l) layer = n2;
        Json v;
        if (!resolve(s, v, why)) return false;
        if (const Json* g = layerOf(v, layer)) out.set(layer, *g);
        else out.set(layer, Json::object());
        name += (name.empty() ? "" : ", ") + layer + " from " + text(v, "about", "name", v.str("id"));
        std::string zh = layer;
        for (const auto& [n2, z2] : m_spec.layers)
            if (n2 == layer) zh = z2;
        nameZh += (nameZh.empty() ? "" : "，") + zh + "取" + text(v, "about", "name_zh", v.str("id"));
    }
    if (styles.size() > 1 && m_spec.afterMix) {
        std::vector<std::pair<Json, double>> byWeight;
        for (const auto& [s, w] : styles)
            if (w > 0) byWeight.push_back({s, w / std::max(total, 1e-12)});
        std::stable_sort(byWeight.begin(), byWeight.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        m_spec.afterMix(byWeight, m, out);
    }
    if (styles.size() > 1 || !m.layerFrom.empty()) {
        out.set("id", Json::string(id));
        Json about = layerOf(out, "about") ? *layerOf(out, "about") : Json::object();
        about.set("name", Json::string(name));
        about.set("name_zh", Json::string(nameZh));
        out.set("about", about);
        Json chain = Json::array();
        for (const auto& [s, w] : styles) chain.push(Json::string(s.str("id", "own")));
        out.set("_mixed", chain);
    }
    return true;
}

std::string Library::placeOf(const Json& style) const
{
    std::string s;
    if (const Json* c = style.get("_chain"); c && c->isArray() && c->items.size() > 1) {
        s += "inherits: ";
        for (size_t i = 1; i < c->items.size(); ++i) s += (i > 1 ? " < " : "") + c->items[i].s;
        s += ". ";
    }
    if (const Json* mx = style.get("_mixed"); mx && mx->isArray()) s += "a mix of " + valueText(*mx) + ". ";
    const std::string id = style.str("id");
    std::vector<std::string> kids;
    for (const auto& [k, v] : m_own)
        if (lower(v.str("parent")) == id && !id.empty()) kids.push_back(k);
    const auto set = ownSet();  // card 49F: the document's and the user's styles under it, and where this one is kept
    for (const auto& [k, v] : set->own)
        if (lower(v.str("parent")) == id && !id.empty()) kids.push_back(k);
    if (const auto it = set->origin.find(id); it != set->origin.end() && !m_own.count(id))
        s += it->second == Origin::Document ? "this document's own " + m_spec.thing + " (not in the library; saved with the file). "
                                            : "one of your saved " + m_spec.things + " (the " + m_spec.userFolder + " folder in the settings folder). ";
    if (!kids.empty()) {
        s += "children: ";
        for (size_t i = 0; i < kids.size(); ++i) s += kids[i] + (i + 1 < kids.size() ? ", " : "");
        s += ". ";
    }
    return s;
}

std::string Library::oneLine(const Json& style) const
{
    const std::string id = style.str("id", "own");
    std::string s = id + ": " + text(style, "about", "name", id);
    if (const std::string zh = text(style, "about", "name_zh"); !zh.empty()) s += " / " + zh;
    if (const std::string p = text(style, "about", "period"); !p.empty()) s += " (" + p + (text(style, "about", "region").empty() ? "" : ", " + text(style, "about", "region")) + ")";
    if (const std::string sum = text(style, "about", "summary"); !sum.empty()) s += " - " + sum;
    return s;
}

std::string Library::describe(const Json& style, const std::function<void(const std::string&, const Json*, std::ostream&)>& extra) const
{
    std::ostringstream o;
    o << (m_spec.kind == "arch" ? "Style " : "Form language ") << oneLine(style) << "\n";
    if (const std::string pl = placeOf(style); !pl.empty()) o << pl << "\n";
    for (const auto& [layer, zh] : m_spec.layers) {
        const Json* l = layerOf(style, layer);
        o << "\n" << layer << " (" << zh << "):";
        if (!l || l->fields.empty()) {
            o << m_spec.layerNotSet << "\n";
            continue;
        }
        o << "\n";
        for (const auto& [k, v] : l->fields) {
            if (k.empty() || k[0] == '_') continue;
            if ((k == "principles" || k == "features" || k == "features_zh" || k == "works" || k == "ops" || k == "criteria" || k == "references") && v.isArray()) {
                o << "  " << k << ":\n";
                for (const Json& x : v.items) o << "    - " << valueText(x) << "\n";
                continue;
            }
            o << "  " << k << ": " << valueText(v) << "\n";
        }
        if (extra) extra(layer, l, o);
    }
    return o.str();
}

bool Library::isPeriodOf(const std::string& id) const
{
    // Card 49E: an architect's period is named <architect>-<period> ("le-corbusier-late"): it is the more specific style
    // when several list a work (before the architect's own file and the movement).
    for (const auto& [o, v] : m_own)
        if (o.size() + 1 < id.size() && id.compare(0, o.size() + 1, o + "-") == 0) return true;
    return false;
}

namespace {

// Card 74I: whole-word matching for find's terms.
bool alnumA(char c) { return (unsigned char)c < 0x80 && std::isalnum((unsigned char)c); }

// Lower case, ASCII punctuation as spaces, padded with a space each side (Chinese kept as it is).
std::string padded(const std::string& s)
{
    std::string p = " ";
    for (char c : lower(s)) p += ((unsigned char)c >= 0x80 || alnumA(c)) ? c : ' ';
    return p + " ";
}

// A word (or words) of a term in a padded text: whole, or with a plural's s / es ("museums"), or a long word's -al /
// -ic / -ical ("tropic" "tropical"); a Chinese word anywhere.
bool termIn(const std::string& p, const std::string& w)
{
    if (w.empty()) return false;
    if ((unsigned char)w[0] >= 0x80) return p.find(w) != std::string::npos;
    const std::string pw = padded(w);
    const std::string head = pw.substr(0, pw.size() - 1);  // " word"
    for (size_t at = p.find(head); at != std::string::npos; at = p.find(head, at + 1)) {
        const size_t e = at + head.size();
        size_t k = e;
        while (k < p.size() && alnumA(p[k])) ++k;
        const std::string suf = p.substr(e, k - e);
        if (suf.empty() || suf == "s" || suf == "es" || (head.size() > 5 && (suf == "al" || suf == "ic" || suf == "ical"))) return true;
    }
    return false;
}

// The years a period text spans ("1923-1976", "2001-present", "c. 1600 - 1780"); false when it names none.
bool yearsOf(const std::string& period, int& y0, int& y1)
{
    y0 = 99999, y1 = -1;
    const std::string p = lower(period);
    for (size_t i = 0; i < p.size(); ++i) {
        if (!std::isdigit((unsigned char)p[i]) || (i > 0 && std::isdigit((unsigned char)p[i - 1]))) continue;
        size_t k = i;
        while (k < p.size() && std::isdigit((unsigned char)p[k])) ++k;
        if (k - i == 4) {
            const int y = std::atoi(p.substr(i, 4).c_str());
            y0 = std::min(y0, y), y1 = std::max(y1, y);
        }
    }
    if (y1 < 0) return false;
    if (p.find("present") != std::string::npos || p.find("onward") != std::string::npos || p.find("still built") != std::string::npos ||
        p.find("today") != std::string::npos)
        y1 = 2026;
    return true;
}

}  // namespace

std::vector<Found> Library::find(const std::string& words, const std::string& period, const std::string& region, const std::string& person, int limit) const
{
    if (m_spec.queryTerms) return findByTerms(words, period, region, person, limit);
    std::vector<Found> out;
    auto tokens = [](const std::string& t) {
        std::vector<std::string> w;
        std::string cur;
        for (char c : lower(t)) {
            if (asciiSpace(c) || c == ',' || c == ';' || c == '/') {
                if (!cur.empty()) w.push_back(cur), cur.clear();
            } else {
                cur += c;
            }
        }
        if (!cur.empty()) w.push_back(cur);
        return w;
    };
    const auto ws = tokens(words);
    const std::string all = lower(trim(words));
    std::vector<std::pair<std::string, Json>> styles;
    for (const std::string& id : allIds()) {
        Json s;
        std::string why;
        if (resolve(id, s, why)) styles.push_back({id, std::move(s)});
    }
    // Card 49G: a work named whole in the words owns its words: they score only through the work, in the styles that
    // list it, not as loose words in every other style.
    std::vector<bool> inWork(ws.size(), false);
    if (!ws.empty())
        for (const auto& [id, s] : styles) {
            const Json* a = layerOf(s, "about");
            const Json* wk = a ? a->get("works") : nullptr;
            if (!wk || !wk->isArray()) continue;
            for (const Json& w : wk->items) {
                const std::string n = lower(trim(w.str("name")));
                if (n.size() < 4 || all.find(n) == std::string::npos) continue;
                for (size_t i = 0; i < ws.size(); ++i)
                    if (n.find(ws[i]) != std::string::npos) inWork[i] = true;
            }
        }
    for (const auto& [id, s] : styles) {
        const Json* a = layerOf(s, "about");
        if (!a) continue;
        auto field = [&](const char* k) { return a->get(k) ? lower(valueText(*a->get(k))) : std::string(); };
        std::string people;
        for (const std::string& pf : m_spec.peopleFields) people += (people.empty() ? "" : " ") + field(pf.c_str());
        const std::string names = lower(id) + " " + field("name") + " " + field("name_zh") + " " + field("aliases"), keys = field("keywords"),
                          works = field("works"),
                          rest = field("summary") + " " + field("summary_zh") + " " + field("principles") + " " + field("features") + " " + field("features_zh") + " " + field("region") + " " + field("period");
        double score = 0;
        std::string hits;
        std::vector<double> each;
        for (size_t k = 0; k < ws.size(); ++k) {
            const std::string& w = ws[k];
            double sc = 0;
            if (inWork[k]) sc = 0;
            else if (names.find(w) != std::string::npos) sc = 5;
            else if (keys.find(w) != std::string::npos) sc = 4;
            else if (people.find(w) != std::string::npos) sc = 3;
            else if (works.find(w) != std::string::npos) sc = 2.5;
            else if (rest.find(w) != std::string::npos) sc = 1;
            each.push_back(sc);
            if (sc > 0) score += sc, hits += (hits.empty() ? "" : ", ") + w;
        }
        if (!all.empty()) {
            bool exact = all == lower(id) || all == lower(trim(a->str("name"))) || all == lower(trim(a->str("name_zh")));
            if (const Json* al = a->get("aliases"); !exact && al && al->isArray())
                for (const Json& x : al->items) exact = exact || (x.isString() && lower(trim(x.s)) == all);
            if (exact) score += 6, hits += std::string(hits.empty() ? "" : ", ") + "name " + trim(words);
        }
        if (const Json* wk = a->get("works"); wk && wk->isArray() && !ws.empty()) {
            for (const Json& w : wk->items) {
                const std::string n = lower(trim(w.str("name")));
                if (n.size() < 4 || all.find(n) == std::string::npos) continue;
                for (size_t i = 0; i < ws.size(); ++i)
                    if (n.find(ws[i]) != std::string::npos) score -= each[i];
                const Json* ch = s.get("_chain");
                score += 12 + 0.1 * double(ch && ch->isArray() ? ch->items.size() : 0) + (isPeriodOf(id) ? 1.0 : 0);
                hits += std::string(hits.empty() ? "" : ", ") + "work " + w.str("name");
                break;
            }
        }
        const char* personWord = m_spec.kind == "arch" ? "architect" : "reference";
        auto filter = [&](const std::string& want, const std::string& in, const char* what) {
            if (want.empty()) return true;
            for (const std::string& w : tokens(want))
                if (in.find(w) != std::string::npos) {
                    score += 2, hits += std::string(hits.empty() ? "" : ", ") + what + " " + w;
                    return true;
                }
            return false;
        };
        if (!filter(period, field("period") + " " + field("keywords"), "period")) continue;
        if (!filter(region, field("region") + " " + field("keywords"), "region")) continue;
        if (!filter(person, people + " " + works, personWord)) continue;
        // Card 49E: the architect's own style (named after them) before the movements that list them.
        for (const std::string& w : tokens(person))
            if (w.size() >= 3 && names.find(w) != std::string::npos) score += 3;
        // Card 49G: the whole name given is one of its people.
        if (const std::string want = lower(trim(person)); !want.empty())
            for (const std::string& pf : m_spec.peopleFields)
                if (const Json* ar = a->get(pf); ar && ar->isArray()) {
                    bool hit = false;
                    for (const Json& x : ar->items)
                        if (x.isString() && lower(trim(x.s)) == want) hit = true;
                    if (hit) {
                        score += 3;
                        break;
                    }
                }
        if (!ws.empty() && score <= 0) continue;
        Found f;
        f.id = id, f.name = a->str("name", id), f.nameZh = a->str("name_zh"), f.summary = a->str("summary"), f.score = score, f.kind = m_spec.kind;
        f.why = hits.empty() ? "listed" : "matched " + hits;
        out.push_back(f);
    }
    std::stable_sort(out.begin(), out.end(), [](const Found& x, const Found& y) { return x.score > y.score; });
    if (limit > 0 && int(out.size()) > limit) out.resize(size_t(limit));
    return out;
}

std::vector<Found> Library::findByTerms(const std::string& words, const std::string& period, const std::string& region, const std::string& person, int limit) const
{
    std::vector<Found> out;
    auto tokens = [](const std::string& t) {
        std::vector<std::string> w;
        std::string cur;
        for (char c : lower(t)) {
            if (asciiSpace(c) || c == ',' || c == ';' || c == '/') {
                if (!cur.empty()) w.push_back(cur), cur.clear();
            } else {
                cur += c;
            }
        }
        if (!cur.empty()) w.push_back(cur);
        return w;
    };
    const std::vector<std::vector<std::string>> terms = m_spec.queryTerms(words);
    const std::string all = lower(trim(words));
    const bool anyWords = !all.empty();
    // each style's fields, padded for whole-word matching
    struct S {
        std::string id;
        Json s;
        const Json* a = nullptr;
        std::string names, keys, people, works, rest;
        bool years = false;
        int y0 = 0, y1 = 0;
    };
    std::vector<S> styles;
    for (const std::string& id : allIds()) {
        S x;
        std::string why;
        if (!resolve(id, x.s, why)) continue;
        x.id = id;
        x.a = layerOf(x.s, "about");
        if (!x.a) continue;
        auto field = [&](const char* k) { return x.a->get(k) ? valueText(*x.a->get(k)) : std::string(); };
        std::string people;
        for (const std::string& pf : m_spec.peopleFields) people += " " + field(pf.c_str());
        x.names = padded(id + " " + field("name") + " " + field("name_zh") + " " + field("aliases"));
        x.keys = padded(field("keywords"));
        x.people = padded(people);
        x.works = padded(field("works"));
        x.rest = padded(field("summary") + " " + field("summary_zh") + " " + field("principles") + " " + field("features") + " " + field("features_zh") + " " +
                        field("region") + " " + field("period"));
        x.years = yearsOf(field("period"), x.y0, x.y1);
        styles.push_back(std::move(x));
    }
    // where a word of a term is: 5 the name, 4 the keywords, 3 the people, 2.5 the works, 1 the rest; a decade 2
    auto where = [](const S& x, const std::string& w) -> double {
        if (w.rfind("@decade:", 0) == 0) {
            const int d = std::atoi(w.c_str() + 8);
            return x.years && x.y0 <= d + 9 && x.y1 >= d ? 2 : 0;
        }
        // a building type that is only a word of a movement's name ("Prairie School", "Chicago School") is not its name
        static const std::set<std::string> kTypeInNames = {"school", "house", "houses"};
        if (termIn(x.names, w)) return kTypeInNames.count(w) ? 0 : 5;  // its keywords say the movement's name again
        if (termIn(x.keys, w)) return 4;
        if (termIn(x.people, w)) return 3;
        if (termIn(x.works, w)) return 2.5;
        if (termIn(x.rest, w)) return 1;
        return 0;
    };
    // how rare each word is: log(1 + N / the styles it is in), as a share of a word in one style only
    const double N = double(std::max<size_t>(1, styles.size()));
    std::map<std::string, double> rare;
    std::vector<std::vector<std::vector<double>>> at(styles.size());  // [style][term][word]
    for (size_t i = 0; i < styles.size(); ++i) {
        at[i].resize(terms.size());
        for (size_t t = 0; t < terms.size(); ++t)
            for (const std::string& w : terms[t]) at[i][t].push_back(where(styles[i], w));
    }
    for (size_t t = 0; t < terms.size(); ++t)
        for (size_t k = 0; k < terms[t].size(); ++k) {
            int df = 0;
            for (size_t i = 0; i < styles.size(); ++i) df += at[i][t][k] > 0;
            rare[terms[t][k]] = df > 0 ? std::log(1.0 + N / double(df)) / std::log(1.0 + N) : 0;
        }
    // the works named whole in the words (any style's)
    std::vector<std::string> namedWorks;
    if (anyWords)
        for (const S& y : styles)
            if (const Json* wk = y.a->get("works"); wk && wk->isArray())
                for (const Json& w : wk->items) {
                    const std::string n = lower(trim(w.str("name")));
                    if (n.size() >= 4 && all.find(n) != std::string::npos) namedWorks.push_back(n);
                }
    for (size_t i = 0; i < styles.size(); ++i) {
        const S& x = styles[i];
        const Json* a = x.a;
        double score = 0;
        std::string hits;
        // a work named whole in the words owns its words (card 49G): they score through the work only
        std::string workHit;
        if (const Json* wk = a->get("works"); wk && wk->isArray() && anyWords)
            for (const Json& w : wk->items) {
                const std::string n = lower(trim(w.str("name")));
                if (n.size() >= 4 && all.find(n) != std::string::npos) {
                    workHit = w.str("name");
                    break;
                }
            }
        for (size_t t = 0; t < terms.size(); ++t) {
            double best = 0;
            std::string bestWord;
            for (size_t k = 0; k < terms[t].size(); ++k) {
                const double s = at[i][t][k] * rare[terms[t][k]];
                if (s > best) best = s, bestWord = terms[t][k];
            }
            if (best <= 0) continue;
            // a word inside a work's name named whole counts only through that work
            if ((unsigned char)bestWord[0] < 0x80 && bestWord[0] != '@' &&
                std::any_of(namedWorks.begin(), namedWorks.end(), [&](const std::string& n) { return n.find(bestWord) != std::string::npos; }))
                continue;
            score += best;
            hits += (hits.empty() ? "" : ", ") + (bestWord.rfind("@decade:", 0) == 0 ? "the " + bestWord.substr(8) + "s" : bestWord);
        }
        if (anyWords) {
            bool exact = all == lower(x.id) || all == lower(trim(a->str("name"))) || all == lower(trim(a->str("name_zh")));
            if (const Json* al = a->get("aliases"); !exact && al && al->isArray())
                for (const Json& y : al->items) exact = exact || (y.isString() && lower(trim(y.s)) == all);
            if (exact) score += 6, hits += std::string(hits.empty() ? "" : ", ") + "name " + trim(words);
        }
        if (!workHit.empty()) {
            const Json* ch = x.s.get("_chain");
            score += 12 + 0.1 * double(ch && ch->isArray() ? ch->items.size() : 0) + (isPeriodOf(x.id) ? 1.0 : 0);
            hits += std::string(hits.empty() ? "" : ", ") + "work " + workHit;
        }
        auto field = [&](const char* k) { return a->get(k) ? lower(valueText(*a->get(k))) : std::string(); };
        std::string people;
        for (const std::string& pf : m_spec.peopleFields) people += (people.empty() ? "" : " ") + field(pf.c_str());
        const char* personWord = m_spec.kind == "arch" ? "architect" : "reference";
        auto filter = [&](const std::string& want, const std::string& in, const char* what) {
            if (want.empty()) return true;
            for (const std::string& w : tokens(want))
                if (in.find(w) != std::string::npos) {
                    score += 2, hits += std::string(hits.empty() ? "" : ", ") + what + " " + w;
                    return true;
                }
            return false;
        };
        if (!filter(period, field("period") + " " + field("keywords"), "period")) continue;
        if (!filter(region, field("region") + " " + field("keywords"), "region")) continue;
        if (!filter(person, people + " " + field("works"), personWord)) continue;
        const std::string names = lower(x.id) + " " + field("name") + " " + field("name_zh") + " " + field("aliases");
        for (const std::string& w : tokens(person))
            if (w.size() >= 3 && names.find(w) != std::string::npos) score += 3;
        if (const std::string want = lower(trim(person)); !want.empty())
            for (const std::string& pf : m_spec.peopleFields)
                if (const Json* ar = a->get(pf); ar && ar->isArray()) {
                    bool hit = false;
                    for (const Json& y : ar->items)
                        if (y.isString() && lower(trim(y.s)) == want) hit = true;
                    if (hit) {
                        score += 3;
                        break;
                    }
                }
        if (anyWords && score <= 0) continue;
        Found f;
        f.id = x.id, f.name = a->str("name", x.id), f.nameZh = a->str("name_zh"), f.summary = a->str("summary"), f.score = score, f.kind = m_spec.kind;
        f.why = hits.empty() ? "listed" : "matched " + hits;
        out.push_back(f);
    }
    std::stable_sort(out.begin(), out.end(), [](const Found& p, const Found& q) { return p.score > q.score; });
    if (limit > 0 && int(out.size()) > limit) out.resize(size_t(limit));
    return out;
}

std::vector<std::string> Library::stylesWithWork(const std::string& work) const
{
    std::vector<std::pair<size_t, std::string>> got;
    const std::string want = lower(trim(work));
    if (want.empty()) return {};
    for (const std::string& id : allIds()) {
        Json s;
        std::string why;
        if (!resolve(id, s, why)) continue;
        const Json* a = layerOf(s, "about");
        const Json* wk = a ? a->get("works") : nullptr;
        if (!wk || !wk->isArray()) continue;
        for (const Json& w : wk->items)
            if (lower(trim(w.str("name"))) == want) {
                const Json* ch = s.get("_chain");
                got.push_back({(ch && ch->isArray() ? ch->items.size() : 0) + (isPeriodOf(id) ? 100 : 0), id});
                break;
            }
    }
    std::stable_sort(got.begin(), got.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
    std::vector<std::string> out;
    for (const auto& g : got) out.push_back(g.second);
    return out;
}

// ---- both kinds

void registerLibrary(const std::string& kind, const Library& (*get)())
{
    std::lock_guard<std::mutex> lk(g_libsMutex);
    for (const auto& [k, g] : libs())
        if (k == kind) return;
    libs().push_back({kind, get});
}

const Library* libraryOf(const std::string& kind)
{
    std::string k = lower(trim(kind));
    if (k == "form" || k == "forms") return &forms();
    if (k == "architecture" || k == "architectural") k = "arch";
    const Library& (*get)() = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_libsMutex);
        for (const auto& [kk, g] : libs())
            if (kk == k) get = g;
    }
    return get ? &get() : nullptr;
}

std::string kindOf(const std::string& nameOrJson, const std::string& prefer)
{
    const std::string t = trim(nameOrJson);
    const Library* arch = libraryOf("arch");
    if (!t.empty() && t[0] == '{') {
        // A written one: the kind whose format takes it (the form layers are told apart by their names).
        const auto v = json::parse(t);
        if (v && v->isObject()) {
            for (const char* formLayer : {"sequence", "edges", "seams", "surface", "grounding"})  // card 65A: styles have recognition too
                if (v->get(formLayer)) return "form";
            if (v->get("piece") || v->get("build")) return "jewelry";  // card 66A
            if (v->get("package") || v->get("rules")) return "vehicle";  // card 67A
            if (const std::string p = v->str("parent"); !p.empty())
                if (const Library* jl = libraryOf("jewelry"); jl && !jl->idByName(p).empty() && forms().idByName(p).empty() && !(arch && !arch->idByName(p).empty()))
                    return "jewelry";
            // Card 74B: a layer only architectural styles have (moves, roof, plan ...) says arch whatever the parent: a
            // style over `neutral` (an id both kinds have) was read as a form language.
            if (arch)
                for (const auto& [layer, zh] : arch->layers())
                    if (v->get(layer) && std::none_of(forms().layers().begin(), forms().layers().end(), [&](const auto& f) { return f.first == layer; }))
                        return "arch";
            if (const std::string p = v->str("parent"); !p.empty()) {
                if (!forms().idByName(p).empty() && !(arch && !arch->idByName(p).empty() && prefer == "arch")) return "form";
                if (arch && !arch->idByName(p).empty()) return "arch";
            }
        }
        return prefer.empty() ? "arch" : prefer;
    }
    const bool inForm = !forms().idByName(t).empty(), inArch = arch && !arch->idByName(t).empty();
    if (inForm && inArch) return prefer == "form" ? "form" : "arch";
    if (inForm) return "form";
    if (inArch) return "arch";
    // Card 66A: jewelry types and styles (a name the other two do not have).
    if (const Library* jl = libraryOf("jewelry"); jl && !jl->idByName(t).empty()) return "jewelry";
    // Card 67A: vehicle categories.
    if (const Library* vl = libraryOf("vehicle"); vl && !vl->idByName(t).empty()) return "vehicle";
    return {};
}

// ---- form languages

namespace {

struct StyleText {
    const char* name;
    const char* text;
};
const StyleText kFormTexts[] = {
#include "core/FormStylesData.inc"
};

}  // namespace

Library& formsMutable()
{
    static Library L([] {
        LibrarySpec s;
        s.kind = "form";
        s.thing = "form language";
        s.things = "form languages";
        s.layers = {{"about", "说明"},   {"massing", "体量和比例"}, {"sequence", "操作序列"},  {"edges", "边和面"},
                    {"seams", "分缝和细节"}, {"surface", "表面"},     {"grounding", "落地和尺度"}, {"recognition", "判据"}};
        for (const StyleText& t : kFormTexts) s.texts.push_back({t.name, t.text});
        s.peopleFields = {"references"};
        s.schemaHint = "describe_style kind=form name=schema";
        s.userFolder = "form_styles";
        s.layerNotSet = " not set (the neutral defaults)";
        // Card 61D: a mix keeps the heaviest language's operations and adds each lighter one's own (an operation the
        // heaviest has none of, a quarter share or more): shaping moves before its first rounding, roundings and grooves at
        // the end, as the modeling logic goes (relations, masses, details). Not when the sequence is taken whole from one.
        s.afterMix = [](const std::vector<std::pair<Json, double>>& styles, const Mix& m, Json& out) {
            if (styles.size() < 2 || m.layerFrom.count("sequence") || m.layerFrom.count("操作序列")) return;
            const Json* seq = layerOf(styles.front().first, "sequence");
            const Json* baseOps = seq ? seq->get("ops") : nullptr;
            Json ops = baseOps && baseOps->isArray() ? *baseOps : Json::array();
            std::set<std::string> have;
            for (const Json& o : ops.items) have.insert(o.str("op"));
            bool added = false;
            for (size_t i = 1; i < styles.size(); ++i) {
                if (styles[i].second < 0.2) continue;
                const Json* sq = layerOf(styles[i].first, "sequence");
                const Json* os = sq ? sq->get("ops") : nullptr;
                if (!os || !os->isArray()) continue;
                const std::string from = styles[i].first.str("id", "own");
                for (const Json& o : os->items) {
                    const std::string op = o.str("op");
                    // The heaviest's body and stance stay (61F: a lighter one's `body` would remake the whole shape, not add to it).
                    if (op.empty() || have.count(op) || op == "proportion" || op == "stand" || op == "body") continue;
                    if (const dn::form::MoveKind* k = dn::form::moveKind(op); !k || !k->made) continue;  // a move not made would only add a gap
                    Json c = o;
                    c.set("optional", Json::boolean(true));
                    c.set("name", Json::string(o.str("name", op) + " (" + from + ")"));
                    c.set("_from", Json::string(from + " " + std::to_string(int(std::lround(100 * styles[i].second))) + "%"));
                    // Shaping moves (ribs, bosses, plates, holes) go in before the heaviest's first rounding, so its fillets
                    // soften their edges too (scoring 61D: ribs added after the soft fillet left 95 % hard edges); the
                    // lighter one's own roundings and grooves go at the end.
                    size_t at = ops.items.size();
                    // (A language that rounds first and details after, as the restrained one, keeps its order: the added
                    // moves go at its end.)
                    if (op != "fillet" && op != "chamfer" && op != "groove")
                        for (size_t k = 1; k < ops.items.size(); ++k)
                            if (const std::string ko = ops.items[k].str("op"), kp = ops.items[k - 1].str("op");
                                (ko == "fillet" || ko == "chamfer") && kp != "fillet" && kp != "chamfer" && !ops.items[k].get("_from")) {
                                at = k;
                                break;
                            }
                    ops.items.insert(ops.items.begin() + long(at), c);
                    have.insert(op);
                    added = true;
                }
            }
            if (!added) return;
            Json s2 = layerOf(out, "sequence") ? *layerOf(out, "sequence") : Json::object();
            s2.set("ops", ops);
            out.set("sequence", s2);
        };
        return s;
    }());
    return L;
}

const Library& forms() { return formsMutable(); }

std::string describeForm(const Json& style)
{
    std::string s = forms().describe(style);
    s += "\nLengths are shares of the shape's own size (0.1: a tenth of its smallest dimension); angles in degrees. Use it: "
         "FormStyle Style=" + style.str("id", "...") +
         " on a selected solid (Steps=N stops after step N), the Form Style node (form.style) into Apply Form Style (form.apply), "
         "or intent op=form_style; check style_fit measures recognition.criteria on the result.";
    return s;
}

}  // namespace dn::style
