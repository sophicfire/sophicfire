// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/IfcFile.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace dn::ifc {

namespace {
const Value kMissing;

void appendUtf8(std::string& out, unsigned long cp)
{
    if (cp < 0x80) out += char(cp);
    else if (cp < 0x800) out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
    else if (cp < 0x10000) out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
    else out += char(0xF0 | (cp >> 18)), out += char(0x80 | ((cp >> 12) & 0x3F)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
}
int hexDigit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
// `n` hex digits at s[p...]; -1 when they are not there.
long hexAt(const std::string& s, size_t p, int n)
{
    if (p + size_t(n) > s.size()) return -1;
    long v = 0;
    for (int k = 0; k < n; ++k) {
        const int d = hexDigit(s[p + size_t(k)]);
        if (d < 0) return -1;
        v = v * 16 + d;
    }
    return v;
}

struct Reader {
    const std::string& t;
    size_t p = 0;
    std::string why;

    explicit Reader(const std::string& text) : t(text) {}
    bool end() const { return p >= t.size(); }
    void skip()
    {
        for (;;) {
            while (p < t.size() && (t[p] == ' ' || t[p] == '\n' || t[p] == '\r' || t[p] == '\t')) ++p;
            if (p + 1 < t.size() && t[p] == '/' && t[p + 1] == '*') {
                const size_t e = t.find("*/", p + 2);
                p = e == std::string::npos ? t.size() : e + 2;
                continue;
            }
            return;
        }
    }
    bool take(char c)
    {
        skip();
        if (p < t.size() && t[p] == c) {
            ++p;
            return true;
        }
        return false;
    }
    // A keyword (letters, digits, _ and -), upper case.
    std::string word()
    {
        skip();
        std::string w;
        while (p < t.size() && (std::isalnum(static_cast<unsigned char>(t[p])) || t[p] == '_' || t[p] == '-')) w += char(std::toupper(static_cast<unsigned char>(t[p++])));
        return w;
    }
    bool fail(const std::string& s)
    {
        if (why.empty()) why = s;
        return false;
    }
    // The raw contents of a string whose opening quote is at p; p is left after its closing quote.
    bool rawString(std::string& raw)
    {
        ++p;
        for (;;) {
            const size_t q = t.find('\'', p);
            if (q == std::string::npos) return fail("a string is not closed");
            raw.append(t, p, q - p);
            p = q + 1;
            if (p < t.size() && t[p] == '\'') {  // a doubled quote: one quote, and the string goes on
                raw += "''";
                ++p;
                continue;
            }
            return true;
        }
    }
    bool value(Value& v, int depth)
    {
        skip();
        if (end()) return fail("the file ends inside an entity");
        if (depth > 64) return fail("lists nested too deep");
        const char c = t[p];
        if (c == '$') {
            ++p;
            v.kind = Value::Kind::Null;
            return true;
        }
        if (c == '*') {
            ++p;
            v.kind = Value::Kind::Derived;
            return true;
        }
        if (c == '#') {
            ++p;
            char* e = nullptr;
            v.i = std::strtoll(t.c_str() + p, &e, 10);
            if (e == t.c_str() + p) return fail("a reference without a number");
            p = size_t(e - t.c_str());
            v.kind = Value::Kind::Ref;
            return true;
        }
        if (c == '\'') {
            std::string raw;
            if (!rawString(raw)) return false;
            v.kind = Value::Kind::String;
            v.s = decode(raw);
            return true;
        }
        if (c == '"') {  // a binary value: kept as its text
            const size_t q = t.find('"', p + 1);
            if (q == std::string::npos) return fail("a binary value is not closed");
            v.kind = Value::Kind::String;
            v.s.assign(t, p + 1, q - p - 1);
            p = q + 1;
            return true;
        }
        if (c == '.') {
            const size_t q = t.find('.', p + 1);
            if (q == std::string::npos || q - p > 80) return fail("an enumeration is not closed");
            v.kind = Value::Kind::Enum;
            v.s.assign(t, p + 1, q - p - 1);
            p = q + 1;
            return true;
        }
        if (c == '(') {
            ++p;
            v.kind = Value::Kind::List;
            skip();
            if (p < t.size() && t[p] == ')') {
                ++p;
                return true;
            }
            for (;;) {
                v.list.emplace_back();
                if (!value(v.list.back(), depth + 1)) return false;
                if (take(',')) continue;
                if (take(')')) return true;
                return fail(end() ? "the file ends inside a list" : "a list is not closed");
            }
        }
        if (c == '-' || c == '+' || (c >= '0' && c <= '9')) {
            char* e = nullptr;
            const char* s = t.c_str() + p;
            const double d = std::strtod(s, &e);
            if (e == s) return fail("a number that cannot be read");
            bool real = false;
            for (const char* q = s; q < e; ++q) real = real || *q == '.' || *q == 'E' || *q == 'e';
            p = size_t(e - t.c_str());
            if (real) v.kind = Value::Kind::Real, v.r = d;
            else v.kind = Value::Kind::Int, v.i = std::strtoll(s, nullptr, 10);
            return true;
        }
        if (std::isalpha(static_cast<unsigned char>(c))) {  // a value with its type's name
            v.kind = Value::Kind::Typed;
            v.s = word();
            if (!take('(')) return fail("a typed value without its value");
            v.list.emplace_back();
            if (!value(v.list.back(), depth + 1)) return false;
            // IFCX(a, b) does not occur in IFC; tolerate it as a list.
            while (take(',')) {
                v.list.emplace_back();
                if (!value(v.list.back(), depth + 1)) return false;
            }
            if (!take(')')) return fail("a typed value is not closed");
            return true;
        }
        return fail(std::string("an unexpected character '") + c + "'");
    }
    // The values in the brackets that open at p.
    bool arguments(std::vector<Value>& args)
    {
        if (!take('(')) return fail("an entity without its values");
        skip();
        if (p < t.size() && t[p] == ')') {
            ++p;
            return true;
        }
        for (;;) {
            args.emplace_back();
            if (!value(args.back(), 0)) return false;
            if (take(',')) continue;
            if (take(')')) return true;
            return fail(end() ? "the file ends inside an entity" : "an entity's values are not closed");
        }
    }
};
}  // namespace

double Value::number(double fallback) const
{
    const Value& v = plain();
    if (v.kind == Kind::Real) return v.r;
    if (v.kind == Kind::Int) return double(v.i);
    return fallback;
}
std::string Value::text() const
{
    const Value& v = plain();
    return v.kind == Kind::String || v.kind == Kind::Enum ? v.s : std::string();
}
bool Value::truth(bool fallback) const
{
    const Value& v = plain();
    if (v.kind != Kind::Enum) return fallback;
    if (v.s == "T" || v.s == "TRUE") return true;
    if (v.s == "F" || v.s == "FALSE") return false;
    return fallback;
}
const Value& Value::at(size_t k) const { return kind == Kind::List && k < list.size() ? list[k] : kMissing; }
const Value& Entity::arg(size_t k) const { return k < args.size() ? args[k] : kMissing; }

const Entity* File::find(long long id) const
{
    const auto it = index.find(id);
    return it == index.end() ? nullptr : &entities[it->second];
}
const Entity* File::find(const Value& ref) const { return ref.kind == Value::Kind::Ref ? find(ref.i) : nullptr; }

bool parse(const std::string& text, File& out, std::string& why)
{
    out = File();
    Reader r(text);
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) r.p = 3;
    r.skip();
    if (text.compare(r.p, 12, "ISO-10303-21") != 0) {
        why = "it does not begin with ISO-10303-21, so it is not an IFC text file";
        return false;
    }
    r.p += 12;
    r.take(';');
    // The header: FILE_SCHEMA names the schema, FILE_NAME the program that wrote it.
    if (r.word() != "HEADER" || !r.take(';')) {
        why = "it has no HEADER section";
        return false;
    }
    for (;;) {
        const std::string w = r.word();
        if (w.empty()) {
            why = r.end() ? "the file ends inside its header" : "its header cannot be read";
            return false;
        }
        if (w == "ENDSEC") {
            r.take(';');
            break;
        }
        std::vector<Value> args;
        if (!r.arguments(args) || !r.take(';')) {
            why = "its header cannot be read (" + (r.why.empty() ? std::string("a line is not closed") : r.why) + ")";
            return false;
        }
        if (w == "FILE_SCHEMA" && !args.empty()) out.schema = args[0].isList() ? args[0].at(0).text() : args[0].text();
        if (w == "FILE_NAME" && args.size() > 5) out.application = args[5].text();
    }
    for (char& c : out.schema) c = char(std::toupper(static_cast<unsigned char>(c)));
    if (out.schema.empty()) {
        why = "its header names no schema";
        return false;
    }
    if (r.word() != "DATA" || !r.take(';')) {
        why = "it has no DATA section";
        return false;
    }
    out.entities.reserve(text.size() / 60);
    for (;;) {
        r.skip();
        if (r.end()) {
            why = "the file ends in the middle: its data section is not closed after " + std::to_string(out.entities.size()) + " entities (it was cut off)";
            return false;
        }
        if (text[r.p] != '#') {
            const std::string w = r.word();
            if (w == "ENDSEC") break;
            why = "a line of its data cannot be read after entity " + (out.entities.empty() ? std::string("0") : "#" + std::to_string(out.entities.back().id));
            return false;
        }
        ++r.p;
        char* e = nullptr;
        Entity ent;
        ent.id = std::strtoll(text.c_str() + r.p, &e, 10);
        r.p = size_t(e - text.c_str());
        if (!r.take('=')) {
            why = "entity #" + std::to_string(ent.id) + " cannot be read";
            return false;
        }
        r.skip();
        if (r.p < text.size() && text[r.p] == '(') {
            // A complex instance, "#1=(A(...)B(...));": IFC files do not use them. Passed over.
            int depth = 0;
            while (r.p < text.size()) {
                const char c = text[r.p];
                if (c == '\'') {
                    std::string raw;
                    if (!r.rawString(raw)) break;
                    continue;
                }
                ++r.p;
                if (c == '(') ++depth;
                else if (c == ')') --depth;
                else if (c == ';' && depth <= 0) break;
            }
            continue;
        }
        ent.type = r.word();
        if (ent.type.empty() || !r.arguments(ent.args) || !r.take(';')) {
            if (r.end() || r.why.rfind("the file ends", 0) == 0)
                why = "the file ends in the middle of entity #" + std::to_string(ent.id) + " (it was cut off)";
            else
                why = "entity #" + std::to_string(ent.id) + " cannot be read" + (r.why.empty() ? std::string() : ": " + r.why);
            return false;
        }
        out.index[ent.id] = out.entities.size();
        out.entities.push_back(std::move(ent));
    }
    return true;
}

std::string decode(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size());
    for (size_t p = 0; p < raw.size();) {
        const char c = raw[p];
        if (c == '\'' && p + 1 < raw.size() && raw[p + 1] == '\'') {
            out += '\'';
            p += 2;
            continue;
        }
        if (c != '\\') {
            out += c;  // bytes above 127 are taken as the UTF-8 some programs write
            ++p;
            continue;
        }
        if (p + 1 < raw.size() && raw[p + 1] == '\\') {
            out += '\\';
            p += 2;
            continue;
        }
        if (raw.compare(p, 3, "\\S\\") == 0 && p + 3 < raw.size()) {  // a character of the upper half of ISO 8859-1
            appendUtf8(out, static_cast<unsigned char>(raw[p + 3]) + 128ul);
            p += 4;
            continue;
        }
        if (raw.compare(p, 3, "\\X\\") == 0) {
            const long v = hexAt(raw, p + 3, 2);
            if (v >= 0) {
                appendUtf8(out, static_cast<unsigned long>(v));
                p += 5;
                continue;
            }
        }
        if (raw.compare(p, 4, "\\X2\\") == 0 || raw.compare(p, 4, "\\X4\\") == 0) {
            const int digits = raw[p + 2] == '2' ? 4 : 8;
            size_t q = p + 4;
            unsigned long high = 0;
            for (;;) {
                const long v = hexAt(raw, q, digits);
                if (v < 0) break;
                q += size_t(digits);
                unsigned long cp = static_cast<unsigned long>(v);
                if (digits == 4 && cp >= 0xD800 && cp < 0xDC00) {  // the first half of a pair
                    high = cp;
                    continue;
                }
                if (digits == 4 && cp >= 0xDC00 && cp < 0xE000 && high) cp = 0x10000 + ((high - 0xD800) << 10) + (cp - 0xDC00);
                high = 0;
                appendUtf8(out, cp);
            }
            if (raw.compare(q, 4, "\\X0\\") == 0) q += 4;
            p = q;
            continue;
        }
        if (raw.compare(p, 2, "\\P") == 0 && p + 3 < raw.size() && raw[p + 3] == '\\') {  // \PA\: which page \S\ means
            p += 4;
            continue;
        }
        out += c;
        ++p;
    }
    return out;
}

std::string encode(const std::string& utf8)
{
    std::string out;
    out.reserve(utf8.size() + 8);
    std::string wide;  // hex of a run of characters outside ASCII
    bool wide4 = false;
    auto flush = [&] {
        if (wide.empty()) return;
        out += wide4 ? "\\X4\\" : "\\X2\\";
        out += wide;
        out += "\\X0\\";
        wide.clear();
        wide4 = false;
    };
    for (size_t p = 0; p < utf8.size();) {
        const unsigned char c = static_cast<unsigned char>(utf8[p]);
        if (c >= 0x20 && c < 0x7F) {
            flush();
            if (c == '\'') out += "''";
            else if (c == '\\') out += "\\\\";
            else out += char(c);
            ++p;
            continue;
        }
        unsigned long cp = c;
        int more = 0;
        if (c >= 0xF0) cp = c & 0x07, more = 3;
        else if (c >= 0xE0) cp = c & 0x0F, more = 2;
        else if (c >= 0xC0) cp = c & 0x1F, more = 1;
        ++p;
        for (int k = 0; k < more && p < utf8.size(); ++k, ++p) cp = (cp << 6) | (static_cast<unsigned char>(utf8[p]) & 0x3F);
        char hex[12];
        if (cp > 0xFFFF) {
            if (!wide.empty() && !wide4) flush();
            wide4 = true;
            std::snprintf(hex, sizeof hex, "%08lX", cp);
        } else {
            if (!wide.empty() && wide4) flush();
            std::snprintf(hex, sizeof hex, "%04lX", cp);
        }
        wide += hex;
    }
    flush();
    return out;
}

std::string real(double v)
{
    if (!std::isfinite(v)) v = 0;
    if (v == 0) return "0.";
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.15G", v);
    if (std::strtod(buf, nullptr) != v) std::snprintf(buf, sizeof buf, "%.17G", v);
    std::string s = buf;
    const size_t e = s.find('E');
    if (s.find('.') == std::string::npos) s.insert(e == std::string::npos ? s.size() : e, ".");
    return s;
}

namespace {
const char kAlphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_$";
}

std::string guid(const ON_UUID& id)
{
    unsigned char b[16];
    b[0] = static_cast<unsigned char>(id.Data1 >> 24), b[1] = static_cast<unsigned char>(id.Data1 >> 16);
    b[2] = static_cast<unsigned char>(id.Data1 >> 8), b[3] = static_cast<unsigned char>(id.Data1);
    b[4] = static_cast<unsigned char>(id.Data2 >> 8), b[5] = static_cast<unsigned char>(id.Data2);
    b[6] = static_cast<unsigned char>(id.Data3 >> 8), b[7] = static_cast<unsigned char>(id.Data3);
    std::memcpy(b + 8, id.Data4, 8);
    // The first byte gives two characters, each further three bytes four.
    std::string out;
    auto put = [&](unsigned long v, int chars) {
        std::string part(size_t(chars), '0');
        for (int k = chars - 1; k >= 0; --k) part[size_t(k)] = kAlphabet[v & 63], v >>= 6;
        out += part;
    };
    put(b[0], 2);
    for (int k = 1; k < 16; k += 3) put((static_cast<unsigned long>(b[k]) << 16) | (static_cast<unsigned long>(b[k + 1]) << 8) | b[k + 2], 4);
    return out;
}

bool isGuid(const std::string& s)
{
    if (s.size() != 22 || s[0] < '0' || s[0] > '3') return false;
    for (char c : s)
        if (!std::strchr(kAlphabet, c) || c == 0) return false;
    return true;
}

}  // namespace dn::ifc
