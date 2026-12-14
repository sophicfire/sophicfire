// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/nodes/Json.h"

#include "core/Tr.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace dn::json {

Value Value::boolean(bool v)
{
    Value r;
    r.kind = Kind::Bool;
    r.b = v;
    return r;
}
Value Value::number(double v)
{
    Value r;
    r.kind = Kind::Number;
    r.n = v;
    return r;
}
Value Value::string(std::string v)
{
    Value r;
    r.kind = Kind::String;
    r.s = std::move(v);
    return r;
}
Value Value::array(std::vector<Value> v)
{
    Value r;
    r.kind = Kind::Array;
    r.items = std::move(v);
    return r;
}
Value Value::object()
{
    Value r;
    r.kind = Kind::Object;
    return r;
}

const Value* Value::get(const std::string& key) const
{
    if (kind != Kind::Object) return nullptr;
    for (const auto& [k, v] : fields)
        if (k == key) return &v;
    return nullptr;
}

Value& Value::set(const std::string& key, Value v)
{
    kind = Kind::Object;
    for (auto& [k, old] : fields)
        if (k == key) return old = std::move(v);
    fields.emplace_back(key, std::move(v));
    return fields.back().second;
}

double Value::num(const std::string& key, double fallback) const
{
    const Value* v = get(key);
    return v && v->isNumber() ? v->n : fallback;
}
std::string Value::str(const std::string& key, const std::string& fallback) const
{
    const Value* v = get(key);
    return v && v->isString() ? v->s : fallback;
}
bool Value::flag(const std::string& key, bool fallback) const
{
    const Value* v = get(key);
    return v && v->isBool() ? v->b : fallback;
}

namespace {

struct Reader {
    const std::string& t;
    size_t i = 0;
    std::string why;

    void space()
    {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) ++i;
    }
    bool fail(const char* what)
    {
        if (why.empty()) why = std::string(what) + " at " + std::to_string(i);
        return false;
    }
    static void utf8(std::string& out, unsigned cp)
    {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
        else if (cp < 0x10000)
            out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
        else
            out += char(0xF0 | (cp >> 18)), out += char(0x80 | ((cp >> 12) & 0x3F)), out += char(0x80 | ((cp >> 6) & 0x3F)),
                out += char(0x80 | (cp & 0x3F));
    }
    bool hex4(unsigned& v)
    {
        if (i + 4 > t.size()) return fail("short \\u escape");
        v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = t[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= unsigned(c - '0');
            else if (c >= 'a' && c <= 'f') v |= unsigned(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= unsigned(c - 'A' + 10);
            else return fail("bad \\u escape");
        }
        return true;
    }
    bool str(std::string& out)
    {
        ++i;  // the opening quote
        while (i < t.size()) {
            const char c = t[i++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i >= t.size()) break;
            const char e = t[i++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = 0;
                if (!hex4(cp)) return false;
                if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < t.size() && t[i] == '\\' && t[i + 1] == 'u') {
                    i += 2;
                    unsigned lo = 0;
                    if (!hex4(lo)) return false;
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                utf8(out, cp);
                break;
            }
            default: return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }
    bool value(Value& v, int depth)
    {
        if (depth > 200) return fail("too deep");
        space();
        if (i >= t.size()) return fail("unexpected end");
        const char c = t[i];
        if (c == '{') {
            v = Value::object();
            ++i;
            space();
            if (i < t.size() && t[i] == '}') return ++i, true;
            while (true) {
                space();
                if (i >= t.size() || t[i] != '"') return fail("expected a key");
                std::string key;
                if (!str(key)) return false;
                space();
                if (i >= t.size() || t[i] != ':') return fail("expected ':'");
                ++i;
                Value item;
                if (!value(item, depth + 1)) return false;
                v.fields.emplace_back(std::move(key), std::move(item));
                space();
                if (i < t.size() && t[i] == ',') {
                    ++i;
                    continue;
                }
                if (i < t.size() && t[i] == '}') return ++i, true;
                return fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            v = Value::array();
            ++i;
            space();
            if (i < t.size() && t[i] == ']') return ++i, true;
            while (true) {
                Value item;
                if (!value(item, depth + 1)) return false;
                v.items.push_back(std::move(item));
                space();
                if (i < t.size() && t[i] == ',') {
                    ++i;
                    continue;
                }
                if (i < t.size() && t[i] == ']') return ++i, true;
                return fail("expected ',' or ']'");
            }
        }
        if (c == '"') {
            v = Value::string({});
            return str(v.s);
        }
        if (t.compare(i, 4, "true") == 0) return i += 4, v = Value::boolean(true), true;
        if (t.compare(i, 5, "false") == 0) return i += 5, v = Value::boolean(false), true;
        if (t.compare(i, 4, "null") == 0) return i += 4, v = Value(), true;
        if (c == '-' || (c >= '0' && c <= '9')) {
            const char* start = t.c_str() + i;
            char* end = nullptr;
            const double d = std::strtod(start, &end);
            if (end == start) return fail("bad number");
            i += size_t(end - start);
            v = Value::number(d);
            return true;
        }
        return fail("unexpected character");
    }
};

void quote(std::string& out, const std::string& s)
{
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else out += char(c);
        }
    }
    out += '"';
}

void writeTo(std::string& out, const Value& v, int indent, int level)
{
    auto newline = [&](int l) {
        if (indent <= 0) return;
        out += '\n';
        out.append(size_t(indent * l), ' ');
    };
    switch (v.kind) {
    case Value::Kind::Null: out += "null"; break;
    case Value::Kind::Bool: out += v.b ? "true" : "false"; break;
    case Value::Kind::Number: {
        if (!std::isfinite(v.n)) {
            out += "null";
            break;
        }
        char buf[40];
        if (v.n == std::floor(v.n) && std::abs(v.n) < 1e15) std::snprintf(buf, sizeof buf, "%.0f", v.n);
        else std::snprintf(buf, sizeof buf, "%.17g", v.n);
        out += buf;
        break;
    }
    case Value::Kind::String: quote(out, v.s); break;
    case Value::Kind::Array: {
        out += '[';
        // Short arrays of numbers stay on one line (points, planes).
        bool flat = true;
        for (const Value& it : v.items) flat = flat && (it.isNumber() || it.isBool());
        for (size_t k = 0; k < v.items.size(); ++k) {
            if (k) out += flat && indent > 0 ? ", " : ",";
            if (!flat) newline(level + 1);
            writeTo(out, v.items[k], flat ? 0 : indent, level + 1);
        }
        if (!flat && !v.items.empty()) newline(level);
        out += ']';
        break;
    }
    case Value::Kind::Object: {
        out += '{';
        for (size_t k = 0; k < v.fields.size(); ++k) {
            if (k) out += ',';
            newline(level + 1);
            quote(out, v.fields[k].first);
            out += indent > 0 ? ": " : ":";
            writeTo(out, v.fields[k].second, indent, level + 1);
        }
        if (!v.fields.empty()) newline(level);
        out += '}';
        break;
    }
    }
}

}  // namespace

std::optional<Value> parse(const std::string& text, std::string* why)
{
    Reader r{text, 0, {}};
    Value v;
    if (!r.value(v, 0)) {
        if (why) *why = r.why;
        return std::nullopt;
    }
    r.space();
    if (r.i != text.size()) {
        if (why) *why = tr("text after the end, at character %1", std::to_string(r.i));
        return std::nullopt;
    }
    return v;
}

std::string write(const Value& v, int indent)
{
    std::string out;
    writeTo(out, v, indent, 0);
    return out;
}

}  // namespace dn::json
