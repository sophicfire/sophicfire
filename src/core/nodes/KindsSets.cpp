// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card L, sets (docs/commands/maths_sets_nodes.md): more list and sequence nodes, set operations (a set is a
// list with each member once; members compare by value: numbers by number, text by text, points by place) and text
// (by characters, not bytes). Registered with addKindSource.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <mutex>
#include <random>
#include <regex>
#include <set>
#include <unordered_map>

#include "core/Lettering.h"
#include "core/Tr.h"
#include "core/nodes/Expression.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/KindsMathsSets.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {

namespace {
using namespace kindlib;

NodeKind said(NodeKind k, const char* description)
{
    addKindDescription(k.key, description);
    return k;
}

std::optional<double> scalarOf(const Value& v)
{
    if (const double* d = v.asNumber()) return *d;
    if (const long long* i = v.asInteger()) return double(*i);
    if (const bool* b = v.asBoolean()) return *b ? 1.0 : 0.0;
    return std::nullopt;
}

// What a member is compared by: two values with the same key are the same member.
std::string memberKey(const Value& v)
{
    if (const auto s = scalarOf(v)) return "n" + toText(Value::number(*s));
    if (const std::string* t = v.asText()) return "t" + *t;
    if (const auto* g = v.asGeometry()) return "g" + std::to_string(reinterpret_cast<std::uintptr_t>(g->get()));
    if (v.empty()) return "-";
    return std::to_string(int(v.type())) + toText(v);
}

std::vector<std::string> keys(const Data& d)
{
    std::vector<std::string> k;
    k.reserve(d.size());
    for (const Value& v : d) k.push_back(memberKey(v));
    return k;
}

// Each member once, in the order first met.
Data distinct(const Data& d)
{
    std::set<std::string> seen;
    Data out;
    for (const Value& v : d)
        if (seen.insert(memberKey(v)).second) out.push_back(v);
    return out;
}

std::uint64_t seedOf(const Data& d) { return std::uint64_t(integerOf(d)); }
double unit(std::mt19937_64& g) { return double(g() >> 11) * (1.0 / 9007199254740992.0); }

// ---- text by characters (UTF-8)
std::vector<std::string> characters(const std::string& s)
{
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        n = std::min(n, s.size() - i);
        out.push_back(s.substr(i, n));
        i += n;
    }
    return out;
}
long long codeOf(const std::string& ch)
{
    const unsigned char c = static_cast<unsigned char>(ch[0]);
    if (ch.size() == 1) return c;
    long long v = ch.size() == 2 ? (c & 0x1F) : ch.size() == 3 ? (c & 0x0F) : (c & 0x07);
    for (size_t i = 1; i < ch.size(); ++i) v = (v << 6) | (static_cast<unsigned char>(ch[i]) & 0x3F);
    return v;
}
std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

size_t levenshtein(const std::vector<std::string>& a, const std::vector<std::string>& b)
{
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t diag = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t up = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diag + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diag = up;
        }
    }
    return row[b.size()];
}

// * any run of characters, ? one character, # one digit.
bool wildcard(const std::vector<std::string>& t, size_t i, const std::vector<std::string>& p, size_t j)
{
    while (j < p.size()) {
        if (p[j] == "*") {
            while (j < p.size() && p[j] == "*") ++j;
            if (j == p.size()) return true;
            for (size_t k = i; k <= t.size(); ++k)
                if (wildcard(t, k, p, j)) return true;
            return false;
        }
        if (i >= t.size()) return false;
        const bool ok = p[j] == "?" || (p[j] == "#" ? (t[i].size() == 1 && std::isdigit(static_cast<unsigned char>(t[i][0]))) : p[j] == t[i]);
        if (!ok) return false;
        ++i, ++j;
    }
    return i == t.size();
}

// Natural order: runs of digits by their number, the rest without regard to capitals.
bool naturalBefore(const std::string& a, const std::string& b)
{
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const bool da = std::isdigit(static_cast<unsigned char>(a[i])), db = std::isdigit(static_cast<unsigned char>(b[j]));
        if (da && db) {
            size_t ie = i, je = j;
            while (ie < a.size() && std::isdigit(static_cast<unsigned char>(a[ie]))) ++ie;
            while (je < b.size() && std::isdigit(static_cast<unsigned char>(b[je]))) ++je;
            std::string x = a.substr(i, ie - i), y = b.substr(j, je - j);
            x.erase(0, std::min(x.find_first_not_of('0'), x.size() - 1));
            y.erase(0, std::min(y.find_first_not_of('0'), y.size() - 1));
            if (x.size() != y.size()) return x.size() < y.size();
            if (x != y) return x < y;
            i = ie, j = je;
            continue;
        }
        const char x = char(std::tolower(static_cast<unsigned char>(a[i]))), y = char(std::tolower(static_cast<unsigned char>(b[j])));
        if (x != y) return static_cast<unsigned char>(x) < static_cast<unsigned char>(y);
        ++i, ++j;
    }
    return a.size() - i < b.size() - j;
}

// A distance between two values for Find Similar Member: numbers by difference, points by distance, text by edits.
double distance(const Value& a, const Value& b)
{
    const auto x = scalarOf(a), y = scalarOf(b);
    if (x && y) return std::abs(*x - *y);
    if ((a.asPoint() || a.asVector()) && (b.asPoint() || b.asVector())) {
        const ON_3dVector p = *convert(a, Type::Vector)->asVector(), q = *convert(b, Type::Vector)->asVector();
        return (p - q).Length();
    }
    if (a.asText() && b.asText()) return double(levenshtein(characters(*a.asText()), characters(*b.asText())));
    return memberKey(a) == memberKey(b) ? 0.0 : INFINITY;
}

std::mutex& textCurveMutex()
{
    static std::mutex m;
    return m;
}
// Card 77H: without the window (tests, a headless run) the text is drawn in our own monoline letters (core/Lettering),
// their strokes given width and outlined as closed curves, so Text Curves and Text Along Curve still give letters (the
// font name is not used: the window's fonts are Qt's).
std::vector<std::shared_ptr<const ON_Curve>> strokeFontCurves(const std::string& text, const std::string&, double height)
{
    std::vector<std::shared_ptr<const ON_Curve>> out;
    if (!(height > 0)) return out;
    lettering::FontSet f;
    f.hand = lettering::Hand::Print;
    f.height = height;
    const lettering::Line line = lettering::layText(text, f);
    if (!line.box.IsValid()) return out;
    ON_BoundingBox box = line.box;
    box.m_min -= ON_3dVector(line.stroke, line.stroke, 0), box.m_max += ON_3dVector(line.stroke, line.stroke, 0);
    lettering::Region r(box, height / 40);
    if (!r.ok()) return out;
    for (const auto& st : line.strokes) r.addStroke(st, line.stroke);
    for (const ON_2dPoint& d : line.dots) r.addDisc(d, 0.75 * line.stroke);
    for (auto& c : r.finished().outlines(height * 1e-4)) out.push_back(std::shared_ptr<const ON_Curve>(c.release()));
    return out;
}

TextCurveMaker& textCurveMaker()
{
    static TextCurveMaker m = strokeFontCurves;
    return m;
}

// Two sets in, a set out.
NodeKind setOp(const char* key, const char* name, const char* output, std::function<Data(const Data&, const Data&)> f, const char* description)
{
    NodeKind k = kind(key, name, "Sets");
    k.inputs = {whole("A", Type::Any), whole("B", Type::Any)};
    k.outputs = {out(output, Type::Any)};
    k.run = [f](RunArgs& a, std::string&) {
        a.out[0] = f(a.in[0], a.in[1]);
        return true;
    };
    return said(std::move(k), description);
}
// Two sets in, a switch out.
NodeKind setTest(const char* key, const char* name, std::function<bool(const Data&, const Data&)> f, const char* description)
{
    NodeKind k = kind(key, name, "Sets");
    k.inputs = {whole("A", Type::Any), whole("B", Type::Any)};
    k.outputs = {out("Result", Type::Boolean)};
    k.run = [f](RunArgs& a, std::string&) {
        a.out[0].push_back(Value::boolean(f(a.in[0], a.in[1])));
        return true;
    };
    return said(std::move(k), description);
}

std::string modeWord(const Data& d)
{
    std::string m = lower(words(d));
    m.erase(std::remove(m.begin(), m.end(), ' '), m.end());
    return m;
}

std::vector<NodeKind> makeSetsKinds()
{
    std::vector<NodeKind> ks;
    // ---- lists
    {
        NodeKind k = kind("sets.combine", "Combine Data", "List");
        for (const char* n : {"A", "B", "C", "D"}) k.inputs.push_back(maybe(whole(n, Type::Any)));
        k.outputs = {out("Result", Type::Any), out("Index", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            size_t n = 0;
            for (const Data& d : a.in) n = std::max(n, d.size());
            for (size_t i = 0; i < n; ++i) {
                Value v;
                long long from = -1;
                for (size_t s = 0; s < a.in.size() && from < 0; ++s)
                    if (i < a.in[s].size() && !a.in[s][i].empty()) v = a.in[s][i], from = (long long)s;
                a.out[0].push_back(v);
                a.out[1].push_back(Value::integer(from));
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Item by item, the first of A to D that is not empty, and which input it came from")));
    }
    {
        NodeKind k = kind("sets.longest", "Longest List", "List");
        k.inputs = {whole("A", Type::Any), whole("B", Type::Any), in("Mode", Type::Text, text("Repeat Last"))};
        k.outputs = {out("A", Type::Any), out("B", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::string m = modeWord(a.in[2]);
            const int mode = m == "repeatlast" || m == "last" ? 0 : m == "repeatfirst" || m == "first" ? 1 : m == "wrap" ? 2 : m == "flip" ? 3 : -1;
            if (mode < 0) {
                error = tr("Mode is Repeat Last, Repeat First, Wrap or Flip.");
                return false;
            }
            const size_t n = std::max(a.in[0].size(), a.in[1].size());
            for (size_t s = 0; s < 2; ++s) {
                const Data& d = a.in[s];
                if (d.empty()) continue;
                const size_t len = d.size();
                for (size_t i = 0; i < n; ++i) {
                    size_t at = i;
                    if (i >= len) {
                        if (mode == 0) at = len - 1;
                        else if (mode == 1) at = 0;
                        else if (mode == 2) at = i % len;
                        else {
                            // Back and forth: 0 1 2 1 0 1 2 ...
                            const size_t period = len > 1 ? 2 * (len - 1) : 1, r = i % period;
                            at = r < len ? r : period - r;
                        }
                    }
                    a.out[s].push_back(d[at]);
                }
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Makes A and B as long as the longer: the shorter repeats its last or first item, wraps round or goes back and forth")));
    }
    {
        NodeKind k = kind("sets.shortest", "Shortest List", "List");
        k.inputs = {whole("A", Type::Any), whole("B", Type::Any), in("Mode", Type::Text, text("Trim End"))};
        k.outputs = {out("A", Type::Any), out("B", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::string m = modeWord(a.in[2]);
            const int mode = m == "trimend" || m == "end" ? 0 : m == "trimstart" || m == "start" ? 1 : m == "interpolate" ? 2 : -1;
            if (mode < 0) {
                error = tr("Mode is Trim End, Trim Start or Interpolate.");
                return false;
            }
            const size_t n = std::min(a.in[0].size(), a.in[1].size());
            for (size_t s = 0; s < 2; ++s) {
                const Data& d = a.in[s];
                for (size_t i = 0; i < n; ++i) {
                    size_t at = i;
                    if (mode == 1) at = d.size() - n + i;
                    else if (mode == 2) at = n == 1 ? 0 : size_t(std::llround(double(i) * double(d.size() - 1) / double(n - 1)));
                    a.out[s].push_back(d[at]);
                }
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Makes A and B as short as the shorter: the longer loses its end or start, or keeps items spread evenly")));
    }
    {
        NodeKind k = kind("sets.null", "Null Item", "List");
        k.inputs = {maybe(in("Item", Type::Any))};
        k.outputs = {out("Empty", Type::Boolean), out("Invalid", Type::Boolean), out("Description", Type::Text)};
        k.run = [](RunArgs& a, std::string&) {
            const Value v = a.in[0].empty() ? Value{} : a.in[0][0];
            const auto* g = v.asGeometry();
            const bool empty = v.empty(), broken = (g && (!*g || !(*g)->IsValid())) || (v.asNumber() && !std::isfinite(*v.asNumber()));
            a.out[0].push_back(Value::boolean(empty));
            a.out[1].push_back(Value::boolean(broken));
            a.out[2].push_back(Value::text(empty ? tr("Empty") : broken ? tr("Invalid %1", typeName(v.type())) : typeName(v.type())));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Whether an item is empty or invalid (broken geometry, a number that is not finite), and what it is")));
    }
    {
        NodeKind k = kind("sets.pickchoose", "Pick and Choose", "List");
        k.inputs = {whole("Pattern", Type::Integer, integer(0))};
        for (const char* n : {"A", "B", "C", "D"}) k.inputs.push_back(maybe(whole(n, Type::Any)));
        k.outputs = {out("Result", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const Data p = withoutEmpty(a, 0, "Pattern");
            size_t n = p.size();
            for (size_t s = 1; s < a.in.size(); ++s) n = std::max(n, a.in[s].size());
            if (p.empty()) return true;
            for (size_t i = 0; i < n; ++i) {
                const long long s = *p[i % p.size()].asInteger();
                if (s < 0 || s > 3) {
                    error = tr("Pattern holds 0 to 3 (A to D).");
                    return false;
                }
                const Data& d = a.in[size_t(s) + 1];
                a.out[0].push_back(d.empty() ? Value{} : d[std::min(i, d.size() - 1)]);
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Item by item, the pattern (0 to 3, repeating) says whether to take A's, B's, C's or D's item at that place")));
    }
    {
        NodeKind k = kind("sets.sift", "Sift Pattern", "List");
        k.inputs = {whole("List", Type::Any), whole("Pattern", Type::Integer, {Value::integer(0), Value::integer(1)})};
        k.outputs = {out("Output 0", Type::Any), out("Output 1", Type::Any), out("Output 2", Type::Any), out("Output 3", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const Data p = withoutEmpty(a, 1, "Pattern");
            if (p.empty()) return true;
            for (size_t i = 0; i < a.in[0].size(); ++i) {
                const long long s = *p[i % p.size()].asInteger();
                if (s < 0 || s > 3) {
                    error = tr("Pattern holds 0 to 3 (the outputs).");
                    return false;
                }
                // Every output keeps the list's places: empty where the item went elsewhere.
                for (size_t o = 0; o < 4; ++o) a.out[o].push_back(o == size_t(s) ? a.in[0][i] : Value{});
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Sends each item to output 0 to 3 by a repeating pattern; the other outputs get an empty item there, so places line up")));
    }
    {
        // A tree out: each branch of the list cut into branches of Size items ({path;0}, {path;1} ...).
        NodeKind k = kind("sets.partition", "Partition to Tree", "List");
        k.wholeTree = true;
        k.inputs = {in("List", Type::Any), in("Size", Type::Integer, integer(3))};
        k.outputs = {out("Chunks", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<long long> sizes;
            for (const Value& v : a.in[1])
                if (const long long* s = v.asInteger()) sizes.push_back(*s);
            if (sizes.empty() || std::any_of(sizes.begin(), sizes.end(), [](long long s) { return s < 1; })) {
                error = tr("Size must be at least 1.");
                return false;
            }
            Tree t;
            for (const Branch& b : (*a.inTrees)[0].branches) {
                size_t at = 0;
                for (int part = 0; at < b.items.size(); ++part) {
                    const size_t n = size_t(sizes[size_t(part) % sizes.size()]);
                    Path p = b.path;
                    p.push_back(part);
                    t.branches.push_back({p, Data(b.items.begin() + long(at), b.items.begin() + long(std::min(at + n, b.items.size())))});
                    at += n;
                }
            }
            (*a.outTrees)[0] = std::move(t);
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Cuts each branch into branches of Size items (several sizes repeat in turn)")));
    }
    // ---- sequences
    {
        NodeKind k = kind("sets.charseq", "Character Sequence", "List");
        k.inputs = {in("Count", Type::Integer, integer(10)), in("Characters", Type::Text, text("ABCDEFGHIJKLMNOPQRSTUVWXYZ")), in("Format", Type::Text, text("{0}"))};
        k.outputs = {out("Sequence", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[0]);
            const std::vector<std::string> pool = characters(words(a.in[1]));
            if (n < 0 || n > 100000 || pool.empty()) {
                error = tr("Count must be between 0 and 100000, with at least one character.");
                return false;
            }
            const std::string format = words(a.in[2]);
            const long long b = (long long)pool.size();
            for (long long i = 0; i < n; ++i) {
                // Counting as column names do: A ... Z, AA, AB ...
                std::string s;
                for (long long x = i + 1; x > 0; x = (x - 1) / b) s = pool[size_t((x - 1) % b)] + s;
                std::string f = format;
                const size_t at = f.find("{0}");
                if (at == std::string::npos) f = s;
                else f.replace(at, 3, s);
                a.out[0].push_back(Value::text(f));
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Names made of the characters, counting as column names do (A ... Z, AA, AB ...), put into Format at {0}")));
    }
    {
        NodeKind k = kind("sets.cullnth", "Cull Nth", "List");
        k.inputs = {whole("List", Type::Any), in("N", Type::Integer, integer(2))};
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[1]);
            if (n < 1) {
                error = tr("N must be at least 1.");
                return false;
            }
            for (size_t i = 0; i < a.in[0].size(); ++i)
                if ((long long)(i + 1) % n != 0) a.out[0].push_back(a.in[0][i]);
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Drops every Nth item (the Nth, the 2Nth ...)")));
    }
    {
        NodeKind k = kind("sets.fibonacci", "Fibonacci", "List");
        k.inputs = {in("A", Type::Number, num(0)), in("B", Type::Number, num(1)), in("Count", Type::Integer, integer(10))};
        k.outputs = {out("Series", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[2]);
            if (n < 0 || n > 100000) {
                error = tr("Count must be between 0 and 100000.");
                return false;
            }
            double x = number(a.in[0]), y = number(a.in[1]);
            for (long long i = 0; i < n; ++i) {
                a.out[0].push_back(Value::number(x));
                const double z = x + y;
                x = y, y = z;
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Count numbers, each the sum of the two before, starting with A and B")));
    }
    {
        NodeKind k = kind("sets.sequence", "Sequence", "List");
        k.inputs = {in("Notation", Type::Text, text("a + b")), in("Length", Type::Integer, integer(10)), whole("Initial", Type::Number, {Value::number(0), Value::number(1)})};
        k.outputs = {out("Sequence", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[1]);
            if (n < 0 || n > 100000) {
                error = tr("Length must be between 0 and 100000.");
                return false;
            }
            std::vector<double> s;
            for (const Value& v : a.in[2])
                if (const double* d = v.asNumber()) s.push_back(*d);
            const std::string e = words(a.in[0]);
            while ((long long)s.size() < n) {
                // b is the item before, a the one before that (as in a + b), i the place being filled.
                const size_t m = s.size();
                std::map<std::string, double> vars = {{"i", double(m)}, {"b", m >= 1 ? s[m - 1] : 0.0}, {"a", m >= 2 ? s[m - 2] : 0.0},
                                                      {"c", m >= 3 ? s[m - 3] : 0.0}};
                std::string why;
                const auto r = evaluateExpression(e, vars, &why);
                if (!r) {
                    error = tr("The notation cannot be worked out: %1", why);
                    return false;
                }
                if (!finite(*r, error)) return false;
                s.push_back(*r);
            }
            for (long long i = 0; i < n; ++i) a.out[0].push_back(Value::number(s[size_t(i)]));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A sequence from its first numbers and a rule: b is the number before, a the one before that, c the third back, i the place")));
    }
    {
        NodeKind k = kind("sets.jitter", "Jitter", "List");
        k.inputs = {whole("List", Type::Any), in("Jitter", Type::Number, num(0.5)), in("Seed", Type::Integer, integer(1))};
        k.outputs = {out("List", Type::Any), out("Indices", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            const Data& d = a.in[0];
            const double j = std::clamp(number(a.in[1]), 0.0, 1.0);
            std::mt19937_64 g(seedOf(a.in[2]));
            // Each item's place moved by a random amount up to Jitter of the list's length, then sorted by it.
            std::vector<std::pair<double, size_t>> order;
            for (size_t i = 0; i < d.size(); ++i) order.push_back({double(i) + unit(g) * j * double(d.size()), i});
            std::stable_sort(order.begin(), order.end());
            for (const auto& [key, i] : order) {
                a.out[0].push_back(d[i]);
                a.out[1].push_back(Value::integer((long long)i));
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Shuffles a list a little (Jitter 0) or fully (Jitter 1); the same Seed gives the same order")));
    }
    {
        NodeKind k = kind("sets.randomreduce", "Random Reduce", "List");
        k.inputs = {whole("List", Type::Any), in("Reduction", Type::Integer, integer(1)), in("Seed", Type::Integer, integer(1))};
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            const Data& d = a.in[0];
            const long long r = std::clamp<long long>(integerOf(a.in[1]), 0, (long long)d.size());
            std::mt19937_64 g(seedOf(a.in[2]));
            std::vector<size_t> idx(d.size());
            for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
            // The first Reduction places of a shuffle (Fisher-Yates with our own fixed numbers) go.
            for (size_t i = 0; i + 1 < idx.size(); ++i) std::swap(idx[i], idx[i + size_t(unit(g) * double(idx.size() - i))]);
            std::vector<bool> drop(d.size(), false);
            for (long long i = 0; i < r; ++i) drop[idx[size_t(i)]] = true;
            for (size_t i = 0; i < d.size(); ++i)
                if (!drop[i]) a.out[0].push_back(d[i]);
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A list with Reduction items taken out at random (the order kept); the same Seed takes the same ones")));
    }
    {
        NodeKind k = kind("sets.stack", "Stack Data", "List");
        k.inputs = {whole("Data", Type::Any), whole("Stack", Type::Integer, integer(2))};
        k.outputs = {out("Data", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const Data s = withoutEmpty(a, 1, "Stack");  // an empty one crashed (found by the Linux tests)
            if (s.empty()) return true;
            for (size_t i = 0; i < a.in[0].size(); ++i) {
                const long long n = *s[i % s.size()].asInteger();
                if (n < 0 || n > 100000) {
                    error = tr("Stack must be between 0 and 100000.");
                    return false;
                }
                for (long long j = 0; j < n; ++j) a.out[0].push_back(a.in[0][i]);
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Each item repeated as many times as Stack says (several numbers repeat in turn)")));
    }
    // ---- sets
    ks.push_back(said([] {
        NodeKind k = kind("sets.create", "Create Set", "Sets");
        k.inputs = {whole("List", Type::Any)};
        k.outputs = {out("Set", Type::Any), out("Map", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            std::unordered_map<std::string, long long> at;
            for (const Value& v : a.in[0]) {
                auto [it, fresh] = at.emplace(memberKey(v), (long long)a.out[0].size());
                if (fresh) a.out[0].push_back(v);
                a.out[1].push_back(Value::integer(it->second));
            }
            return true;
        };
        return k;
    }(), QT_TRANSLATE_NOOP("DNURBS", "Each member once, in the order first met; Map gives each item's place in the set")));
    ks.push_back(setOp("sets.union", "Set Union", "Union", [](const Data& x, const Data& y) {
        Data all = x;
        all.insert(all.end(), y.begin(), y.end());
        return distinct(all);
    }, QT_TRANSLATE_NOOP("DNURBS", "The members in A or B (each once)")));
    ks.push_back(setOp("sets.intersection", "Set Intersection", "Intersection", [](const Data& x, const Data& y) {
        const std::vector<std::string> ky = keys(y);
        const std::set<std::string> in(ky.begin(), ky.end());
        Data out;
        for (const Value& v : distinct(x))
            if (in.count(memberKey(v))) out.push_back(v);
        return out;
    }, QT_TRANSLATE_NOOP("DNURBS", "The members in both A and B")));
    ks.push_back(setOp("sets.difference", "Set Difference", "Difference", [](const Data& x, const Data& y) {
        const std::vector<std::string> ky = keys(y);
        const std::set<std::string> in(ky.begin(), ky.end());
        Data out;
        for (const Value& v : distinct(x))
            if (!in.count(memberKey(v))) out.push_back(v);
        return out;
    }, QT_TRANSLATE_NOOP("DNURBS", "The members of A that are not in B")));
    ks.push_back(setOp("sets.symdiff", "Symmetric Difference", "Difference", [](const Data& x, const Data& y) {
        const std::vector<std::string> kx = keys(x), ky = keys(y);
        const std::set<std::string> inx(kx.begin(), kx.end()), iny(ky.begin(), ky.end());
        Data out;
        for (const Value& v : distinct(x))
            if (!iny.count(memberKey(v))) out.push_back(v);
        for (const Value& v : distinct(y))
            if (!inx.count(memberKey(v))) out.push_back(v);
        return out;
    }, QT_TRANSLATE_NOOP("DNURBS", "The members in just one of A and B")));
    {
        NodeKind k = kind("sets.majority", "Set Majority", "Sets");
        k.inputs = {whole("A", Type::Any), whole("B", Type::Any), whole("C", Type::Any)};
        k.outputs = {out("Result", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            std::map<std::string, int> count;
            for (size_t s = 0; s < 3; ++s)
                for (const Value& v : distinct(a.in[s])) ++count[memberKey(v)];
            Data all = a.in[0];
            all.insert(all.end(), a.in[1].begin(), a.in[1].end());
            all.insert(all.end(), a.in[2].begin(), a.in[2].end());
            for (const Value& v : distinct(all))
                if (count[memberKey(v)] >= 2) a.out[0].push_back(v);
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The members in at least two of A, B and C")));
    }
    ks.push_back(setTest("sets.disjoint", "Disjoint", [](const Data& x, const Data& y) {
        const std::vector<std::string> kx = keys(x);
        const std::set<std::string> in(kx.begin(), kx.end());
        for (const Value& v : y)
            if (in.count(memberKey(v))) return false;
        return true;
    }, QT_TRANSLATE_NOOP("DNURBS", "Whether A and B have no member in common")));
    ks.push_back(setTest("sets.subset", "Subset", [](const Data& x, const Data& y) {
        const std::vector<std::string> kx = keys(x);
        const std::set<std::string> in(kx.begin(), kx.end());
        for (const Value& v : y)
            if (!in.count(memberKey(v))) return false;
        return true;
    }, QT_TRANSLATE_NOOP("DNURBS", "Whether every member of B is in A")));
    {
        NodeKind k = kind("sets.cartesian", "Cartesian Product", "Sets");
        k.wholeTree = true;
        k.inputs = {in("A", Type::Any), in("B", Type::Any)};
        k.outputs = {out("A", Type::Any), out("B", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            // A branch per item of A ({path;i}): that item next to every item of B (B's branch of the same place, or its last).
            const Tree &x = (*a.inTrees)[0], &y = (*a.inTrees)[1];
            Tree ox, oy;
            for (size_t bi = 0; bi < x.branches.size(); ++bi) {
                const Branch& bx = x.branches[bi];
                const Data* by = y.branches.empty() ? nullptr : &y.branches[std::min(bi, y.branches.size() - 1)].items;
                for (size_t i = 0; i < bx.items.size(); ++i) {
                    Path p = bx.path;
                    p.push_back(int(i));
                    Branch ax{p, {}}, ay{p, {}};
                    if (by)
                        for (const Value& v : *by) ax.items.push_back(bx.items[i]), ay.items.push_back(v);
                    ox.branches.push_back(std::move(ax));
                    oy.branches.push_back(std::move(ay));
                }
            }
            (*a.outTrees)[0] = std::move(ox);
            (*a.outTrees)[1] = std::move(oy);
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Every A with every B: a branch per item of A, that item paired with each item of B")));
    }
    {
        NodeKind k = kind("sets.delconsec", "Delete Consecutive", "Sets");
        k.inputs = {whole("List", Type::Any), in("Wrap", Type::Boolean, boolean(false))};
        k.outputs = {out("List", Type::Any), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            const Data& d = a.in[0];
            Data out;
            for (const Value& v : d)
                if (out.empty() || memberKey(out.back()) != memberKey(v)) out.push_back(v);
            // Wrap: the last run counts as one with the first.
            if (yes(a.in[1]))
                while (out.size() > 1 && memberKey(out.back()) == memberKey(out.front())) out.pop_back();
            a.out[1].push_back(Value::integer((long long)(d.size() - out.size())));
            a.out[0] = std::move(out);
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A list with runs of the same member cut to one, and how many went")));
    }
    {
        NodeKind k = kind("sets.similar", "Find Similar Member", "Sets");
        k.inputs = {in("Item", Type::Any, num(0)), whole("Set", Type::Any)};
        k.outputs = {out("Hit", Type::Any), out("Index", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            const Value& x = a.in[0][0];
            long long best = -1;
            double bd = INFINITY;
            for (size_t i = 0; i < a.in[1].size(); ++i)
                if (const double d = distance(x, a.in[1][i]); d < bd) bd = d, best = (long long)i;
            if (best < 0) {
                a.warnings.push_back(tr("No member is like the item."));
                return true;
            }
            a.out[0].push_back(a.in[1][size_t(best)]);
            a.out[1].push_back(Value::integer(best));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The member most like an item: the nearest number or point, the text with fewest edits")));
    }
    {
        NodeKind k = kind("sets.keyvalue", "Key Value Search", "Sets");
        k.inputs = {whole("Keys", Type::Any), whole("Values", Type::Any), in("Search", Type::Any, text("a"))};
        k.outputs = {out("Result", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            const std::string want = memberKey(a.in[2][0]);
            for (size_t i = 0; i < a.in[0].size(); ++i)
                if (memberKey(a.in[0][i]) == want) {
                    if (i < a.in[1].size()) a.out[0].push_back(a.in[1][i]);
                    return true;
                }
            a.warnings.push_back(tr("There is no key %1.", toText(a.in[2][0])));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The value at the place of the first key that matches Search")));
    }
    {
        NodeKind k = kind("sets.memberindex", "Member Index", "Sets");
        k.inputs = {whole("Set", Type::Any), in("Member", Type::Any, num(0))};
        k.outputs = {out("Indices", Type::Integer), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            const std::string want = memberKey(a.in[1][0]);
            long long n = 0;
            for (size_t i = 0; i < a.in[0].size(); ++i)
                if (memberKey(a.in[0][i]) == want) a.out[0].push_back(Value::integer((long long)i)), ++n;
            a.out[1].push_back(Value::integer(n));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Every place a member is found in a list, and how many")));
    }
    {
        NodeKind k = kind("sets.replacemembers", "Replace Members", "Sets");
        k.inputs = {whole("Set", Type::Any), whole("Find", Type::Any), whole("Replace", Type::Any)};
        k.outputs = {out("Result", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            std::unordered_map<std::string, size_t> at;
            for (size_t i = 0; i < a.in[1].size(); ++i) at.emplace(memberKey(a.in[1][i]), i);
            const Data& r = a.in[2];
            for (const Value& v : a.in[0]) {
                const auto it = at.find(memberKey(v));
                // The replacement at the same place as the found member (the last one when Replace is shorter).
                a.out[0].push_back(it == at.end() || r.empty() ? v : r[std::min(it->second, r.size() - 1)]);
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Each member found in Find swapped for the item at the same place in Replace")));
    }
    // ---- text
    {
        NodeKind k = kind("sets.text.chars", "Characters", "Text");
        k.inputs = {in("Text", Type::Text, text("abc"))};
        k.outputs = {out("Characters", Type::Text), out("Codes", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            for (const std::string& c : characters(words(a.in[0]))) {
                a.out[0].push_back(Value::text(c));
                a.out[1].push_back(Value::integer(codeOf(c)));
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A text's characters one by one, with their Unicode numbers")));
    }
    {
        NodeKind k = kind("sets.text.match", "Match Text", "Text");
        k.inputs = {in("Text", Type::Text, text("Wall 12")), in("Pattern", Type::Text, text("Wall *")), in("Regular Expression", Type::Boolean, boolean(false)),
                    in("Match Case", Type::Boolean, boolean(true))};
        k.outputs = {out("Match", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            const bool exact = yes(a.in[3]);
            std::string t = words(a.in[0]), p = words(a.in[1]);
            if (yes(a.in[2])) {
                try {
                    const std::regex re(p, exact ? std::regex::ECMAScript : std::regex::ECMAScript | std::regex::icase);
                    a.out[0].push_back(Value::boolean(std::regex_search(t, re)));
                } catch (const std::regex_error&) {
                    error = tr("The regular expression cannot be read.");
                    return false;
                }
                return true;
            }
            if (!exact) t = lower(t), p = lower(p);
            a.out[0].push_back(Value::boolean(wildcard(characters(t), 0, characters(p), 0)));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Whether a text fits a pattern: * any characters, ? one, # a digit; or a regular expression found in it")));
    }
    {
        NodeKind k = kind("sets.text.sort", "Sort Text", "Text");
        k.inputs = {whole("Keys", Type::Text), maybe(whole("Values", Type::Any))};
        k.outputs = {out("Keys", Type::Text), out("Values", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            std::vector<size_t> idx(a.in[0].size());
            for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
            std::stable_sort(idx.begin(), idx.end(), [&a](size_t x, size_t y) { return naturalBefore(toText(a.in[0][x]), toText(a.in[0][y])); });
            for (size_t i : idx) {
                a.out[0].push_back(a.in[0][i]);
                if (i < a.in[1].size()) a.out[1].push_back(a.in[1][i]);
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Sorts text as people read it (a2 before a10, capitals not counted), and Values in the same order")));
    }
    {
        NodeKind k = kind("sets.text.distance", "Text Distance", "Text");
        k.inputs = {in("A", Type::Text, text("kitten")), in("B", Type::Text, text("sitting")), in("Match Case", Type::Boolean, boolean(true))};
        k.outputs = {out("Distance", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            std::string x = words(a.in[0]), y = words(a.in[1]);
            if (!yes(a.in[2])) x = lower(x), y = lower(y);
            a.out[0].push_back(Value::integer((long long)levenshtein(characters(x), characters(y))));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "How many characters must be put in, taken out or changed to turn A into B")));
    }
    {
        NodeKind k = kind("sets.text.fragment", "Text Fragment", "Text");
        k.inputs = {in("Text", Type::Text, text("abcdef")), in("Start", Type::Integer, integer(0)), maybe(in("Count", Type::Integer))};
        k.outputs = {out("Fragment", Type::Text)};
        k.run = [](RunArgs& a, std::string&) {
            const std::vector<std::string> c = characters(words(a.in[0]));
            long long s = integerOf(a.in[1]);
            if (s < 0) s += (long long)c.size();  // from the end
            s = std::clamp<long long>(s, 0, (long long)c.size());
            const long long n = a.in[2].empty() ? (long long)c.size() - s : std::clamp<long long>(integerOf(a.in[2]), 0, (long long)c.size() - s);
            std::string f;
            for (long long i = s; i < s + n; ++i) f += c[size_t(i)];
            a.out[0].push_back(Value::text(f));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Count characters of a text from Start (from the end when negative; no Count: to the end)")));
    }
    {
        NodeKind k = kind("sets.text.trim", "Trim Text", "Text");
        k.inputs = {in("Text", Type::Text, text("  abc  ")), in("Start", Type::Boolean, boolean(true)), in("End", Type::Boolean, boolean(true))};
        k.outputs = {out("Result", Type::Text)};
        k.run = [](RunArgs& a, std::string&) {
            std::string t = words(a.in[0]);
            auto space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
            if (yes(a.in[2]))
                while (!t.empty() && space(t.back())) t.pop_back();
            if (yes(a.in[1])) t.erase(0, std::min(t.size(), size_t(std::find_if_not(t.begin(), t.end(), space) - t.begin())));
            a.out[0].push_back(Value::text(t));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A text without the spaces, tabs and line breaks at its start and end")));
    }
    {
        NodeKind k = kind("sets.text.splitany", "Split at Characters", "Text");
        k.inputs = {in("Text", Type::Text, text("a,b;c")), in("Separators", Type::Text, text(",;")), in("Keep Empty", Type::Boolean, boolean(false))};
        k.outputs = {out("Parts", Type::Text)};
        k.run = [](RunArgs& a, std::string&) {
            const std::vector<std::string> seps = characters(words(a.in[1]));
            const bool keep = yes(a.in[2]);
            std::string part;
            auto flush = [&] {
                if (keep || !part.empty()) a.out[0].push_back(Value::text(part));
                part.clear();
            };
            for (const std::string& c : characters(words(a.in[0])))
                if (std::find(seps.begin(), seps.end(), c) != seps.end()) flush();
                else part += c;
            flush();
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Text cut wherever any one of the separator characters is")));
    }
    {
        NodeKind k = kind("sets.text.curves", "Text Curves", "Text");
        k.mainThread = true;  // the window's fonts (Qt) make the outlines
        k.inputs = {in("Text", Type::Text, text("Sophicfire")), in("Font", Type::Text, text("")), in("Height", Type::Number, num(10)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            TextCurveMaker make;
            {
                std::lock_guard<std::mutex> lock(textCurveMutex());
                make = textCurveMaker();
            }
            if (!make) {
                error = tr("Text Curves needs the Sophicfire window (its fonts).");
                return false;
            }
            const double h = number(a.in[2]);
            if (h <= 0) {
                error = tr("Height must be above 0.");
                return false;
            }
            ON_Xform x;
            x.Rotation(ON_Plane::World_xy, planeOf(a.in[3]));  // the world XY plane onto Plane
            for (const auto& c : make(words(a.in[0]), words(a.in[1]), h)) {
                if (!c) continue;
                std::unique_ptr<ON_Curve> copy(c->DuplicateCurve());
                if (!copy || !copy->Transform(x)) continue;
                a.out[0].push_back(geometry(std::move(copy)));
            }
            if (a.out[0].empty()) a.warnings.push_back(tr("The text gave no outlines."));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The outlines of some text in a font, Height high, on a plane (font empty: the default font)")));
    }
    return ks;
}

[[maybe_unused]] const bool kSetsAdded = addKindSource(makeSetsKinds);

}  // namespace

TextCurveMaker currentTextCurveMaker()
{
    std::lock_guard<std::mutex> lock(textCurveMutex());
    return textCurveMaker();
}

void setTextCurveMaker(TextCurveMaker maker)
{
    std::lock_guard<std::mutex> lock(textCurveMutex());
    textCurveMaker() = maker ? std::move(maker) : TextCurveMaker(strokeFontCurves);  // card 77H: none set: our own letters
}

}  // namespace dn::nodes
