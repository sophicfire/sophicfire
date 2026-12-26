// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// Card USD-IN (docs/commands/usd_import.md): the USD text format, read. See core/UsdText.h.
#include "core/UsdText.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace dn::usd {

const std::string& Value::word() const
{
    static const std::string none;
    return kind == Kind::Text || kind == Kind::Path ? text : none;
}

const Value* Value::entry(const std::string& name) const
{
    for (const auto& [k, v] : entries)
        if (k == name) return &v;
    return nullptr;
}

const Value* Property::metaValue(const std::string& key) const
{
    for (const auto& [k, v] : meta)
        if (k == key) return &v;
    return nullptr;
}

const Value* Prim::metaValue(const std::string& key) const
{
    for (const auto& [k, v] : meta)
        if (k == key) return &v;
    return nullptr;
}

const Property* Prim::prop(const std::string& n) const
{
    for (const Property& p : props)
        if (p.name == n) return &p;
    return nullptr;
}

Property* Prim::prop(const std::string& n)
{
    for (Property& p : props)
        if (p.name == n) return &p;
    return nullptr;
}

const Prim* Prim::kid(const std::string& n) const
{
    for (const Prim& k : kids)
        if (k.name == n) return &k;
    return nullptr;
}

Prim* Prim::kid(const std::string& n)
{
    for (Prim& k : kids)
        if (k.name == n) return &k;
    return nullptr;
}

const Value* Layer::metaValue(const std::string& key) const
{
    for (const auto& [k, v] : meta)
        if (k == key) return &v;
    return nullptr;
}

bool isText(const std::string& bytes)
{
    size_t at = 0;
    if (bytes.size() >= 3 && bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) at = 3;
    return bytes.compare(at, 5, "#usda") == 0;
}

namespace {

bool listWord(const std::string& w) { return w == "prepend" || w == "append" || w == "add" || w == "delete" || w == "reorder"; }

class Parser {
public:
    explicit Parser(const std::string& t) : s(t.c_str()), n(t.size()) {}
    std::string error;

    bool layer(Layer& out)
    {
        if (n >= 3 && std::memcmp(s, "\xEF\xBB\xBF", 3) == 0) i = 3;
        if (n < i + 5 || std::memcmp(s + i, "#usda", 5) != 0) return fail("it does not start with #usda (not a USD text file)");
        while (i < n && s[i] != '\n') ++i;
        space();
        if (at('(')) {
            ++i;
            if (!metadata(out.meta)) return false;
        }
        for (;;) {
            separators();
            if (i >= n) break;
            Prim p;
            if (!prim(p, 0)) return false;
            out.roots.push_back(std::move(p));
        }
        out.prims = prims;
        return true;
    }

private:
    const char* s;
    size_t n;
    size_t i = 0;
    long long prims = 0;

    bool fail(const std::string& why)
    {
        if (error.empty()) {
            const size_t line = size_t(std::count(s, s + std::min(i, n), '\n')) + 1;
            error = why + " (line " + std::to_string(line) + ")";
        }
        return false;
    }
    void space()
    {
        for (;;) {
            while (i < n && (s[i] == ' ' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r' || s[i] == '\f' || s[i] == '\v')) ++i;
            if (i < n && s[i] == '#') {
                while (i < n && s[i] != '\n') ++i;
                continue;
            }
            return;
        }
    }
    void separators()
    {
        space();
        while (i < n && s[i] == ';') {
            ++i;
            space();
        }
    }
    bool at(char c) const { return i < n && s[i] == c; }
    static bool wordChar(unsigned char c) { return std::isalnum(c) || c == '_' || c == ':' || c == '.' || c == '[' || c == ']' || c >= 128; }
    std::string word()
    {
        space();
        const size_t b = i;
        while (i < n && wordChar(static_cast<unsigned char>(s[i]))) ++i;
        return std::string(s + b, i - b);
    }
    bool string(std::string& out)
    {
        space();
        if (!at('"') && !at('\'')) return fail("a string was expected");
        const char q = s[i];
        if (i + 2 < n && s[i + 1] == q && s[i + 2] == q) {  // """ ... """: as written, over lines
            const char three[4] = {q, q, q, 0};
            const char* e = std::strstr(s + i + 3, three);
            if (!e) return fail("a string is not closed");
            out.assign(s + i + 3, size_t(e - (s + i + 3)));
            i = size_t(e - s) + 3;
            return true;
        }
        ++i;
        while (i < n && s[i] != q) {
            if (s[i] == '\n') return fail("a string is not closed");
            if (s[i] == '\\' && i + 1 < n) {
                const char e = s[++i];
                out += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e;
                ++i;
                continue;
            }
            out += s[i++];
        }
        if (!at(q)) return fail("a string is not closed");
        ++i;
        return true;
    }
    bool skipBalanced(char open, char close)
    {
        int depth = 0;
        while (i < n) {
            if (s[i] == '"' || s[i] == '\'') {
                std::string dummy;
                if (!string(dummy)) return false;
                continue;
            }
            if (s[i] == '#') {
                while (i < n && s[i] != '\n') ++i;
                continue;
            }
            if (s[i] == open) ++depth;
            else if (s[i] == close && --depth == 0) return ++i, true;
            ++i;
        }
        return fail("a bracket is not closed");
    }
    // A number. Plain decimals of up to 15 digits are read here (exact: the digits as a whole number over a power of
    // ten); anything else (exponents, inf, nan, long numbers) by strtod.
    bool number(double& out)
    {
        space();
        if (i >= n) return fail("a number was expected");
        size_t k = i;
        const bool neg = s[k] == '-';
        if (s[k] == '-' || s[k] == '+') ++k;
        unsigned long long m = 0;
        int digits = 0, frac = 0;
        bool dot = false;
        for (; k < n; ++k) {
            const char c = s[k];
            if (c >= '0' && c <= '9') {
                if (digits < 16) m = m * 10 + unsigned(c - '0');
                ++digits;
                if (dot) ++frac;
            } else if (c == '.' && !dot) {
                dot = true;
            } else {
                break;
            }
        }
        if (digits > 0 && digits <= 15 && (k >= n || !(std::isalpha(static_cast<unsigned char>(s[k])) || s[k] == '.'))) {
            static const double p10[16] = {1, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15};
            const double v = double(m) / p10[frac];
            out = neg ? -v : v;
            i = k;
            return true;
        }
        char* e = nullptr;
        out = std::strtod(s + i, &e);
        if (e == s + i) return fail("a number was expected");
        i = size_t(e - s);
        return true;
    }
    // Numbers in a tuple or nested tuples, appended flat. At '('.
    bool tuple(std::vector<double>& out, int depth)
    {
        if (depth > 8) return fail("tuples are nested too deep");
        ++i;
        for (;;) {
            space();
            if (i >= n) return fail("a tuple is not closed");
            if (s[i] == ')') return ++i, true;
            if (s[i] == '(') {
                if (!tuple(out, depth + 1)) return false;
            } else {
                double x;
                if (!number(x)) return false;
                out.push_back(x);
            }
            space();
            if (at(',')) ++i;
        }
    }
    bool dictionary(Value& v, int depth)
    {
        if (depth > 60) return fail("dictionaries are nested too deep");
        v.kind = Value::Kind::Dictionary;
        ++i;
        for (;;) {
            separators();
            if (i >= n) return fail("a dictionary is not closed");
            if (s[i] == '}') return ++i, true;
            const std::string type = word();
            if (type.empty()) return fail("a dictionary entry was expected");
            std::string name;
            space();
            if (at('"') || at('\'')) {
                if (!string(name)) return false;
            } else {
                name = word();
            }
            space();
            if (!at('=')) return fail("'=' was expected after " + (name.empty() ? type : name));
            ++i;
            Value e;
            if (!value(e, depth + 1)) return false;
            v.entries.emplace_back(name.empty() ? type : name, std::move(e));
        }
    }
    bool value(Value& v, int depth)
    {
        space();
        if (i >= n) return fail("a value was expected");
        const char c = s[i];
        if (c == '"' || c == '\'') return v.kind = Value::Kind::Text, string(v.text);
        if (c == '<') {
            const char* e = static_cast<const char*>(std::memchr(s + i, '>', n - i));
            if (!e) return fail("a path is not closed");
            v.kind = Value::Kind::Path;
            v.text.assign(s + i + 1, size_t(e - (s + i + 1)));
            i = size_t(e - s) + 1;
            return true;
        }
        if (c == '@') {  // @a.usda@ or @@@a.usda@@@, maybe with a prim path after it
            const bool triple = i + 2 < n && s[i + 1] == '@' && s[i + 2] == '@';
            const size_t from = i + (triple ? 3 : 1);
            const char* e = std::strstr(s + from, triple ? "@@@" : "@");
            if (!e) return fail("an asset path is not closed");
            v.kind = Value::Kind::Asset;
            v.text.assign(s + from, size_t(e - (s + from)));
            i = size_t(e - s) + (triple ? 3 : 1);
            if (at('<')) {
                const char* pe = static_cast<const char*>(std::memchr(s + i, '>', n - i));
                if (!pe) return fail("a path is not closed");
                v.target.assign(s + i + 1, size_t(pe - (s + i + 1)));
                i = size_t(pe - s) + 1;
            }
            return true;
        }
        if (c == '(') {
            v.kind = Value::Kind::Numbers;
            if (!tuple(v.numbers, 0)) return false;
            v.width = int(v.numbers.size());
            return true;
        }
        if (c == '{') return dictionary(v, depth);
        if (c == '[') {
            ++i;
            v.array = true;
            space();
            if (at(']')) return v.kind = Value::Kind::Numbers, ++i, true;
            if (i >= n) return fail("an array is not closed");
            const char f = s[i];
            if (f == '(') {
                v.kind = Value::Kind::Numbers;
                for (bool first = true;; first = false) {
                    space();
                    if (at(']')) return ++i, true;
                    if (!at('(')) return fail("a tuple was expected in an array of tuples");
                    const size_t before = v.numbers.size();
                    if (!tuple(v.numbers, 0)) return false;
                    if (first) v.width = int(v.numbers.size() - before);
                    else if (int(v.numbers.size() - before) != v.width) return fail("the tuples of an array have different sizes");
                    space();
                    if (at(',')) ++i;
                }
            }
            if (f == '"' || f == '\'') {
                v.kind = Value::Kind::Texts;
                for (;;) {
                    space();
                    if (at(']')) return ++i, true;
                    std::string x;
                    if (!string(x)) return false;
                    v.texts.push_back(std::move(x));
                    space();
                    if (at(',')) ++i;
                }
            }
            if (f == '<' || f == '@' || f == '{' || std::isalpha(static_cast<unsigned char>(f)) || f == '_') {
                v.kind = Value::Kind::List;
                bool paths = true;
                for (;;) {
                    space();
                    if (at(']')) {
                        ++i;
                        break;
                    }
                    if (i >= n) return fail("an array is not closed");
                    Value x;
                    if (!value(x, depth + 1)) return false;
                    paths = paths && (x.kind == Value::Kind::Path || x.kind == Value::Kind::Text);
                    v.items.push_back(std::move(x));
                    space();
                    if (at('(') && !skipBalanced('(', ')')) return false;  // a reference's layer offset
                    space();
                    if (at(',')) ++i;
                }
                if (paths) {
                    v.kind = Value::Kind::Texts;
                    for (Value& x : v.items) v.texts.push_back(std::move(x.text));
                    v.items.clear();
                }
                return true;
            }
            v.kind = Value::Kind::Numbers;
            // An array of plain numbers: most of a large file is here.
            for (;;) {
                while (i < n && (s[i] == ' ' || s[i] == ',' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r')) ++i;
                if (i >= n) return fail("an array is not closed");
                if (s[i] == ']') return ++i, true;
                if (s[i] == '#') {
                    space();
                    continue;
                }
                double x;
                if (!number(x)) return false;
                v.numbers.push_back(x);
            }
        }
        if (c == '-' || c == '+' || c == '.' || (c >= '0' && c <= '9')) return v.kind = Value::Kind::Number, number(v.number);
        const std::string w = word();
        if (w.empty()) return fail("a value was expected");
        if (w == "None") v.kind = Value::Kind::Blocked;
        else if (w == "inf") v.kind = Value::Kind::Number, v.number = std::numeric_limits<double>::infinity();
        else if (w == "nan") v.kind = Value::Kind::Number, v.number = std::numeric_limits<double>::quiet_NaN();
        else v.kind = Value::Kind::Text, v.text = w;
        return true;
    }
    // { time: value, ... } after name.timeSamples =
    bool samples(std::vector<std::pair<double, Value>>& out)
    {
        space();
        if (!at('{')) return fail("'{' was expected for time samples");
        ++i;
        for (;;) {
            space();
            if (i >= n) return fail("time samples are not closed");
            if (s[i] == '}') return ++i, true;
            double t;
            if (!number(t)) return false;
            space();
            if (!at(':')) return fail("':' was expected in time samples");
            ++i;
            Value v;
            if (!value(v, 0)) return false;
            out.emplace_back(t, std::move(v));
            space();
            if (at(',')) ++i;
        }
    }
    // ( key = value ... "doc" ) up to and past the ')'. At the character after '('.
    bool metadata(std::vector<std::pair<std::string, Value>>& out)
    {
        for (;;) {
            separators();
            if (i >= n) return fail("metadata is not closed");
            if (s[i] == ')') return ++i, true;
            if (s[i] == '"' || s[i] == '\'') {  // a comment string
                Value v;
                if (!value(v, 0)) return false;
                out.emplace_back("doc", std::move(v));
                continue;
            }
            std::string k = word(), op;
            if (listWord(k)) op = k, k = word();
            if (k.empty()) return fail("metadata was expected");
            space();
            if (!at('=')) return fail("'=' was expected after " + k);
            ++i;
            Value v;
            if (!value(v, 0)) return false;
            space();
            if (at('(') && !skipBalanced('(', ')')) return false;  // a reference's layer offset
            if (op != "delete" && op != "reorder") out.emplace_back(std::move(k), std::move(v));
        }
    }
    bool prim(Prim& p, int depth)
    {
        if (depth > 400) return fail("prims are nested too deep");
        p.spec = word();
        if (p.spec != "def" && p.spec != "class" && p.spec != "over") return fail("def, class or over was expected, not \"" + p.spec.substr(0, 40) + "\"");
        space();
        if (!at('"') && !at('\'')) p.type = word();
        if (!string(p.name)) return false;
        ++prims;
        space();
        if (at('(')) {
            ++i;
            if (!metadata(p.meta)) return false;
        }
        space();
        if (!at('{')) return fail("'{' was expected for prim " + p.name);
        ++i;
        return body(p, depth);
    }
    static void addTargets(Property& q, const Value& v)
    {
        if (v.kind == Value::Kind::Blocked) q.targets.clear();
        else if (v.kind == Value::Kind::Path || v.kind == Value::Kind::Text) q.targets.push_back(v.text);
        else if (v.kind == Value::Kind::Texts) q.targets.insert(q.targets.end(), v.texts.begin(), v.texts.end());
        else if (v.kind == Value::Kind::List)
            for (const Value& x : v.items)
                if (x.kind == Value::Kind::Path) q.targets.push_back(x.text);
    }
    // A prim's (or a variant's) properties, children and variant sets, after its '{' up to and past its '}'.
    bool body(Prim& p, int depth)
    {
        for (;;) {
            separators();
            if (i >= n) return fail("prim " + p.name + " is not closed");
            if (s[i] == '}') return ++i, true;
            const size_t mark = i;
            std::string w = word();
            if (w == "def" || w == "class" || w == "over") {
                i = mark;
                Prim k;
                if (!prim(k, depth + 1)) return false;
                p.kids.push_back(std::move(k));
                continue;
            }
            if (w == "variantSet") {
                if (!variantSet(p, depth)) return false;
                continue;
            }
            std::string op;
            if (listWord(w)) op = w, w = word();
            if (op == "reorder" && (w == "nameChildren" || w == "properties")) {
                space();
                if (!at('=')) return fail("'=' was expected after reorder " + w);
                ++i;
                Value v;
                if (!value(v, 0)) return false;
                continue;
            }
            bool custom = false, uniform = false;
            if (w == "custom") custom = true, w = word();
            if (w == "uniform" || w == "varying" || w == "config") uniform = w == "uniform", w = word();
            if (w.empty()) return fail("a property was expected in prim " + p.name);
            std::string name = word();
            if (name.empty()) return fail("a property's name was expected after " + w.substr(0, 40) + " in prim " + p.name);
            bool connect = false, timed = false;
            if (name.size() > 8 && name.compare(name.size() - 8, 8, ".connect") == 0) connect = true, name.resize(name.size() - 8);
            else if (name.size() > 12 && name.compare(name.size() - 12, 12, ".timeSamples") == 0) timed = true, name.resize(name.size() - 12);
            space();
            bool has = false;
            Value v;
            std::vector<std::pair<double, Value>> ts;
            if (at('=')) {
                ++i;
                has = true;
                if (timed ? !samples(ts) : !value(v, 0)) return false;
            }
            space();
            std::vector<std::pair<std::string, Value>> meta;
            if (at('(')) {
                ++i;
                if (!metadata(meta)) return false;
            }
            Property* q = p.prop(name);
            if (!q) {
                p.props.emplace_back();
                q = &p.props.back();
                q->name = name;
                q->type = w;
            }
            q->custom = q->custom || custom;
            q->uniform = q->uniform || uniform;
            if (w == "rel" || connect) {
                if (has && op != "delete") addTargets(*q, v);
            } else if (timed) {
                if (has) q->samples = std::make_shared<const std::vector<std::pair<double, Value>>>(std::move(ts));
            } else if (has) {
                q->value = std::make_shared<const Value>(std::move(v));
            }
            for (auto& m : meta) q->meta.push_back(std::move(m));
        }
    }
    // variantSet "name" = { "variant" ( metadata ) { ... } ... }, after the word variantSet.
    bool variantSet(Prim& p, int depth)
    {
        VariantSet set;
        if (!string(set.name)) return false;
        space();
        if (!at('=')) return fail("'=' was expected after variantSet " + set.name);
        ++i;
        space();
        if (!at('{')) return fail("'{' was expected for variantSet " + set.name);
        ++i;
        for (;;) {
            separators();
            if (i >= n) return fail("variantSet " + set.name + " is not closed");
            if (s[i] == '}') {
                ++i;
                break;
            }
            Variant v;
            if (!string(v.name)) return false;
            v.body = std::make_shared<Prim>();
            v.body->spec = "over";
            v.body->name = p.name;
            space();
            if (at('(')) {
                ++i;
                if (!metadata(v.body->meta)) return false;
            }
            space();
            if (!at('{')) return fail("'{' was expected for variant " + v.name);
            ++i;
            if (depth > 400) return fail("prims are nested too deep");
            if (!body(*v.body, depth + 1)) return false;
            set.variants.push_back(std::move(v));
        }
        p.variantSets.push_back(std::move(set));
        return true;
    }
};

}  // namespace

bool parseText(const std::string& text, Layer& out, std::string& error)
{
    Parser p(text);
    if (p.layer(out)) return true;
    error = p.error.empty() ? std::string("it could not be read") : p.error;
    return false;
}

}  // namespace dn::usd
