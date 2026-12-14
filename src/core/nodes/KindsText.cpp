// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Text nodes (docs/commands/nodes.md, 节点 › 文字): joining, formatting, splitting, measuring and searching text.
// Lengths and positions count characters (UTF-8 is read as characters, not bytes).
#include <cmath>
#include <cstdio>

#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

namespace dn::nodes::kindlib {

namespace {

// The characters of UTF-8 text (each a piece of one to four bytes).
std::vector<std::string> characters(const std::string& s)
{
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        out.push_back(s.substr(i, n));
        i += n;
    }
    return out;
}

// The character position of byte `at` in s.
long long charIndex(const std::string& s, size_t at)
{
    long long n = 0;
    for (size_t i = 0; i < at && i < s.size(); ++i)
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) ++n;
    return n;
}

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::string fixed(double d, long long decimals)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", int(decimals), d);
    std::string s = buf;
    if (s.find_first_not_of("-0.") == std::string::npos && s[0] == '-') s.erase(0, 1);  // no "-0.00"
    return s;
}

}  // namespace

std::vector<NodeKind> textKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("text.concat", "Concatenate", "Text");
        k.inputs = {in("A", Type::Text, text("")), in("B", Type::Text, text(""))};
        k.outputs = {out("Result", Type::Text)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::text(words(a.in[0]) + words(a.in[1])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("text.join", "Join Text", "Text");
        k.inputs = {whole("Texts", Type::Text), in("Separator", Type::Text, text(", "))};
        k.outputs = {out("Result", Type::Text)};
        k.run = [](RunArgs& a, std::string&) {
            std::string r;
            const std::string sep = words(a.in[1]);
            for (size_t i = 0; i < a.in[0].size(); ++i) r += (i ? sep : std::string()) + toText(a.in[0][i]);  // an empty item: ""
            a.out[0].push_back(Value::text(r));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // {0} .. {3} are A .. D; {0:2} writes a number with 2 decimals; {{ and }} are braces.
        NodeKind k = kind("text.format", "Format", "Text");
        k.inputs = {in("Format", Type::Text, text("{0}"))};
        for (const char* n : {"A", "B", "C", "D"}) k.inputs.push_back(maybe(in(n, Type::Any)));
        k.outputs = {out("Text", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::string f = words(a.in[0]);
            std::string r;
            for (size_t i = 0; i < f.size(); ++i) {
                const char c = f[i];
                if ((c == '{' || c == '}') && i + 1 < f.size() && f[i + 1] == c) {
                    r += c;
                    ++i;
                    continue;
                }
                if (c != '{') {
                    r += c;
                    continue;
                }
                const size_t close = f.find('}', i);
                if (close == std::string::npos) {
                    error = tr("A { in the format is not closed.");
                    return false;
                }
                const std::string body = f.substr(i + 1, close - i - 1);
                const size_t colon = body.find(':');
                const auto idx = readNumber(body.substr(0, colon));
                if (!idx || *idx < 0 || *idx > 3 || *idx != std::floor(*idx)) {
                    error = tr("{%1} is not one of {0} to {3}.", body);
                    return false;
                }
                const Data& v = a.in[size_t(*idx) + 1];
                if (v.empty()) {
                    error = tr("The format uses {%1}, which is not given.", body.substr(0, colon));
                    return false;
                }
                if (colon != std::string::npos) {
                    const auto dec = readNumber(body.substr(colon + 1));
                    const auto n = convert(v[0], Type::Number);
                    if (!dec || *dec < 0 || *dec > 12 || !n) {
                        error = tr("{%1}: after the colon comes a number of decimals (0 to 12), for a number.", body);
                        return false;
                    }
                    r += fixed(*n->asNumber(), (long long)*dec);
                } else r += toText(v[0]);
                i = close;
            }
            a.out[0].push_back(Value::text(r));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("text.split", "Split Text", "Text");
        k.inputs = {in("Text", Type::Text, text("")), in("Separator", Type::Text, text(","))};
        k.outputs = {out("Parts", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::string s = words(a.in[0]), sep = words(a.in[1]);
            if (sep.empty()) {
                error = tr("The separator is empty.");
                return false;
            }
            size_t from = 0;
            for (size_t at; (at = s.find(sep, from)) != std::string::npos; from = at + sep.size())
                a.out[0].push_back(Value::text(s.substr(from, at - from)));
            a.out[0].push_back(Value::text(s.substr(from)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("text.length", "Text Length", "Text");
        k.inputs = {in("Text", Type::Text, text(""))};
        k.outputs = {out("Length", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::integer((long long)characters(words(a.in[0])).size()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("text.number", "Number to Text", "Text");
        k.inputs = {in("Number", Type::Number, num(0)), in("Decimals", Type::Integer, integer(2))};
        k.outputs = {out("Text", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long d = integerOf(a.in[1]);
            if (d < 0 || d > 12) {
                error = tr("Decimals must be between 0 and 12.");
                return false;
            }
            a.out[0].push_back(Value::text(fixed(number(a.in[0]), d)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("text.contains", "Text Contains", "Text");
        k.inputs = {in("Text", Type::Text, text("")), in("Search", Type::Text, text("")), in("Match Case", Type::Boolean, boolean(false))};
        k.outputs = {out("Found", Type::Boolean), out("Index", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            std::string s = words(a.in[0]), q = words(a.in[1]);
            if (!yes(a.in[2])) s = lower(s), q = lower(q);
            const size_t at = s.find(q);
            a.out[0].push_back(Value::boolean(at != std::string::npos));
            a.out[1].push_back(Value::integer(at == std::string::npos ? -1 : charIndex(s, at)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("text.replace", "Replace Text", "Text");
        k.inputs = {in("Text", Type::Text, text("")), in("Find", Type::Text, text("")), in("Replace With", Type::Text, text(""))};
        k.outputs = {out("Result", Type::Text), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            std::string s = words(a.in[0]);
            const std::string f = words(a.in[1]), w = words(a.in[2]);
            long long n = 0;
            if (!f.empty())
                for (size_t at = 0; (at = s.find(f, at)) != std::string::npos; at += w.size(), ++n) s.replace(at, f.size(), w);
            a.out[0].push_back(Value::text(s));
            a.out[1].push_back(Value::integer(n));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("text.case", "Text Case", "Text");
        k.inputs = {in("Text", Type::Text, text(""))};
        k.outputs = {out("Upper", Type::Text), out("Lower", Type::Text)};
        k.run = [](RunArgs& a, std::string&) {
            std::string up = words(a.in[0]);
            for (char& c : up)
                if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
            a.out[0].push_back(Value::text(up));
            a.out[1].push_back(Value::text(lower(words(a.in[0]))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

}  // namespace dn::nodes::kindlib
