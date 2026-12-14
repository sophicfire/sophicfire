// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CODEGEN (docs/commands/code_generators.md): code generators kept in the model (core/Generators.h).
#include "core/Generators.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>

#include "core/ActionLog.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"  // card CODEGEN2: the step end hook (inputs followed)
#include "core/Modifiers.h"
#include "core/NamedItems.h"
#include "core/ToolsFiles.h"
#include "core/nodes/NativePacks.h"  // sha256Hex

namespace dn::gen {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool same(const std::string& a, const std::string& b) { return lower(a) == lower(b); }
bool objectType(const std::string& t) { return t == "object" || t == "objects"; }
const char* const kTypes = "number, integer, boolean, text, point, list, object, objects";
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.10g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}
std::string uuidText(const ON_UUID& u)
{
    char b[48];
    ON_UuidToString(u, b);
    return b;
}
std::vector<double> numbersOf(const std::string& s, bool& clean)
{
    std::vector<double> out;
    std::string t = s;
    for (char& c : t)
        if (c == ',' || c == ';' || c == '[' || c == ']') c = ' ';
    std::istringstream in(t);
    std::string w;
    clean = true;
    while (in >> w) {
        char* end = nullptr;
        const double v = std::strtod(w.c_str(), &end);
        if (!end || *end || !std::isfinite(v)) {
            clean = false;
            continue;
        }
        out.push_back(v);
    }
    return out;
}
const std::set<std::string>& types()
{
    static const std::set<std::string> t = {"number", "integer", "boolean", "text", "point", "list", "object", "objects"};
    return t;
}
// Words a RunGenerator line uses for itself: not a parameter's name.
bool reservedName(const std::string& n)
{
    const std::string l = lower(n);
    return l == "name" || l == "id" || l == "list" || l == "code" || l == "params";
}
json::Value pointValue(double x, double y, double z) { return json::Value::array({json::Value::number(x), json::Value::number(y), json::Value::number(z)}); }

struct TrustState {
    Trust hooks;
    std::set<std::string> allowed;
};
TrustState& trustState()
{
    static TrustState s;
    return s;
}
Guard& guardFn()
{
    static Guard g;
    return g;
}
// Card CODEGEN2: runs being made again because an input changed (the step end hook): the selection is left alone.
bool& following()
{
    static bool f = false;
    return f;
}
ScriptRunner& runnerFn()
{
    static ScriptRunner r;
    return r;
}
// Card GENSLIDER: the last run's time, by "generator" and by "generator/run".
std::map<std::string, double>& runSeconds()
{
    static std::map<std::string, double> m;
    return m;
}

}  // namespace

// ---- what is kept ------------------------------------------------------------------------------------------------------

const Param* Generator::param(const std::string& n) const
{
    for (const Param& p : params)
        if (same(p.name, n)) return &p;
    return nullptr;
}

json::Value paramJson(const Param& p)
{
    json::Value o = json::Value::object();
    o.set("name", json::Value::string(p.name));
    o.set("type", json::Value::string(p.type));
    o.set("value", p.value);
    if (p.min) o.set("min", json::Value::number(*p.min));
    if (p.max) o.set("max", json::Value::number(*p.max));
    if (p.step) o.set("step", json::Value::number(*p.step));
    if (!p.about.empty()) o.set("about", json::Value::string(p.about));
    return o;
}

std::string storeText(const Store& s)
{
    json::Value root = json::Value::object();
    root.set("version", json::Value::number(1));
    json::Value gens = json::Value::array();
    for (const Generator& g : s.generators) {
        json::Value o = json::Value::object();
        o.set("name", json::Value::string(g.name));
        if (!g.about.empty()) o.set("about", json::Value::string(g.about));
        json::Value ps = json::Value::array();
        for (const Param& p : g.params) ps.push(paramJson(p));
        o.set("params", ps);
        o.set("sha256", json::Value::string(g.sha256));
        o.set("code", json::Value::string(g.code));
        gens.push(o);
    }
    root.set("generators", gens);
    json::Value runs = json::Value::array();
    for (const Run& r : s.runs) {
        json::Value o = json::Value::object();
        o.set("id", json::Value::string(r.id));
        o.set("generator", json::Value::string(r.generator));
        o.set("values", r.values);
        json::Value ids = json::Value::array();
        for (const ON_UUID& u : r.objects) ids.push(json::Value::string(uuidText(u)));
        o.set("objects", ids);
        if (!r.inputs.empty()) {
            json::Value ins = json::Value::array();
            for (const ON_UUID& u : r.inputs) ins.push(json::Value::string(uuidText(u)));
            o.set("inputs", ins);
        }
        if (!r.after.empty()) {
            json::Value after = json::Value::array();
            for (const auto& step : r.after) {
                json::Value lines = json::Value::array();
                for (const std::string& l : step) lines.push(json::Value::string(l));
                after.push(lines);
            }
            o.set("after", after);
        }
        runs.push(o);
    }
    root.set("runs", runs);
    root.set("next_run", json::Value::number(s.nextRun));
    return json::write(root);
}

Store readStore(const Document& doc)
{
    Store s;
    bool found = false;
    const std::string text = documentTextValue(doc, kKey, &found);
    if (!found || text.empty()) return s;
    const auto root = json::parse(text);
    if (!root || !root->isObject()) return s;
    if (const json::Value* gens = root->get("generators"); gens && gens->isArray())
        for (const json::Value& o : gens->items) {
            Generator g;
            g.name = o.str("name");
            g.about = o.str("about");
            g.code = o.str("code");
            g.sha256 = o.str("sha256");
            if (const json::Value* ps = o.get("params"); ps && ps->isArray())
                for (const json::Value& pj : ps->items)
                    if (auto p = paramFromJson(pj.str("name"), pj, nullptr)) g.params.push_back(*p);
            if (!g.name.empty()) s.generators.push_back(std::move(g));
        }
    if (const json::Value* runs = root->get("runs"); runs && runs->isArray())
        for (const json::Value& o : runs->items) {
            Run r;
            r.id = o.str("id");
            r.generator = o.str("generator");
            if (const json::Value* v = o.get("values"); v && v->isObject()) r.values = *v;
            if (const json::Value* ids = o.get("objects"); ids && ids->isArray())
                for (const json::Value& u : ids->items) r.objects.push_back(ON_UuidFromString(u.s.c_str()));
            if (const json::Value* ins = o.get("inputs"); ins && ins->isArray())
                for (const json::Value& u : ins->items) r.inputs.push_back(ON_UuidFromString(u.s.c_str()));
            if (const json::Value* after = o.get("after"); after && after->isArray())
                for (const json::Value& step : after->items) {
                    std::vector<std::string> lines;
                    for (const json::Value& l : step.items)
                        if (l.isString()) lines.push_back(l.s);
                    if (!lines.empty()) r.after.push_back(std::move(lines));
                }
            if (!r.id.empty()) s.runs.push_back(std::move(r));
        }
    s.nextRun = std::max(1, int(root->num("next_run", 1)));
    return s;
}

void writeStore(Document& doc, const Store& s, const std::string& step)
{
    doc.changeDocumentText(kKey, s.generators.empty() && s.runs.empty() ? std::string() : storeText(s), step);
}

const Generator* findGenerator(const Store& s, const std::string& name)
{
    for (const Generator& g : s.generators)
        if (same(g.name, name)) return &g;
    return nullptr;
}

const Run* runOfObject(const Store& s, const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return nullptr;
    for (const Run& r : s.runs)
        for (const ON_UUID& u : r.objects)
            if (u == o->uuid) return &r;
    return nullptr;
}

std::vector<ObjectId> runObjects(const Run& r, const Document& doc)
{
    std::vector<ObjectId> out;
    for (const ON_UUID& u : r.objects)
        if (const Object* o = doc.findUuid(u)) out.push_back(o->id);
    return out;
}

// ---- names, parameters, values -----------------------------------------------------------------------------------------

bool validName(const std::string& n)
{
    if (n.empty() || n.size() > 64 || !std::isalpha(static_cast<unsigned char>(n[0]))) return false;
    return std::all_of(n.begin(), n.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

std::optional<Param> paramFromJson(const std::string& name, const json::Value& v, std::string* why)
{
    auto fail = [&](const std::string& w) -> std::optional<Param> {
        if (why) *why = "parameter " + name + ": " + w;
        return std::nullopt;
    };
    if (!validName(name)) return fail("a name is letters, digits and _, starting with a letter");
    if (reservedName(name)) return fail("Name, Id, List, Code and Params are RunGenerator's own words; call it something else");
    Param p;
    p.name = name;
    json::Value value;
    if (v.isObject() && (v.get("value") || v.get("type") || v.get("default"))) {
        p.type = lower(v.str("type"));
        if (const json::Value* x = v.get("value")) value = *x;
        else if (const json::Value* d = v.get("default")) value = *d;
        if (const json::Value* x = v.get("min"); x && x->isNumber()) p.min = x->n;
        if (const json::Value* x = v.get("max"); x && x->isNumber()) p.max = x->n;
        if (const json::Value* x = v.get("step"); x && x->isNumber() && x->n > 0) p.step = x->n;
        p.about = v.str("about", v.str("description"));
    } else {
        value = v;
    }
    if (p.type.empty() || !v.isObject() || (!v.get("type"))) {
        // From the value itself.
        if (value.isBool()) p.type = "boolean";
        else if (value.isString()) p.type = "text";
        else if (value.isArray()) p.type = value.items.size() == 3 && std::all_of(value.items.begin(), value.items.end(), [](const json::Value& x) { return x.isNumber(); }) ? "point" : "list";
        else if (value.isNumber() || value.isNull()) p.type = p.type.empty() ? "number" : p.type;
    }
    if (p.type == "bool") p.type = "boolean";
    if (p.type == "int") p.type = "integer";
    if (p.type == "string") p.type = "text";
    if (p.type == "float" || p.type == "double") p.type = "number";
    if (!types().count(p.type)) return fail("type " + p.type + " is not one of " + kTypes);
    if (p.min && p.max && *p.min > *p.max) return fail("its min is above its max");
    if (value.isNull()) {
        if (p.type == "number" || p.type == "integer") value = json::Value::number(p.min ? *p.min : 0);
        else if (p.type == "boolean") value = json::Value::boolean(false);
        else if (p.type == "text") value = json::Value::string("");
        else if (p.type == "point") value = pointValue(0, 0, 0);
        else if (p.type == "object") value = json::Value::number(0);  // card CODEGEN2: none yet (given with each run)
        else value = json::Value::array();
    }
    std::string w, note;
    const auto ok = valueOfJson(p, value, &w, &note);
    if (!ok) return fail("its value " + w);
    p.value = *ok;
    return p;
}

std::vector<Param> paramsFromComments(const std::string& code, std::string* why)
{
    std::vector<Param> out;
    std::istringstream in(code);
    std::string line;
    while (std::getline(in, line)) {
        const size_t at = line.find("@param");
        if (at == std::string::npos) continue;
        const size_t slash = line.find("//");
        if (slash == std::string::npos || slash > at) continue;
        std::istringstream ws(line.substr(at + 6));
        std::string name, type, value;
        ws >> name >> type >> value;
        if (name.empty() || type.empty()) continue;
        json::Value def = json::Value::object();
        def.set("type", json::Value::string(type));
        std::string rest, w;
        while (ws >> w) {
            const size_t eq = w.find('=');
            const std::string k = eq == std::string::npos ? std::string() : lower(w.substr(0, eq));
            if ((k == "min" || k == "max" || k == "step") && rest.empty()) {
                bool clean = false;
                const auto v = numbersOf(w.substr(eq + 1), clean);
                if (clean && v.size() == 1) def.set(k, json::Value::number(v[0]));
                continue;
            }
            rest += (rest.empty() ? "" : " ") + w;
        }
        if (!rest.empty()) def.set("about", json::Value::string(rest));
        Param probe;
        probe.name = name;
        probe.type = lower(type);
        if (probe.type == "bool") probe.type = "boolean";
        if (probe.type == "int") probe.type = "integer";
        if (probe.type == "string") probe.type = "text";
        std::string w2, note;
        if (!types().count(probe.type)) {
            if (why) *why = "@param " + name + ": type " + type + " is not one of " + kTypes;
            return {};
        }
        // Card CODEGEN2: an object input has no default worth writing ("-", "none" or an id): any other word is its about.
        if (objectType(probe.type)) {
            const std::string l = lower(value);
            const bool isId = !value.empty() && (value[0] == '#' || std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isdigit(c) || c == ';'; }));
            if (l == "-" || l == "none") value.clear();
            else if (!isId && !value.empty()) {
                const std::string about = def.str("about");
                def.set("about", json::Value::string(value + (about.empty() ? "" : " " + about)));
                value.clear();
            }
        }
        const auto v = valueOfWord(probe, value, &w2, &note);
        if (!v) {
            if (why) *why = "@param " + name + ": " + w2;
            return {};
        }
        def.set("value", *v);
        auto p = paramFromJson(name, def, why);
        if (!p) return {};
        out.push_back(*p);
    }
    return out;
}

std::optional<json::Value> valueOfJson(const Param& p, const json::Value& v, std::string* why, std::string* note)
{
    auto fail = [&](const std::string& w) -> std::optional<json::Value> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (p.type == "number" || p.type == "integer") {
        double x = 0;
        if (v.isNumber()) x = v.n;
        else if (v.isString()) {
            bool clean = false;
            const auto n = numbersOf(v.s, clean);
            if (!clean || n.size() != 1) return fail("\"" + v.s + "\" is not a number (" + p.name + " is a " + p.type + ")");
            x = n[0];
        } else {
            return fail(p.name + " is a " + p.type + ": give a number");
        }
        if (!std::isfinite(x)) return fail(p.name + " is a " + p.type + ": give a number");
        if (p.type == "integer" && x != std::round(x)) {
            if (note) *note += (note->empty() ? "" : "; ") + p.name + " = " + num(x) + " rounded to " + num(std::round(x)) + " (an integer)";
            x = std::round(x);
        }
        if (p.min && x < *p.min) {
            if (note) *note += (note->empty() ? "" : "; ") + p.name + " = " + num(x) + " is below its min: " + num(*p.min) + " used";
            x = *p.min;
        }
        if (p.max && x > *p.max) {
            if (note) *note += (note->empty() ? "" : "; ") + p.name + " = " + num(x) + " is above its max: " + num(*p.max) + " used";
            x = *p.max;
        }
        return json::Value::number(x);
    }
    if (p.type == "boolean") {
        if (v.isBool()) return v;
        if (v.isNumber()) return json::Value::boolean(v.n != 0);
        if (v.isString()) {
            const std::string l = lower(v.s);
            if (l == "yes" || l == "true" || l == "on" || l == "1") return json::Value::boolean(true);
            if (l == "no" || l == "false" || l == "off" || l == "0") return json::Value::boolean(false);
        }
        return fail(p.name + " is true or false (Yes / No)");
    }
    if (p.type == "text") {
        if (v.isString()) return v;
        if (v.isNumber()) return json::Value::string(num(v.n));
        if (v.isBool()) return json::Value::string(v.b ? "true" : "false");
        return fail(p.name + " is text");
    }
    if (p.type == "point") {
        std::vector<double> c;
        if (v.isArray()) {
            for (const json::Value& x : v.items) {
                if (!x.isNumber()) return fail(p.name + " is a point [x, y, z]");
                c.push_back(x.n);
            }
        } else if (v.isString()) {
            bool clean = false;
            c = numbersOf(v.s, clean);
            if (!clean) return fail(p.name + " is a point x,y,z");
        } else {
            return fail(p.name + " is a point [x, y, z]");
        }
        if (c.size() == 2) c.push_back(0);
        if (c.size() != 3) return fail(p.name + " is a point x,y,z (three numbers)");
        return pointValue(c[0], c[1], c[2]);
    }
    // Card CODEGEN2: an object (by its id, or a name no other object has) or a list of them.
    if (objectType(p.type)) {
        auto item = [&](const json::Value& x, json::Value& out) -> bool {
            if (x.isNumber()) {
                if (x.n < 0 || x.n != std::floor(x.n)) return false;
                out = json::Value::number(x.n);
                return true;
            }
            if (!x.isString()) return false;
            std::string t = x.s;
            while (!t.empty() && t.front() == ' ') t.erase(0, 1);
            while (!t.empty() && t.back() == ' ') t.pop_back();
            if (t.empty() || lower(t) == "none" || t == "-") {
                out = json::Value::number(0);
                return true;
            }
            const std::string digits = t[0] == '#' ? t.substr(1) : t;
            if (!digits.empty() && std::all_of(digits.begin(), digits.end(), [](unsigned char c) { return std::isdigit(c); })) {
                out = json::Value::number(std::strtod(digits.c_str(), nullptr));
                return true;
            }
            out = json::Value::string(t);
            return true;
        };
        const std::string what = p.name + (p.type == "object" ? " is an object: its id (7) or its name" : " is objects: ids or names, a;b;c");
        if (p.type == "object") {
            json::Value out;
            if (v.isArray() && v.items.size() == 1) return item(v.items[0], out) ? std::optional(out) : fail(what);
            return item(v, out) ? std::optional(out) : fail(what);
        }
        json::Value out = json::Value::array();
        std::vector<json::Value> parts;
        if (v.isArray()) parts = v.items;
        else if (v.isNumber()) parts.push_back(v);
        else if (v.isString()) {
            std::string cur;
            for (char c : v.s + ";") {
                if (c == ';' || c == ',') {
                    if (!cur.empty()) parts.push_back(json::Value::string(cur));
                    cur.clear();
                } else {
                    cur += c;
                }
            }
        } else {
            return fail(what);
        }
        for (const json::Value& x : parts) {
            json::Value one;
            if (!item(x, one)) return fail(what);
            if (one.isNumber() && one.n == 0) continue;
            out.push(one);
        }
        return out;
    }
    // list: numbers or texts
    if (v.isArray()) {
        for (const json::Value& x : v.items)
            if (!x.isNumber() && !x.isString() && !x.isBool()) return fail(p.name + " is a list of numbers or texts");
        return v;
    }
    if (v.isString()) {
        json::Value out = json::Value::array();
        std::string cur;
        auto flush = [&] {
            std::string t = cur;
            while (!t.empty() && t.front() == ' ') t.erase(0, 1);
            while (!t.empty() && t.back() == ' ') t.pop_back();
            if (t.empty()) return;
            char* end = nullptr;
            const double x = std::strtod(t.c_str(), &end);
            out.push(end && !*end && std::isfinite(x) ? json::Value::number(x) : json::Value::string(t));
        };
        for (char c : v.s) {
            if (c == ';') {
                flush();
                cur.clear();
            } else {
                cur += c;
            }
        }
        flush();
        return out;
    }
    if (v.isNumber()) return json::Value::array({v});
    return fail(p.name + " is a list (a;b;c)");
}

std::optional<json::Value> valueOfWord(const Param& p, const std::string& word, std::string* why, std::string* note)
{
    std::string w = word;
    if (w.size() >= 2 && w.front() == '"' && w.back() == '"') w = w.substr(1, w.size() - 2);
    if ((p.type == "list" || p.type == "point") && !w.empty() && w.front() == '[') {
        if (auto j = json::parse(w)) return valueOfJson(p, *j, why, note);
    }
    return valueOfJson(p, json::Value::string(w), why, note);
}

std::string valueWord(const Param& p, const json::Value& v)
{
    if (p.type == "number" || p.type == "integer") return actionNumberWord(v.isNumber() ? v.n : 0);
    if (p.type == "boolean") return v.isBool() && v.b ? "Yes" : "No";
    if (p.type == "text") return actionTextWord(v.isString() ? v.s : std::string());
    if (p.type == "point") {
        std::string s;
        for (size_t i = 0; i < v.items.size(); ++i) s += (i ? "," : "") + actionNumberWord(v.items[i].n);
        return s;
    }
    if (p.type == "object") return v.isNumber() ? actionNumberWord(v.n) : v.isString() ? actionTextWord(v.s) : std::string("0");  // card CODEGEN2
    std::string s;
    for (size_t i = 0; i < v.items.size(); ++i) {
        const json::Value& x = v.items[i];
        s += (i ? ";" : "") + (x.isNumber() ? actionNumberWord(x.n) : x.isBool() ? std::string(x.b ? "true" : "false") : x.s);
    }
    return s.find(' ') != std::string::npos ? "\"" + s + "\"" : s;
}

std::string valuesWords(const Generator& g, const json::Value& values)
{
    std::string out;
    for (const Param& p : g.params) {
        const json::Value* v = values.get(p.name);
        out += (out.empty() ? "" : " ") + p.name + "=" + valueWord(p, v ? *v : p.value);
    }
    return out;
}

// ---- trust ---------------------------------------------------------------------------------------------------------------

std::string digest(const std::string& code) { return nodes::sha256Hex(code.data(), code.size()); }

bool unchanged(const Generator& g) { return !g.sha256.empty() && digest(g.code) == g.sha256; }

void setTrust(Trust t) { trustState().hooks = std::move(t); }
void forgetTrust() { trustState().allowed.clear(); }

bool trusted(const Generator& g)
{
    if (!unchanged(g)) return false;
    TrustState& t = trustState();
    if (t.allowed.count(g.sha256)) return true;
    bool kept = false;
    try {
        kept = t.hooks.known && t.hooks.known(g.sha256);
    } catch (...) {
        kept = false;
    }
    if (kept) t.allowed.insert(g.sha256);
    return kept;
}

void trust(const Generator& g)
{
    const std::string d = digest(g.code);
    trustState().allowed.insert(d);
    if (trustState().hooks.remember) trustState().hooks.remember(d);
}

bool allowRun(Generator& g, std::string* why, bool* resealed)
{
    if (resealed) *resealed = false;
    if (trusted(g)) return true;
    const bool changed = !unchanged(g);
    const std::string what = changed ? kWhyChanged : kWhyForeign;
    bool yes = false;
    try {
        yes = trustState().hooks.ask && trustState().hooks.ask(g, what);
    } catch (...) {
        yes = false;
    }
    if (!yes) {
        if (why)
            *why = "generator " + g.name + ": " + what + ", and the person did not allow it to run (asked in Sophicfire; nobody to ask is a no). Nothing was run";
        return false;
    }
    if (changed) {
        g.sha256 = digest(g.code);
        if (resealed) *resealed = true;
    }
    trust(g);
    return true;
}

// ---- the engine and the guard ---------------------------------------------------------------------------------------------

void setGuard(Guard g) { guardFn() = std::move(g); }
std::string guarded(const std::string& command) { return guardFn() ? guardFn()(command) : std::string(); }
void setScriptRunner(ScriptRunner r) { runnerFn() = std::move(r); }
bool hasScriptRunner() { return bool(runnerFn()); }

// ---- saving --------------------------------------------------------------------------------------------------------------

bool saveGenerator(Document& doc, Generator g, std::string* why, const std::string& step)
{
    if (!validName(g.name)) {
        if (why) *why = "a generator's name is letters, digits and _, starting with a letter (64 at most): \"" + g.name + "\"";
        return false;
    }
    if (g.code.find_first_not_of(" \t\r\n") == std::string::npos) {
        if (why) *why = "generator " + g.name + " has no code";
        return false;
    }
    if (g.code.size() > 200000) {
        if (why) *why = "generator " + g.name + "'s code is over 200000 characters";
        return false;
    }
    std::set<std::string> seen;
    for (const Param& p : g.params) {
        if (!seen.insert(lower(p.name)).second) {
            if (why) *why = "generator " + g.name + " has two parameters named " + p.name;
            return false;
        }
        if (reservedName(p.name) || !validName(p.name)) {
            if (why) *why = "generator " + g.name + ": parameter " + p.name + " cannot be used (letters, digits, _; not Name, Id, List, Code, Params)";
            return false;
        }
    }
    g.sha256 = digest(g.code);
    Store s = readStore(doc);
    bool replaced = false;
    for (Generator& x : s.generators)
        if (same(x.name, g.name)) {
            x = g;
            replaced = true;
        }
    if (!replaced) s.generators.push_back(g);
    writeStore(doc, s, step);
    trust(g);  // saved here: the person's own (or a Full client's, which the window asked for)
    return true;
}

bool saveNoted(Document& doc, ActionRecorder* actions, Generator g, std::string* why, const std::string& step, const std::string& note)
{
    if (actions) actions->flush();
    if (!saveGenerator(doc, std::move(g), why, step)) return false;
    if (actions) {
        actions->note(note, "edit");
        actions->resync();
    }
    return true;
}

bool removeGenerator(Document& doc, const std::string& name, std::string* why, const std::string& step)
{
    Store s = readStore(doc);
    const auto it = std::find_if(s.generators.begin(), s.generators.end(), [&](const Generator& g) { return same(g.name, name); });
    if (it == s.generators.end()) {
        if (why) *why = "no generator " + name + " in this model";
        return false;
    }
    const std::string real = it->name;
    s.generators.erase(it);
    s.runs.erase(std::remove_if(s.runs.begin(), s.runs.end(), [&](const Run& r) { return r.generator == real; }), s.runs.end());
    writeStore(doc, s, step);
    return true;
}

// ---- running -------------------------------------------------------------------------------------------------------------

namespace {

// The values of a run: `base` (defaults or the run's), the typed words over them.
bool readValues(const Generator& g, json::Value base, const std::vector<std::pair<std::string, std::string>>& typed, json::Value& out,
                std::string& why, std::vector<std::string>& notes)
{
    out = json::Value::object();
    for (const Param& p : g.params) {
        const json::Value* b = base.isObject() ? base.get(p.name) : nullptr;
        std::string w, note;
        std::optional<json::Value> v = b ? valueOfJson(p, *b, &w, &note) : std::nullopt;
        out.set(p.name, v ? *v : p.value);
    }
    for (const auto& [k, word] : typed) {
        const Param* p = g.param(k);
        if (!p) {
            std::string names;
            for (const Param& q : g.params) names += (names.empty() ? "" : ", ") + q.name;
            why = "generator " + g.name + " has no parameter " + k + (names.empty() ? " (it has none)" : " (its parameters: " + names + ")");
            return false;
        }
        std::string w, note;
        const auto v = valueOfWord(*p, word, &w, &note);
        if (!v) {
            why = w;
            return false;
        }
        if (!note.empty()) notes.push_back(note);
        out.set(p->name, *v);
    }
    return true;
}

std::vector<std::pair<std::string, std::string>> mergedStrings(const Object* old, const Object& made)
{
    std::vector<std::pair<std::string, std::string>> out = made.userStrings;
    if (old)
        for (const auto& [k, v] : old->userStrings) {
            const bool given = std::any_of(made.userStrings.begin(), made.userStrings.end(), [&](const auto& kv) { return kv.first == k; });
            // A key the script's objects set is theirs; the old object's own others kept (what the person added). The
            // ones a section cage leaves are the script's even when this run left fewer (loops renamed).
            const bool cageOwn = k == "SectionCage" || k.rfind("base.handle.", 0) == 0 || k.rfind("cage.loop.", 0) == 0;
            if (!given && !cageOwn) out.emplace_back(k, v);
        }
    return out;
}

// Runs the steps kept after a run again, on the model (inside the open undo step). How many ran; what did not, said.
int replayAfter(Document& doc, const std::vector<std::vector<std::string>>& after, std::vector<std::string>& failed)
{
    if (after.empty()) return 0;
    CommandRunner run(doc);
    CommandFilePlayer player(run);
    std::string said;
    run.onMessage([&](const std::string& m) { said = m; });
    run.onFinished([&](const std::string&) { player.commandEnded(true); });
    run.onCancelled([&](const std::string&) { player.commandEnded(false); });
    run.setStartGuard([](const std::string& name) { return guarded(name); });
    const bool held = doc.recording();
    if (held) doc.holdUndo(true);
    int ran = 0;
    for (const auto& step : after) {
        std::string text;
        for (const std::string& l : step) text += l + "\n";
        player.play(commandFileLines(text), "steps after the generator");
        if (run.active()) run.input(Input::escape());
        if (player.stoppedAt() > 0) {
            std::string last = step.empty() ? std::string() : step.back();
            failed.push_back(last + " (" + player.stopReason() + ")");
        } else {
            ++ran;
        }
    }
    if (held) doc.holdUndo(false);
    return ran;
}

// Card CODEGEN2: the objects the object parameters name, found in the model (an id; a name no other object has), and the
// values the script is given (each object as its id). False with `why` when one is missing or not found.
bool resolveInputs(const Document& doc, const Generator& g, const json::Value& values, const Run* run, std::vector<ObjectId>& inputs,
                   json::Value& scriptValues, std::string& why)
{
    scriptValues = values;
    for (const Param& p : g.params) {
        if (!objectType(p.type)) continue;
        const json::Value* v = values.get(p.name);
        std::vector<json::Value> items;
        if (v && v->isArray()) items = v->items;
        else if (v && !(v->isNumber() && v->n == 0)) items.push_back(*v);
        if (items.empty() && p.type == "object") {
            why = "parameter " + p.name + " is an object: give its id or name (RunGenerator Name=" + g.name + " " + p.name + "=7)";
            return false;
        }
        json::Value ids = json::Value::array();
        for (const json::Value& x : items) {
            const Object* o = nullptr;
            if (x.isNumber()) {
                o = doc.find(ObjectId(x.n));
                if (!o) {
                    why = "parameter " + p.name + ": there is no object " + actionNumberWord(x.n) + " in the model";
                    return false;
                }
            } else {
                int count = 0;
                for (const Object& c : doc.objects())
                    if (!c.name.empty() && same(c.name, x.s)) o = &c, ++count;
                if (count != 1) {
                    why = "parameter " + p.name + ": " + (count ? std::to_string(count) + " objects are named \"" + x.s + "\"; give the one meant by its id"
                                                                : "no object is named \"" + x.s + "\"");
                    return false;
                }
            }
            if (run && std::find(run->objects.begin(), run->objects.end(), o->uuid) != run->objects.end()) {
                why = "parameter " + p.name + ": object " + std::to_string(o->id) + " is one this generator's run made (it cannot read its own output)";
                return false;
            }
            if (std::find(inputs.begin(), inputs.end(), o->id) == inputs.end()) inputs.push_back(o->id);
            ids.push(json::Value::number(double(o->id)));
        }
        scriptValues.set(p.name, p.type == "object" ? ids.items.front() : ids);
    }
    return true;
}

Outcome land(Document& doc, Store& s, Generator g, json::Value values, Run* run, std::vector<std::string> notes)
{
    const auto started = std::chrono::steady_clock::now();  // card GENSLIDER
    Outcome o;
    o.generator = g.name;
    o.values = values;
    o.notes = std::move(notes);
    o.rerun = run != nullptr;
    if (!hasScriptRunner()) {
        o.why = "RunGenerator: no script engine here (Sophicfire's window and run_code have one; the core alone does not)";
        return o;
    }
    std::string why;
    bool resealed = false;
    if (!allowRun(g, &why, &resealed)) {
        o.why = "RunGenerator: " + why + ".";
        return o;
    }
    if (resealed)
        for (Generator& x : s.generators)
            if (x.name == g.name) x.sha256 = g.sha256;
    // Card CODEGEN2: the object inputs, copied into the scratch model under their own ids (shown, unlocked: the script's
    // commands may use them as inputs), read only.
    std::vector<ObjectId> inputs;
    json::Value scriptValues;
    if (!resolveInputs(doc, g, values, run, inputs, scriptValues, why)) {
        o.why = "RunGenerator: " + g.name + ": " + why + ". Nothing was changed.";
        return o;
    }
    Document scratch;
    scratch.setUnits(doc.units());
    scratch.setAbsoluteTolerance(doc.absoluteTolerance());
    std::map<ObjectId, std::shared_ptr<const ON_Geometry>> given;
    for (ObjectId id : inputs) {
        Object c = *doc.find(id);
        c.layer = 0;
        c.hidden = c.locked = c.reference = false;
        c.groups.clear();
        c.modifiers = nullptr;
        c.pattern = nullptr;
        c.space = ON_nil_uuid;
        given[id] = c.geometry;
        scratch.restore(c);
    }
    const ScriptOut out = runnerFn()(scratch, g, scriptValues, guardFn(), inputs);
    o.printed = out.printed;
    if (!out.ok) {
        o.why = "RunGenerator: " + g.name + "'s script failed" + (out.line > 0 ? " at line " + std::to_string(out.line) : std::string()) + ": " + out.error +
                ". Nothing was changed.";
        return o;
    }
    for (const auto& [id, geo] : given) {
        const Object* c = scratch.find(id);
        if (!c || c->geometry != geo) {
            o.why = "RunGenerator: " + g.name + "'s script " + (c ? "changed" : "deleted") + " its input object " + std::to_string(id) +
                    ", which a generator may only read (copy it first, dn.copy, and change the copy). Nothing was changed.";
            return o;
        }
    }
    o.inputs = inputs;
    std::vector<const Object*> made;
    for (const Object& x : scratch.objects())
        if (x.geometry && !given.count(x.id)) made.push_back(&x);
    if (made.empty()) {
        o.why = "RunGenerator: " + g.name + "'s script made nothing (it runs in a model of its own: what it makes there is what lands). Nothing was changed.";
        return o;
    }
    std::vector<ObjectId> alive;
    if (run) {
        alive = runObjects(*run, doc);
        o.before = alive.size();
    }
    const std::string tag = "gen:" + g.name;
    auto tagsOf = [&](const Object* old, const Object& m) {
        std::vector<std::string> t = old ? old->tags : m.tags;
        if (old)
            for (const std::string& x : m.tags)
                if (std::find(t.begin(), t.end(), x) == t.end()) t.push_back(x);
        if (std::find(t.begin(), t.end(), tag) == t.end()) t.push_back(tag);
        return t;
    };
    std::vector<ON_UUID> uuids;
    if (run && alive.size() == made.size()) {
        // In place: each new object onto the old one in the same slot, keeping its id, layer, colour, name and stack.
        o.keptIds = true;
        for (size_t i = 0; i < made.size(); ++i) {
            const ObjectId id = alive[i];
            const Object* old = doc.find(id);
            if (old->modifiers && old->modifiers->base) {
                auto n = editedCopy(*old->modifiers, 0);
                n->base = std::shared_ptr<const ON_Geometry>(made[i]->geometry->Duplicate());
                n->cache.assign(n->layers.size(), {});
                std::string w;
                if (!applyStack(doc, id, n, &w)) {
                    o.why = "RunGenerator: object " + std::to_string(id) + "'s modifier stack did not take the new base (" + w + ").";
                    return o;
                }
            } else if (!doc.replace(id, *made[i]->geometry)) {
                o.why = "RunGenerator: object " + std::to_string(id) + " could not take what the script made in its slot.";
                return o;
            }
            old = doc.find(id);
            doc.setObjectUserStrings(id, mergedStrings(old, *made[i]));
            doc.setObjectTags(id, tagsOf(old, *made[i]));
            o.objects.push_back(id);
            uuids.push_back(old->uuid);
        }
        o.replayed = replayAfter(doc, run->after, o.failed);
    } else {
        if (run) {
            for (ObjectId id : alive) doc.remove(id);
            if (!run->after.empty())
                for (const auto& step : run->after) o.failed.push_back((step.empty() ? std::string() : step.back()) + " (not run again: the objects are new)");
            run->after.clear();
        }
        for (const Object* m : made) {
            const ObjectId id = doc.add(*m->geometry);
            if (!id) continue;
            if (!m->name.empty()) doc.setObjectName(id, m->name);
            doc.setObjectUserStrings(id, m->userStrings);
            doc.setObjectTags(id, tagsOf(nullptr, *m));
            o.objects.push_back(id);
            uuids.push_back(doc.find(id)->uuid);
        }
        if (o.objects.empty()) {
            o.why = "RunGenerator: none of what " + g.name + "'s script made could be added.";
            return o;
        }
    }
    std::vector<ON_UUID> inputUuids;
    for (ObjectId id : inputs)
        if (const Object* x = doc.find(id)) inputUuids.push_back(x->uuid);
    if (run) {
        run->values = values;
        run->objects = uuids;
        run->inputs = inputUuids;
        o.runId = run->id;
    } else {
        Run r;
        r.id = "r" + std::to_string(s.nextRun++);
        r.generator = g.name;
        r.values = values;
        r.objects = uuids;
        r.inputs = inputUuids;
        o.runId = r.id;
        s.runs.push_back(std::move(r));
    }
    // Runs whose objects are all gone are let go.
    s.runs.erase(std::remove_if(s.runs.begin(), s.runs.end(), [&](const Run& r) { return r.id != o.runId && runObjects(r, doc).empty(); }), s.runs.end());
    writeStore(doc, s, "RunGenerator");
    if (!following()) doc.setSelection(o.objects);
    o.line = "RunGenerator " + (run ? "Id=" + std::to_string(o.objects.front()) + " " : "Name=" + g.name + " ") + valuesWords(g, values);
    while (!o.line.empty() && o.line.back() == ' ') o.line.pop_back();
    o.ok = true;
    o.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    runSeconds()[lower(g.name)] = o.seconds;
    runSeconds()[lower(g.name) + "/" + o.runId] = o.seconds;
    return o;
}

}  // namespace

Outcome runGenerator(Document& doc, const std::string& name, const std::vector<std::pair<std::string, std::string>>& typed)
{
    Store s = readStore(doc);
    const Generator* g = findGenerator(s, name);
    if (!g) {
        Outcome o;
        std::string names;
        for (const Generator& x : s.generators) names += (names.empty() ? "" : ", ") + x.name;
        o.why = "RunGenerator: no generator " + name + " in this model" + (names.empty() ? " (it has none: run_code generator=NAME code=... saves one)" : " (it has " + names + ")") + ".";
        return o;
    }
    json::Value values;
    std::string why;
    std::vector<std::string> notes;
    if (!readValues(*g, json::Value::object(), typed, values, why, notes)) {
        Outcome o;
        o.why = "RunGenerator: " + why + ".";
        return o;
    }
    return land(doc, s, *g, values, nullptr, notes);
}

Outcome rerunGenerator(Document& doc, ObjectId anyObject, const std::vector<std::pair<std::string, std::string>>& typed)
{
    Store s = readStore(doc);
    const Run* r = runOfObject(s, doc, anyObject);
    Outcome o;
    if (!r) {
        o.why = "RunGenerator: object " + std::to_string(anyObject) + " was not made by a generator (Id= takes one of a generator run's objects).";
        return o;
    }
    const Generator* g = findGenerator(s, r->generator);
    if (!g) {
        o.why = "RunGenerator: object " + std::to_string(anyObject) + "'s generator " + r->generator + " is no longer in this model.";
        return o;
    }
    json::Value values;
    std::string why;
    std::vector<std::string> notes;
    if (!readValues(*g, r->values, typed, values, why, notes)) {
        o.why = "RunGenerator: " + why + ".";
        return o;
    }
    Run* run = nullptr;
    for (Run& x : s.runs)
        if (x.id == r->id) run = &x;
    return land(doc, s, *g, values, run, notes);
}

std::string outcomeText(const Outcome& o)
{
    if (!o.ok) return o.why;
    std::string ids;
    for (ObjectId id : o.objects) ids += (ids.empty() ? "" : ", ") + std::to_string(id);
    std::string vals;
    if (o.values.isObject())
        for (const auto& [k, v] : o.values.fields) {
            std::string w = v.isNumber() ? actionNumberWord(v.n) : v.isBool() ? (v.b ? "true" : "false") : v.isString() ? v.s : json::write(v);
            vals += (vals.empty() ? "" : ", ") + k + "=" + w;
        }
    std::string msg = "RunGenerator: " + o.generator + " (" + vals + ")";
    if (!o.inputs.empty()) {  // card CODEGEN2
        std::string ins;
        for (ObjectId id : o.inputs) ins += (ins.empty() ? "" : ", ") + std::to_string(id);
        msg += " read input object(s) " + ins + " and";
    }
    if (!o.rerun) {
        msg += " made " + std::to_string(o.objects.size()) + " object(s): " + ids + " (run " + o.runId + ").";
    } else if (o.keptIds) {
        msg += " ran again: its " + std::to_string(o.objects.size()) + " object(s) " + ids + " were made again in place, keeping their ids";
        msg += o.replayed ? "; the " + std::to_string(o.replayed) + " step(s) done on them after the run were run again." : ".";
    } else {
        msg += " ran again and made " + std::to_string(o.objects.size()) + " object(s) where its last run had left " + std::to_string(o.before) +
               ": the counts differ, so the old objects were taken away and the new ones have new ids: " + ids + ".";
    }
    if (!o.failed.empty()) {
        msg += " Not run again:";
        for (const std::string& f : o.failed) msg += " " + f + ";";
        msg.back() = '.';
    }
    for (const std::string& n : o.notes) msg += " Note: " + n + ".";
    if (!o.printed.empty()) {
        msg += " The script printed:";
        for (size_t i = 0; i < o.printed.size() && i < 20; ++i) msg += " " + o.printed[i] + (i + 1 < o.printed.size() && i + 1 < 20 ? " |" : "");
    }
    if (!o.objects.empty())
        msg += " Change a value: set_history_value {\"id\": " + std::to_string(o.objects.front()) + ", \"key\": NAME, \"value\": ...} (or RunGenerator Id=" +
               std::to_string(o.objects.front()) + " NAME=VALUE); steps done on these objects (Crease, FitBase ...) are kept and run again after it.";
    return msg;
}

// ---- card GENSLIDER: the slider panel --------------------------------------------------------------------------------------

double lastRunSeconds(const std::string& generator, const std::string& runId)
{
    const auto& m = runSeconds();
    if (!runId.empty())
        if (auto it = m.find(lower(generator) + "/" + runId); it != m.end()) return it->second;
    if (auto it = m.find(lower(generator)); it != m.end()) return it->second;
    return -1;
}

SliderScale sliderScale(const Param& p, double now)
{
    SliderScale sc;
    sc.integer = p.type == "integer";
    if (!std::isfinite(now)) now = 0;
    const double span = std::max(std::abs(now), sc.integer ? 10.0 : 1.0);
    sc.boundedBelow = bool(p.min);
    sc.boundedAbove = bool(p.max);
    sc.min = p.min ? *p.min : (p.max ? std::min(now, *p.max) - span : now - span);
    sc.max = p.max ? *p.max : (p.min ? std::max(now, *p.min) + span : now + span);
    if (!p.min && now >= 0 && sc.min < 0 && (!p.max || *p.max > 0)) sc.min = 0;  // a positive size's slider starts at 0
    if (sc.max <= sc.min) sc.max = sc.min + 1;
    if (p.step && *p.step > 0) sc.step = *p.step;
    else sc.step = sc.integer ? 1 : (sc.max - sc.min) / 1000.0;
    if (sc.integer) sc.step = std::max(1.0, std::round(sc.step));
    return sc;
}

double snapValue(const Param& p, double v)
{
    if (!std::isfinite(v)) v = p.value.isNumber() ? p.value.n : 0;
    const double step = p.step && *p.step > 0 ? *p.step : 0;
    if (step > 0) {
        const double from = p.min ? *p.min : 0;
        v = from + std::round((v - from) / step) * step;
        // Floating dust (0.1 * 3) kept off the value: rounded to the step's own decimals.
        const double scale = std::pow(10.0, std::max(0.0, std::ceil(-std::log10(step)) + 3));
        v = std::round(v * scale) / scale;
    }
    if (p.type == "integer") v = std::round(v);
    if (p.min && v < *p.min) v = p.type == "integer" ? std::ceil(*p.min) : *p.min;
    if (p.max && v > *p.max) v = p.type == "integer" ? std::floor(*p.max) : *p.max;
    return v == 0 ? 0 : v;  // no -0
}

std::string controlOf(const Param& p)
{
    if (p.type == "number" || p.type == "integer") return "slider";
    if (p.type == "boolean") return "switch";
    if (p.type == "point") return "point";
    if (p.type == "text") return "text";
    return "field";
}

// ---- steps after a run ---------------------------------------------------------------------------------------------------

bool keptAfter(const std::string& command)
{
    static const std::set<std::string> not_kept = {"rungenerator", "addmodifier",  "editmodifiers", "collapsemodifiers", "undo", "redo",
                                                   "undomultiple", "redomultiple", "delete",        "historypurge",      "conformto"};
    std::string c = lower(command);
    while (!c.empty() && (c[0] == '-' || c[0] == '_' || c[0] == '!' || c[0] == '\'')) c.erase(0, 1);
    return !not_kept.count(c);
}

namespace {
std::vector<ObjectId>& followed()
{
    static std::vector<ObjectId> f;
    return f;
}
}  // namespace

const std::vector<ObjectId>& followedInLastStep() { return followed(); }

bool any(const Document& doc)
{
    bool found = false;
    documentTextValue(doc, kKey, &found);
    return found;
}

bool madeByRun(const Document& doc, ObjectId id)
{
    if (!any(doc)) return false;
    const Store s = readStore(doc);
    return runOfObject(s, doc, id) != nullptr;
}

void noteStepAfter(Document& doc, const std::string& command, const std::vector<ObjectId>& changedIn, const std::vector<std::string>& lines)
{
    // Card CODEGEN2: objects made again because an input of their run changed in that step are not changed by the
    // command itself (a Move of the reference is not a step after the run).
    std::vector<ObjectId> changed;
    for (ObjectId id : changedIn)
        if (std::find(followed().begin(), followed().end(), id) == followed().end()) changed.push_back(id);
    if (changed.empty() || lines.empty() || !keptAfter(command)) return;
    bool found = false;
    documentTextValue(doc, kKey, &found);
    if (!found) return;
    Store s = readStore(doc);
    bool any = false;
    for (Run& r : s.runs) {
        bool mine = false;
        for (ObjectId id : changed)
            if (const Object* o = doc.find(id))
                if (std::find(r.objects.begin(), r.objects.end(), o->uuid) != r.objects.end()) mine = true;
        if (!mine) continue;
        r.after.push_back(lines);
        if (r.after.size() > 200) r.after.erase(r.after.begin());
        any = true;
    }
    if (!any) return;
    const std::string text = storeText(s);
    doc.joinLastUndo(command, [&] { doc.changeDocumentText(kKey, text, command); });
}

// ---- following the inputs (card CODEGEN2) ------------------------------------------------------------------------------------

namespace {

// At the end of a step: the runs whose inputs it changed (moved, edited: a new geometry under the same id) made again in
// it, in order (a run whose objects are another's inputs is followed by that one too). One pass a run.
void followInputs(Document& doc)
{
    bool& busy = following();
    if (busy) return;
    followed().clear();
    if (!any(doc) || !doc.recording()) return;
    std::set<std::string> changed;
    auto key = [](const ON_UUID& u) { return uuidText(u); };
    for (const auto& [id, before] : doc.openStepObjects())
        if (before)
            if (const Object* o = doc.find(id)) changed.insert(key(o->uuid));
    if (changed.empty()) return;
    busy = true;
    // What is picked stays picked (the steps run again pick their own parts).
    const std::vector<ObjectId> selection = doc.selected();
    const std::vector<SubDPart> parts = doc.subdParts();
    std::set<std::string> done;
    for (int pass = 0; pass < 8; ++pass) {
        Store s = readStore(doc);
        const Run* next = nullptr;
        for (const Run& r : s.runs) {
            if (done.count(r.id)) continue;
            if (std::any_of(r.inputs.begin(), r.inputs.end(), [&](const ON_UUID& u) { return changed.count(key(u)) != 0; })) {
                next = &r;
                break;
            }
        }
        if (!next) break;
        done.insert(next->id);
        const Generator* g = findGenerator(s, next->generator);
        const std::vector<ObjectId> alive = runObjects(*next, doc);
        if (!g || alive.empty()) continue;
        if (!trusted(*g)) {
            stepMessage("Generator " + g->name + " (run " + next->id + ") was not made again after its input changed: its script is not trusted here " +
                        "(RunGenerator Id=" + std::to_string(alive.front()) + " asks first).");
            continue;
        }
        const Outcome o = rerunGenerator(doc, alive.front(), {});
        if (!o.ok) {
            stepMessage("Generator " + g->name + " (run " + next->id + ") could not be made again after its input changed: " + o.why);
            continue;
        }
        for (ObjectId id : o.objects) {
            followed().push_back(id);
            if (const Object* x = doc.find(id)) changed.insert(key(x->uuid));
        }
        std::string line = "Generator " + g->name + " (run " + o.runId + ") made again: an input it reads changed";
        if (!o.keptIds) line += "; it made a different number of objects, now " + std::to_string(o.objects.size());
        if (o.replayed) line += "; " + std::to_string(o.replayed) + " step(s) after it run again";
        if (!o.failed.empty()) {
            line += "; not run again:";
            for (const std::string& f : o.failed) line += " " + f + ";";
            line.pop_back();
        }
        stepMessage(line + ".");
    }
    doc.setSelection(selection);
    doc.setSubDParts(parts);
    busy = false;
}

[[maybe_unused]] const bool kFollowHook = addStepEndHook([](Document& doc) { followInputs(doc); }, StepPass::Generators);

}  // namespace

// ---- reading ---------------------------------------------------------------------------------------------------------------

namespace {
std::string paramLine(const Param& p)
{
    std::string s = p.name + " (" + p.type + ", default " + valueWord(p, p.value);
    if (p.min) s += ", min " + num(*p.min);
    if (p.max) s += ", max " + num(*p.max);
    if (p.step) s += ", step " + num(*p.step);
    s += ")";
    if (!p.about.empty()) s += ": " + p.about;
    return s;
}
}  // namespace

std::string listText(const Document& doc)
{
    const Store s = readStore(doc);
    if (s.generators.empty()) return "No generators in this model (run_code generator=NAME code=... params={...} saves one; the Script Editor's Save as Generator too).";
    std::string out = "Generators in this model (RunGenerator Name=NAME param=value ... runs one; set_history_value on one of its objects runs it again):";
    for (const Generator& g : s.generators) {
        out += "\n- " + g.name + (g.about.empty() ? "" : ": " + g.about) + " [" + std::to_string(std::count(g.code.begin(), g.code.end(), '\n') + 1) + " lines; " +
               (trusted(g) ? "trusted here" : unchanged(g) ? "not run here yet: the person is asked first" : "changed since it was saved: the person is asked first") + "]";
        for (const Param& p : g.params) out += "\n    " + paramLine(p);
        for (const Run& r : s.runs) {
            if (r.generator != g.name) continue;
            std::string ids;
            for (ObjectId id : runObjects(r, doc)) ids += (ids.empty() ? "" : ",") + std::to_string(id);
            out += "\n    run " + r.id + ": " + valuesWords(g, r.values) + " -> objects " + (ids.empty() ? "(gone)" : ids) +
                   (r.after.empty() ? "" : "; " + std::to_string(r.after.size()) + " step(s) after it kept");
        }
    }
    return out;
}

std::string generatorText(const Document& doc, const std::string& name)
{
    const Store s = readStore(doc);
    const Generator* g = findGenerator(s, name);
    if (!g) return {};
    std::string out = "Generator " + g->name + (g->about.empty() ? "" : ": " + g->about) + "\nParameters:";
    for (const Param& p : g->params) out += "\n  " + paramLine(p);
    if (g->params.empty()) out += " none";
    out += "\nSHA-256 " + g->sha256 + (trusted(*g) ? " (trusted here)" : unchanged(*g) ? " (not run here yet)" : " (the code was changed since it was saved)");
    // Its runs in this model: the objects each made, its values and the steps kept after it.
    std::string runs;
    for (const Run& r : s.runs) {
        if (r.generator != g->name) continue;
        const std::vector<ObjectId> ids = runObjects(r, doc);
        runs += "\n  " + r.id + ": " + valuesWords(*g, r.values) + "; objects";
        for (ObjectId id : ids) runs += " " + std::to_string(id);
        if (ids.empty()) runs += " none left";
        if (!r.after.empty()) runs += "; " + std::to_string(r.after.size()) + " step(s) after it";
    }
    out += "\nRuns:" + (runs.empty() ? std::string(" none yet") : runs);
    out += "\nCode:\n" + g->code;
    return out;
}

std::optional<ObjectGen> objectGenerator(const Store& s, const Document& doc, const Object& o)
{
    for (const Run& r : s.runs)
        for (size_t i = 0; i < r.objects.size(); ++i)
            if (r.objects[i] == o.uuid) {
                ObjectGen g;
                g.run = &r;
                g.slot = int(i);
                g.generator = findGenerator(s, r.generator);
                (void)doc;
                return g;
            }
    return std::nullopt;
}

}  // namespace dn::gen
