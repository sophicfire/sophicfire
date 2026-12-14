// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50A: component types (ComponentType.h). The library is data/arch_components/*.json built in as text
// (generated/core/ArchComponentsData.inc, CMakeLists.txt); the format is data/arch_components/schema.json.
#include "core/arch/ComponentType.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <set>
#include <unordered_map>

#include "core/Document.h"
#include "core/NamedItems.h"
#include "core/arch/ArchObject.h"
#include "core/arch/PlacementModel.h"  // card 50D: placed components are users too
#include "opennurbs.h"

namespace dn::component {

namespace {

struct TypeText {
    const char* name;
    const char* text;
};
const TypeText kTexts[] = {
#include "core/ArchComponentsData.inc"
};

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// Any case, without underscores and dashes: "FrameWidth" and "frame_width" are the same key.
std::string squash(const std::string& s)
{
    std::string out;
    for (char c : s)
        if (c != '_' && c != '-') out += char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.10g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

// Edits from a to b, two letters swapped counting as one ("kidn" is nearer kind than id).
size_t editDistance(const std::string& a, const std::string& b)
{
    std::vector<std::vector<size_t>> d(a.size() + 1, std::vector<size_t>(b.size() + 1));
    for (size_t i = 0; i <= a.size(); ++i) d[i][0] = i;
    for (size_t j = 0; j <= b.size(); ++j) d[0][j] = j;
    for (size_t i = 1; i <= a.size(); ++i)
        for (size_t j = 1; j <= b.size(); ++j) {
            d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
        }
    return d[a.size()][b.size()];
}

// The nearest of `names` to `k` (empty when none is near).
std::string nearest(const std::string& k, const std::vector<std::string>& names)
{
    std::string best;
    size_t bestD = std::max<size_t>(3, k.size() / 3 + 1);
    for (const auto& n : names) {
        const size_t d = editDistance(squash(k), squash(n));
        if (d < bestD) bestD = d, best = n;
    }
    return best;
}

std::string listOf(const std::vector<std::string>& v, const char* sep = ", ")
{
    std::string s;
    for (const auto& x : v) s += (s.empty() ? "" : sep) + x;
    return s;
}

std::vector<std::string> fieldNames(const Json& spec)
{
    std::vector<std::string> out;
    for (const auto& [k, v] : spec.fields)
        if (!k.empty() && k[0] != '_') out.push_back(k);
    return out;
}

struct Library {
    std::vector<std::string> ids;
    std::map<std::string, std::string> texts;
    std::map<std::string, TypePtr> types;
    std::vector<std::string> errors;
};

const Library& lib();
const Json& schemaJson();

// ---- checking

bool typeOk(const std::string& type, const Json& v)
{
    if (type == "boolean") return v.isBool();
    if (type == "choice") return v.isString();
    return v.isNumber();  // length, number, integer, angle
}

std::string typeWords(const std::string& type, const std::vector<std::string>& choices = {})
{
    if (type == "boolean") return "true or false";
    if (type == "choice") return choices.empty() ? std::string("a word") : "one of " + listOf(choices);
    if (type == "integer") return "a whole number";
    if (type == "length") return "a length in millimetres";
    if (type == "angle") return "an angle in degrees";
    return "a number";
}

std::vector<std::string> stringsOf(const Json* a)
{
    std::vector<std::string> out;
    if (a && a->isArray())
        for (const auto& x : a->items)
            if (x.isString()) out.push_back(x.s);
    return out;
}

void checkFields(const Json& v, const Json& spec, const std::string& path, const std::string& what, std::vector<std::string>& out)
{
    const std::vector<std::string> names = fieldNames(spec);
    for (const auto& [k, x] : v.fields) {
        if (!k.empty() && k[0] == '_') continue;
        if (spec.get(k)) continue;
        const std::string near = nearest(k, names);
        out.push_back((path.empty() ? k : path + "." + k) + ": no such field" + (near.empty() ? std::string() : " (did you mean " + near + "?)") + "; " +
                      what + " has " + listOf(names));
    }
    for (const std::string& n : names)
        if (spec.get(n)->flag("required") && !v.get(n)) out.push_back((path.empty() ? n : path + "." + n) + ": missing (" + spec.get(n)->str("what") + ")");
}

void checkParam(const std::string& key, const Json& p, std::vector<std::string>& out)
{
    const Json& S = schemaJson();
    const std::string path = "params." + key;
    if (!p.isObject()) {
        out.push_back(path + ": a parameter {\"type\": ..., \"default\": ...}");
        return;
    }
    const Json* spec = S.get("param");
    if (!spec) return;
    checkFields(p, *spec, path, "a parameter", out);
    const std::string type = p.str("type");
    const auto types = stringsOf(spec->get("type") ? spec->get("type")->get("values") : nullptr);
    if (p.get("type") && std::find(types.begin(), types.end(), type) == types.end()) {
        out.push_back(path + ".type: \"" + type + "\" is not one of " + listOf(types));
        return;
    }
    const auto choices = stringsOf(p.get("choices"));
    if (type == "choice" && choices.empty()) out.push_back(path + ".choices: a choice needs its words [\"...\", ...]");
    if (type != "choice" && p.get("choices")) out.push_back(path + ".choices: only a choice has choices");
    for (const char* mm : {"min", "max"})
        if (const Json* m = p.get(mm); m && !m->isNumber()) out.push_back(path + "." + mm + ": a number");
    const Json* d = p.get("default");
    if (!d) return;
    if (!typeOk(type, *d)) {
        out.push_back(path + ".default: " + typeWords(type, choices));
        return;
    }
    if (type == "choice" && std::find(choices.begin(), choices.end(), d->s) == choices.end())
        out.push_back(path + ".default: \"" + d->s + "\" is not one of " + listOf(choices));
    if (type == "integer" && std::abs(d->n - std::round(d->n)) > 1e-9) out.push_back(path + ".default: a whole number (not " + num(d->n) + ")");
    if (d->isNumber()) {
        if (const Json* m = p.get("min"); m && m->isNumber() && d->n < m->n) out.push_back(path + ".default: " + num(d->n) + " is less than its min " + num(m->n));
        if (const Json* m = p.get("max"); m && m->isNumber() && d->n > m->n) out.push_back(path + ".default: " + num(d->n) + " is more than its max " + num(m->n));
    }
}

void checkRecipe(const Json& t, std::vector<std::string>& out)
{
    const Json* r = t.get("recipe");
    if (!r) return;
    if (!r->isObject()) {
        out.push_back("recipe: {\"builder\": ..., \"args\": {...}}");
        return;
    }
    const Json& S = schemaJson();
    const Json* builders = S.get("builders");
    const std::vector<std::string> names = builders ? fieldNames(*builders) : std::vector<std::string>{};
    for (const auto& [k, v] : r->fields)
        if (k != "builder" && k != "args" && (k.empty() || k[0] != '_')) {
            const std::string near = nearest(k, {"builder", "args"});
            out.push_back("recipe." + k + ": no such field" + (near.empty() ? std::string() : " (did you mean " + near + "?)") + "; a recipe has builder, args");
        }
    const std::string b = r->str("builder");
    const Json* spec = builders ? builders->get(b) : nullptr;
    if (!spec) {
        const std::string near = nearest(b, names);
        out.push_back("recipe.builder: " + (b.empty() ? std::string("missing") : "\"" + b + "\" is no builder") + (near.empty() ? std::string() : " (did you mean " + near + "?)") +
                      "; the builders: " + listOf(names));
        return;
    }
    const Json* argSpec = spec->get("args");
    const std::vector<std::string> argNames = argSpec ? fieldNames(*argSpec) : std::vector<std::string>{};
    const Json* args = r->get("args");
    if (!args || !args->isObject()) {
        out.push_back("recipe.args: {argument: \"$param\" or a value}; " + b + " takes " + listOf(argNames));
        return;
    }
    const Json* params = t.get("params");
    for (const auto& [k, v] : args->fields) {
        if (!k.empty() && k[0] == '_') continue;
        const Json* a = argSpec ? argSpec->get(k) : nullptr;
        const std::string path = "recipe.args." + k;
        if (!a) {
            const std::string near = nearest(k, argNames);
            out.push_back(path + ": " + b + " has no argument " + k + (near.empty() ? std::string() : " (did you mean " + near + "?)") + "; it takes " + listOf(argNames));
            continue;
        }
        const std::string at = a->str("type");
        const auto achoices = stringsOf(a->get("choices"));
        if (v.isString() && !v.s.empty() && v.s[0] == '$') {
            const std::string pk = v.s.substr(1);
            const Json* p = params && params->isObject() ? params->get(pk) : nullptr;
            if (!p) {
                const std::string near = params ? nearest(pk, fieldNames(*params)) : std::string();
                out.push_back(path + ": \"" + v.s + "\" is no parameter of this type" + (near.empty() ? std::string() : " (did you mean $" + near + "?)"));
                continue;
            }
            const std::string pt = p->str("type");
            const bool numeric = pt == "length" || pt == "number" || pt == "integer" || pt == "angle";
            const bool fits = pt == at || (at == "number" && numeric);
            if (!fits) {
                out.push_back(path + ": " + b + "'s " + k + " is " + typeWords(at, achoices) + ", but parameter " + pk + " is a " + pt);
                continue;
            }
            if (at == "choice")
                for (const auto& c : stringsOf(p->get("choices")))
                    if (std::find(achoices.begin(), achoices.end(), c) == achoices.end())
                        out.push_back(path + ": parameter " + pk + "'s choice \"" + c + "\" is not one of " + b + "'s " + listOf(achoices));
            continue;
        }
        if (!typeOk(at, v)) {
            out.push_back(path + ": " + typeWords(at, achoices) + ", or \"$parameter\"");
            continue;
        }
        if (at == "choice" && std::find(achoices.begin(), achoices.end(), v.s) == achoices.end())
            out.push_back(path + ": \"" + v.s + "\" is not one of " + listOf(achoices));
    }
    for (const std::string& n : argNames)
        if (!args->get(n) && !argSpec->get(n)->flag("optional")) out.push_back("recipe.args." + n + ": missing (" + b + " needs it: " + typeWords(argSpec->get(n)->str("type")) + ")");
}

}  // namespace

bool usableId(const std::string& id)
{
    if (id.empty() || id.size() > 64 || id.front() == '-' || id.back() == '-') return false;
    for (char c : id)
        if (!(std::islower(static_cast<unsigned char>(c)) || std::isdigit(static_cast<unsigned char>(c)) || c == '-')) return false;
    return true;
}

std::vector<std::string> validate(const Json& t)
{
    std::vector<std::string> out;
    if (!t.isObject()) return {"a component type is a JSON object {\"id\": ..., \"kind\": ..., ...}"};
    const Json& S = schemaJson();
    const Json* top = S.get("top");
    if (!top) return {"the format (schema.json) is missing"};
    checkFields(t, *top, "", "a type", out);
    for (const char* k : {"id", "name", "name_zh", "describe", "describe_zh", "duplicated_from"})
        if (const Json* v = t.get(k); v && !v->isString()) out.push_back(std::string(k) + ": a text (\"...\")");
    if (const Json* id = t.get("id"); id && id->isString() && !usableId(id->s))
        out.push_back("id: \"" + id->s + "\" must be lower case letters, digits and - (\"arch-window\")");
    for (const char* k : {"kind", "origin", "family"})
        if (const Json* v = t.get(k)) {
            const auto vals = stringsOf(top->get(k) ? top->get(k)->get("values") : nullptr);
            if (!v->isString() || std::find(vals.begin(), vals.end(), v->s) == vals.end())
                out.push_back(std::string(k) + ": " + (v->isString() ? "\"" + v->s + "\"" : std::string("that")) + " is not one of " + listOf(vals));
        }
    // Card 49B: other names (a style's elements.list), each a text.
    if (const Json* al = t.get("aliases")) {
        bool ok = al->isArray();
        if (ok)
            for (const Json& x : al->items) ok = ok && x.isString() && !x.s.empty();
        if (!ok) out.push_back("aliases: a list of names [\"ionic\", \"爱奥尼\"]");
    }
    const Json* params = t.get("params");
    if (params && !params->isObject()) out.push_back("params: {key: {\"type\": ..., \"default\": ...}, ...}");
    if (params && params->isObject())
        for (const auto& [k, p] : params->fields) {
            if (!k.empty() && k[0] == '_') continue;
            bool okKey = !k.empty() && std::islower(static_cast<unsigned char>(k[0]));
            for (char c : k) okKey = okKey && (std::islower(static_cast<unsigned char>(c)) || std::isdigit(static_cast<unsigned char>(c)) || c == '_');
            if (!okKey) out.push_back("params." + k + ": a key is lower case words with _ (\"frame_width\")");
            checkParam(k, p, out);
        }
    if (const Json* inst = t.get("instance")) {
        if (!inst->isArray()) {
            out.push_back("instance: a list of parameter keys [\"width\", ...]");
        } else {
            const std::vector<std::string> keys = params && params->isObject() ? fieldNames(*params) : std::vector<std::string>{};
            for (size_t i = 0; i < inst->items.size(); ++i) {
                const Json& k = inst->items[i];
                if (!k.isString()) {
                    out.push_back("instance[" + std::to_string(i) + "]: a parameter key");
                } else if (std::find(keys.begin(), keys.end(), k.s) == keys.end()) {
                    const std::string near = nearest(k.s, keys);
                    out.push_back("instance[" + std::to_string(i) + "]: \"" + k.s + "\" is no parameter" + (near.empty() ? std::string() : " (did you mean " + near + "?)") +
                                  "; the parameters: " + listOf(keys));
                }
            }
        }
    }
    checkRecipe(t, out);
    return out;
}

const char* paramKindName(ParamKind k)
{
    switch (k) {
    case ParamKind::Length: return "length";
    case ParamKind::Number: return "number";
    case ParamKind::Integer: return "integer";
    case ParamKind::Angle: return "angle";
    case ParamKind::Choice: return "choice";
    case ParamKind::Boolean: return "boolean";
    }
    return "number";
}

const Param* Type::param(const std::string& key) const
{
    for (const auto& p : params)
        if (p.key == key) return &p;
    return nullptr;
}
bool Type::overridable(const std::string& key) const { return std::find(instance.begin(), instance.end(), key) != instance.end(); }
const Arg* Type::arg(const std::string& name) const
{
    for (const auto& a : args)
        if (a.name == name) return &a;
    return nullptr;
}

bool read(const Json& json, Type& out, std::string& why)
{
    const auto errors = validate(json);
    if (!errors.empty()) {
        why = listOf(errors, "\n");
        return false;
    }
    Type t;
    t.json = json;
    t.id = json.str("id");
    t.kind = json.str("kind");
    t.name = json.str("name");
    t.nameZh = json.str("name_zh");
    t.describe = json.str("describe");
    t.describeZh = json.str("describe_zh");
    t.origin = json.str("origin");
    t.duplicatedFrom = json.str("duplicated_from");
    t.family = json.str("family");  // card 49B
    t.aliases = stringsOf(json.get("aliases"));
    for (const auto& [k, p] : json.get("params")->fields) {
        if (!k.empty() && k[0] == '_') continue;
        Param q;
        q.key = k;
        const std::string ty = p.str("type");
        q.kind = ty == "length" ? ParamKind::Length : ty == "integer" ? ParamKind::Integer : ty == "angle" ? ParamKind::Angle : ty == "choice" ? ParamKind::Choice
                 : ty == "boolean" ? ParamKind::Boolean : ParamKind::Number;
        q.choices = stringsOf(p.get("choices"));
        const Json* d = p.get("default");
        if (q.kind == ParamKind::Choice) q.def = double(std::find(q.choices.begin(), q.choices.end(), d->s) - q.choices.begin());
        else if (q.kind == ParamKind::Boolean) q.def = d->b ? 1 : 0;
        else q.def = d->n;
        if (const Json* m = p.get("min")) q.hasMin = true, q.min = m->n;
        if (const Json* m = p.get("max")) q.hasMax = true, q.max = m->n;
        q.what = p.str("what");
        q.whatZh = p.str("what_zh");
        t.params.push_back(std::move(q));
    }
    t.instance = stringsOf(json.get("instance"));
    const Json* r = json.get("recipe");
    t.builder = r->str("builder");
    for (const auto& [k, v] : r->get("args")->fields) {
        if (!k.empty() && k[0] == '_') continue;
        Arg a;
        a.name = k;
        if (v.isString() && !v.s.empty() && v.s[0] == '$') a.param = v.s.substr(1);
        else a.fixed = v;
        t.args.push_back(std::move(a));
    }
    out = std::move(t);
    return true;
}

namespace {

int kindRank(const std::string& k)
{
    static const char* order[] = {"window", "door", "opening", "frame", "louvre", "grille", "screen", "stair"};
    for (int i = 0; i < 8; ++i)
        if (k == order[i]) return i;
    return 99;
}

const Json& schemaJson()
{
    static Json S;
    static std::string err;
    static std::once_flag once;
    std::call_once(once, [] {
        for (const TypeText& t : kTexts)
            if (std::string(t.name) == "schema") {
                if (auto v = json::parse(t.text, &err)) S = *v;
            }
    });
    return S;
}

const Library& lib()
{
    static Library L;
    static std::once_flag types;
    std::call_once(types, [] {
        for (const TypeText& t : kTexts) {
            if (std::string(t.name) == "schema") continue;
            std::string why;
            auto v = json::parse(t.text, &why);
            if (!v) {
                L.errors.push_back(std::string(t.name) + ".json: " + why);
                continue;
            }
            auto ty = std::make_shared<Type>();
            if (!read(*v, *ty, why)) {
                L.errors.push_back(std::string(t.name) + ".json: " + why);
                continue;
            }
            if (ty->id != t.name) L.errors.push_back(std::string(t.name) + ".json: its id is \"" + ty->id + "\" (the file is named after the id)");
            L.texts[ty->id] = t.text;
            L.types[ty->id] = ty;
        }
        for (const auto& [id, t] : L.types) L.ids.push_back(id);
        std::stable_sort(L.ids.begin(), L.ids.end(), [](const std::string& a, const std::string& b) {
            const int ka = kindRank(L.types[a]->kind), kb = kindRank(L.types[b]->kind);
            return ka != kb ? ka < kb : a < b;
        });
    });
    return L;
}

// Document types parsed once per text.
TypePtr parsedText(const std::string& text, std::string* why)
{
    static std::mutex mu;
    static std::unordered_map<std::string, TypePtr> cache;
    {
        std::lock_guard<std::mutex> lock(mu);
        if (auto it = cache.find(text); it != cache.end()) return it->second;
    }
    std::string err;
    auto v = json::parse(text, &err);
    auto t = std::make_shared<Type>();
    if (!v || !read(*v, *t, err)) {
        if (why) *why = err;
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(mu);
    if (cache.size() > 512) cache.clear();
    cache[text] = t;
    return t;
}

}  // namespace

const Json& schema() { return schemaJson(); }

std::vector<std::string> kinds()
{
    const Json* top = schema().get("top");
    return stringsOf(top && top->get("kind") ? top->get("kind")->get("values") : nullptr);
}

std::vector<std::string> builders()
{
    const Json* b = schema().get("builders");
    return b ? fieldNames(*b) : std::vector<std::string>{};
}

std::vector<std::string> libraryIds() { return lib().ids; }
TypePtr library(const std::string& id)
{
    const auto& L = lib();
    auto it = L.types.find(id);
    return it == L.types.end() ? nullptr : it->second;
}
std::string libraryText(const std::string& id)
{
    const auto& L = lib();
    auto it = L.texts.find(id);
    return it == L.texts.end() ? std::string() : it->second;
}
const std::vector<std::string>& libraryErrors() { return lib().errors; }

TypePtr find(const Document* doc, const std::string& id, std::string* why)
{
    if (doc) {
        bool found = false;
        const std::string text = documentTextValue(*doc, kTextPrefix + id, &found);
        if (found && !text.empty()) {
            std::string err;
            TypePtr t = parsedText(text, &err);
            if (!t && why) *why = "the document's type " + id + " is not right: " + err;
            return t;
        }
    }
    TypePtr t = library(id);
    if (!t && why) {
        const std::string near = nearest(id, allIds(doc));
        *why = "there is no component type " + id + (near.empty() ? std::string() : " (did you mean " + near + "?)") + " (ComponentType List shows them)";
    }
    return t;
}

bool inDocument(const Document& doc, const std::string& id)
{
    bool found = false;
    documentTextValue(doc, kTextPrefix + id, &found);
    return found;
}

std::vector<std::string> documentIds(const Document& doc)
{
    std::vector<std::string> out;
    const std::string prefix = kTextPrefix;
    for (const auto& [k, v] : doc.named().documentText)
        if (k.rfind(prefix, 0) == 0 && k.size() > prefix.size() && !v.empty()) out.push_back(k.substr(prefix.size()));
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> allIds(const Document* doc)
{
    std::vector<std::string> out = libraryIds();
    if (doc)
        for (const auto& id : documentIds(*doc))
            if (!library(id)) out.push_back(id);
    return out;
}

// ---- values

double Values::get(const std::string& k, double fallback) const
{
    auto it = num.find(k);
    return it == num.end() ? fallback : it->second;
}
std::string Values::str(const std::string& k, const std::string& fallback) const
{
    auto it = text.find(k);
    return it == text.end() ? fallback : it->second;
}

FromMm unitsPerMm(double perMm)
{
    return [perMm](double v) { return v * perMm; };
}

Values defaults(const Type& t, const FromMm& fromMm)
{
    Values v;
    for (const Param& p : t.params) {
        if (p.kind == ParamKind::Length) v.num[p.key] = fromMm(p.def);
        else v.num[p.key] = p.def;
        if (p.kind == ParamKind::Choice) v.text[p.key] = p.choiceText();
    }
    return v;
}

Values arguments(const Type& t, const Values& params, const FromMm& fromMm)
{
    Values out;
    const Json* spec = schema().get("builders") ? schema().get("builders")->get(t.builder) : nullptr;
    const Json* argSpec = spec ? spec->get("args") : nullptr;
    for (const Arg& a : t.args) {
        if (!a.param.empty()) {
            if (auto it = params.num.find(a.param); it != params.num.end()) out.num[a.name] = it->second;
            if (auto it = params.text.find(a.param); it != params.text.end()) out.text[a.name] = it->second;
            continue;
        }
        const std::string at = argSpec && argSpec->get(a.name) ? argSpec->get(a.name)->str("type") : std::string();
        if (a.fixed.isBool()) out.num[a.name] = a.fixed.b ? 1 : 0;
        else if (a.fixed.isNumber()) out.num[a.name] = at == "length" ? fromMm(a.fixed.n) : a.fixed.n;
        else if (a.fixed.isString()) out.text[a.name] = a.fixed.s;
    }
    return out;
}

int argChoice(const Type& t, const Values& args, const std::string& arg)
{
    const Json* spec = schema().get("builders") ? schema().get("builders")->get(t.builder) : nullptr;
    const Json* a = spec && spec->get("args") ? spec->get("args")->get(arg) : nullptr;
    const auto choices = stringsOf(a ? a->get("choices") : nullptr);
    const std::string v = args.str(arg);
    for (size_t i = 0; i < choices.size(); ++i)
        if (choices[i] == v) return int(i);
    return -1;
}

// ---- changing a document's types

namespace {
bool fail(std::string* why, const std::string& s)
{
    if (why) *why = s;
    return false;
}
}  // namespace

bool store(Document& doc, const Type& t, const std::string& step, std::string* why)
{
    Type check;
    std::string err;
    if (!read(t.json, check, err)) return fail(why, "the type is not right:\n" + err);
    doc.changeDocumentText(kTextPrefix + t.id, json::write(t.json, 2), step);
    return true;
}

bool edit(Document& doc, const std::string& id, const std::vector<std::pair<std::string, std::string>>& changes, double perMm, const std::string& step,
          std::string* why, std::vector<std::string>* said)
{
    std::string err;
    TypePtr t = find(&doc, id, &err);
    if (!t) return fail(why, err);
    if (changes.empty()) return fail(why, "give what to change: key=value (ComponentType Describe=" + id + " lists the keys)");
    Json j = t->json;
    Json* params = const_cast<Json*>(j.get("params"));
    std::vector<std::string> keys{"name", "name_zh", "describe", "describe_zh"};
    for (const Param& p : t->params) keys.push_back(p.key);
    for (const auto& [typed, text] : changes) {
        std::string key;
        for (const auto& k : keys)
            if (squash(k) == squash(typed)) key = k;
        if (key.empty()) {
            const std::string near = nearest(typed, keys);
            return fail(why, id + " has no parameter " + typed + (near.empty() ? std::string() : " (did you mean " + near + "?)") + "; it has " + listOf(keys));
        }
        if (key == "name" || key == "name_zh" || key == "describe" || key == "describe_zh") {
            if (said) said->push_back(key + ": \"" + j.str(key) + "\" -> \"" + text + "\"");
            j.set(key, Json::string(text));
            continue;
        }
        const Param* p = t->param(key);
        Json* pj = const_cast<Json*>(params->get(key));
        const std::string l = lower(text);
        Json value;
        std::string was, now;
        if (p->kind == ParamKind::Choice) {
            std::string pick;
            for (const auto& c : p->choices)
                if (!l.empty() && lower(c).rfind(l, 0) == 0) {
                    pick = c;
                    break;
                }
            if (pick.empty()) return fail(why, id + "'s " + key + " is one of " + listOf(p->choices) + " (not \"" + text + "\")");
            was = p->choiceText(), now = pick;
            value = Json::string(pick);
        } else if (p->kind == ParamKind::Boolean) {
            bool b = false;
            if (l == "yes" || l == "true" || l == "on" || l == "1") b = true;
            else if (l == "no" || l == "false" || l == "off" || l == "0") b = false;
            else return fail(why, id + "'s " + key + " is Yes or No (not \"" + text + "\")");
            was = p->def != 0 ? "Yes" : "No", now = b ? "Yes" : "No";
            value = Json::boolean(b);
        } else {
            char* end = nullptr;
            const double v = std::strtod(text.c_str(), &end);
            if (text.empty() || !end || *end != 0 || !std::isfinite(v)) return fail(why, id + "'s " + key + " is " + typeWords(paramKindName(p->kind)) + " (not \"" + text + "\")");
            double stored = v;
            if (p->kind == ParamKind::Length) {
                stored = perMm > 0 ? v / perMm : v;
                stored = std::round(stored * 1e6) / 1e6;
            }
            if (p->kind == ParamKind::Integer && std::abs(stored - std::round(stored)) > 1e-9) return fail(why, id + "'s " + key + " is a whole number (not " + text + ")");
            if (p->hasMin && stored < p->min - 1e-9) return fail(why, id + "'s " + key + " must be at least " + num(p->min) + (p->kind == ParamKind::Length ? " mm" : ""));
            if (p->hasMax && stored > p->max + 1e-9) return fail(why, id + "'s " + key + " must be at most " + num(p->max) + (p->kind == ParamKind::Length ? " mm" : ""));
            const char* unit = p->kind == ParamKind::Length ? " mm" : p->kind == ParamKind::Angle ? " deg" : "";
            was = num(p->def) + unit, now = num(stored) + unit;
            value = Json::number(stored);
        }
        pj->set("default", value);
        if (said) said->push_back(key + ": " + was + " -> " + now);
    }
    j.set("origin", Json::string("document"));
    Type nt;
    if (!read(j, nt, err)) return fail(why, err);
    return store(doc, nt, step, why);
}

bool duplicate(Document& doc, const std::string& id, const std::string& newId, const std::string& name, const std::string& step, std::string* why)
{
    std::string err;
    TypePtr t = find(&doc, id, &err);
    if (!t) return fail(why, err);
    if (!usableId(newId)) return fail(why, "a new id is lower case letters, digits and - (\"wide-window\"), not \"" + newId + "\"");
    if (find(&doc, newId)) return fail(why, "there is a type " + newId + " already");
    Json j = t->json;
    j.set("id", Json::string(newId));
    j.set("name", Json::string(name.empty() ? t->name + " (copy)" : name));
    if (name.empty()) j.set("name_zh", Json::string(t->nameZh + "（副本）"));
    j.set("origin", Json::string("document"));
    j.set("duplicated_from", Json::string(id));
    Type nt;
    if (!read(j, nt, err)) return fail(why, err);
    return store(doc, nt, step, why);
}

bool reset(Document& doc, const std::string& id, const std::string& step, std::string* why)
{
    if (!inDocument(doc, id)) return fail(why, id + " is not one of this document's own types");
    if (!library(id) && !users(doc, id).empty())
        return fail(why, id + " is used by " + std::to_string(users(doc, id).size()) + " objects and is not in the library: give them another type first");
    doc.changeDocumentText(kTextPrefix + id, "", step);
    return true;
}

const char* defaultArchType(bool door) { return door ? "arch-door" : "arch-window"; }

std::vector<ObjectId> users(const Document& doc, const std::string& id)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects()) {
        const arch::Kind k = arch::kindOf(o);
        if (k != arch::Kind::Door && k != arch::Kind::Window) continue;
        const auto d = arch::dataOf(o);
        if (d && d->params.str("type", defaultArchType(k == arch::Kind::Door)) == id) out.push_back(o.id);
    }
    // Card 50D: placed components (on solids, Sketch walls, masses) use their type too.
    for (const Object& o : doc.objects())
        if (o.geometry && !arch::isArch(o))
            if (auto i = place::detail::instanceOf(*o.geometry); i && i->type == id) out.push_back(o.id);
    return out;
}

// ---- the 3dm file

void writeTypes(const Document& doc, ONX_Model& model)
{
    std::set<std::string> written;
    const std::string prefix = kTextPrefix;
    for (const auto& [k, v] : doc.named().documentText) {
        if (k.rfind(prefix, 0) != 0 || v.empty()) continue;
        model.SetDocumentUserString(ON_wString(ON_String(k.c_str())), ON_wString(ON_String(v.c_str())));
        written.insert(k.substr(prefix.size()));
    }
    // The library types the document's objects use (only those that name one), as they are now.
    for (const Object& o : doc.objects()) {
        const arch::Kind k = arch::kindOf(o);
        if (k != arch::Kind::Door && k != arch::Kind::Window) continue;
        const auto d = arch::dataOf(o);
        const std::string id = d ? d->params.str("type") : std::string();
        if (id.empty() || written.count(id)) continue;
        TypePtr t = library(id);
        if (!t) continue;
        Json j = t->json;
        j.set("origin", Json::string("library"));
        model.SetDocumentUserString(ON_wString(ON_String((prefix + id).c_str())), ON_wString(ON_String(json::write(j, 2).c_str())));
        written.insert(id);
    }
}

void readTypes(Document& doc, const ONX_Model& model)
{
    ON_ClassArray<ON_UserString> strings;
    model.GetDocumentUserStrings(strings);
    const std::string prefix = kTextPrefix;
    for (int i = 0; i < strings.Count(); ++i) {
        const ON_String k8(strings[i].m_key), v8(strings[i].m_string_value);
        const std::string k = k8.Array() ? k8.Array() : "", v = v8.Array() ? v8.Array() : "";
        if (k.rfind(prefix, 0) != 0 || k.size() == prefix.size() || v.empty()) continue;
        setDocumentText(doc, k, v);
    }
}

// ---- text

std::string oneLine(const Type& t)
{
    return t.id + " (" + t.kind + "): " + t.name + " / " + t.nameZh + " - " + t.describe;
}

std::string describe(const Type& t, const Document* doc, double perMm, const std::string& unitName)
{
    std::string s = t.id + ": " + t.name + " / " + t.nameZh + "\n";
    s += "  kind: " + t.kind + "\n";
    // Card 49B: a style component's family and the names a style may give it.
    if (!t.family.empty()) s += "  family: " + t.family + (t.aliases.empty() ? std::string() : "; also called " + listOf(t.aliases)) + "\n";
    s += "  " + t.describe + "\n";
    if (!t.describeZh.empty()) s += "  " + t.describeZh + "\n";
    std::string where = "library (data/arch_components/" + t.id + ".json)";
    if (doc && inDocument(*doc, t.id)) {
        where = t.origin == "library" ? "this document (the library's type as it was saved with the file)"
                : library(t.id)         ? "this document (edited here; the library's own is unchanged: ComponentType Reset=" + t.id + ")"
                                        : "this document (its own" + (t.duplicatedFrom.empty() ? std::string() : ", duplicated from " + t.duplicatedFrom) + ")";
    }
    s += "  where: " + where + "\n";
    s += "  parameters (default; * an instance may set it):\n";
    for (const Param& p : t.params) {
        std::string v;
        switch (p.kind) {
        case ParamKind::Length:
            v = perMm > 0 && std::abs(perMm - 1) > 1e-12 ? num(p.def * perMm) + " " + unitName + " (" + num(p.def) + " mm)" : num(p.def) + " mm";
            break;
        case ParamKind::Angle: v = num(p.def) + " deg"; break;
        case ParamKind::Choice: v = p.choiceText() + " (" + listOf(p.choices, " | ") + ")"; break;
        case ParamKind::Boolean: v = p.def != 0 ? "Yes" : "No"; break;
        default: v = num(p.def); break;
        }
        s += std::string("    ") + (t.overridable(p.key) ? "* " : "  ") + p.key + " = " + v + " [" + paramKindName(p.kind) + "]" + (p.what.empty() ? "" : " - " + p.what) +
             (p.whatZh.empty() ? "" : " / " + p.whatZh) + "\n";
    }
    s += "  recipe: " + t.builder + "(";
    bool first = true;
    for (const Arg& a : t.args) {
        s += std::string(first ? "" : ", ") + a.name + "=" + (a.param.empty() ? json::write(a.fixed) : "$" + a.param);
        first = false;
    }
    s += ")\n";
    if (const Json* b = schema().get("builders") ? schema().get("builders")->get(t.builder) : nullptr) s += "    " + b->str("what") + "\n";
    if (doc) {
        const auto u = users(*doc, t.id);
        s += "  used by " + std::to_string(u.size()) + (u.size() == 1 ? " object" : " objects") + " in this document\n";
    }
    return s;
}

}  // namespace dn::component
