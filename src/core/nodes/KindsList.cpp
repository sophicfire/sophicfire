// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// List nodes (docs/commands/nodes.md, 节点 › 列表): sorting, shifting, picking parts out, weaving, repeating, cross
// references and cleaning. Lists are flat (no data trees); a list input takes the whole list in one run.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <numeric>
#include <random>
#include <set>

#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

namespace dn::nodes::kindlib {

namespace {

// The number a value reads as, if it reads as one (numbers, integers, switches).
std::optional<double> scalarOf(const Value& v)
{
    if (const double* d = v.asNumber()) return *d;
    if (const long long* i = v.asInteger()) return double(*i);
    if (const bool* b = v.asBoolean()) return *b ? 1.0 : 0.0;
    return std::nullopt;
}

// Sorting order: numbers by value, before everything else; the rest by its text.
bool before(const Value& a, const Value& b)
{
    const auto x = scalarOf(a), y = scalarOf(b);
    if (x && y) return *x < *y;
    if (x || y) return bool(x);
    return toText(a) < toText(b);
}

// Whether a value is nothing worth keeping: empty, a broken geometry, or (with `blankText`) blank text.
bool isEmpty(const Value& v, bool blankText)
{
    if (v.empty()) return true;
    if (const auto* g = v.asGeometry()) return !*g || !(*g)->IsValid();
    if (const std::string* s = v.asText(); s && blankText)
        return std::all_of(s->begin(), s->end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)); });
    return false;
}

std::vector<bool> pattern(const Data& d)
{
    std::vector<bool> p;
    for (const Value& v : d)
        if (const bool* b = v.asBoolean()) p.push_back(*b);
    return p;
}

NodeKind listIn(const char* key, const char* name)
{
    NodeKind k = kind(key, name, "List");
    k.inputs = {whole("List", Type::Any)};
    return k;
}

}  // namespace

std::vector<NodeKind> listKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("list.sort", "Sort List", "List");
        k.inputs = {whole("Keys", Type::Any), maybe(whole("Values", Type::Any))};
        k.outputs = {out("Keys", Type::Any), out("Values", Type::Any), out("Indices", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const Data& keys = a.in[0];
            const Data& vals = a.in[1];
            if (!vals.empty() && vals.size() != keys.size()) {
                error = tr("Keys and Values must be as long as each other (%1 and %2).", (long long)keys.size(), (long long)vals.size());
                return false;
            }
            std::vector<size_t> idx(keys.size());
            std::iota(idx.begin(), idx.end(), size_t(0));
            std::stable_sort(idx.begin(), idx.end(), [&](size_t i, size_t j) { return before(keys[i], keys[j]); });
            for (size_t i : idx) {
                a.out[0].push_back(keys[i]);
                if (!vals.empty()) a.out[1].push_back(vals[i]);
                a.out[2].push_back(Value::integer((long long)i));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.reverse", "Reverse List");
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].assign(a.in[0].rbegin(), a.in[0].rend());
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.shift", "Shift List");
        k.inputs.push_back(in("Shift", Type::Integer, integer(1)));
        k.inputs.push_back(in("Wrap", Type::Boolean, boolean(true)));
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            const Data& l = a.in[0];
            const long long n = (long long)l.size(), s = integerOf(a.in[1]);
            const bool wrap = yes(a.in[2]);
            // Item i of the result is item i + Shift of the list: Shift 1 drops the first (or moves it to the end).
            for (long long i = 0; i < n; ++i) {
                const long long j = i + s;
                if (wrap) a.out[0].push_back(l[size_t(wrapIndex(j, n))]);
                else if (j >= 0 && j < n) a.out[0].push_back(l[size_t(j)]);
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.sub", "Sub List");
        k.inputs.push_back(in("Start", Type::Integer, integer(0)));
        k.inputs.push_back(in("End", Type::Integer, integer(1)));
        k.outputs = {out("List", Type::Any), out("Indices", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            const long long n = (long long)a.in[0].size();
            long long s = integerOf(a.in[1]), e = integerOf(a.in[2]);
            if (s > e) std::swap(s, e);
            s = std::max(0LL, s);
            e = std::min(n - 1, e);
            for (long long i = s; i <= e; ++i) {
                a.out[0].push_back(a.in[0][size_t(i)]);
                a.out[1].push_back(Value::integer(i));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.first", "First and Last");
        k.outputs = {out("First", Type::Any), out("Last", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            if (a.in[0].empty()) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            a.out[0].push_back(a.in[0].front());
            a.out[1].push_back(a.in[0].back());
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.cull.pattern", "Cull Pattern");
        k.inputs.push_back(whole("Pattern", Type::Boolean, {Value::boolean(true), Value::boolean(false)}));
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<bool> p = pattern(a.in[1]);
            if (p.empty()) {
                error = tr("The pattern is empty.");
                return false;
            }
            // The pattern repeats along the list; Yes keeps the item.
            for (size_t i = 0; i < a.in[0].size(); ++i)
                if (p[i % p.size()]) a.out[0].push_back(a.in[0][i]);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.cull.index", "Cull Index");
        k.inputs.push_back(whole("Indices", Type::Integer, integer(0)));
        k.inputs.push_back(in("Wrap", Type::Boolean, boolean(false)));
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            const long long n = (long long)a.in[0].size();
            std::set<long long> drop;
            for (const Value& v : withoutEmpty(a, 1, "Indices")) {
                long long i = *v.asInteger();
                if (yes(a.in[2])) i = wrapIndex(i, n);
                drop.insert(i);
            }
            for (long long i = 0; i < n; ++i)
                if (!drop.count(i)) a.out[0].push_back(a.in[0][size_t(i)]);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.dispatch", "Dispatch");
        k.inputs.push_back(whole("Pattern", Type::Boolean, {Value::boolean(true), Value::boolean(false)}));
        k.outputs = {out("A", Type::Any), out("B", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<bool> p = pattern(a.in[1]);
            if (p.empty()) {
                error = tr("The pattern is empty.");
                return false;
            }
            for (size_t i = 0; i < a.in[0].size(); ++i) a.out[p[i % p.size()] ? 0 : 1].push_back(a.in[0][i]);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("list.pick", "Pick by Pattern", "List");
        k.inputs = {whole("Pattern", Type::Boolean), whole("If Yes", Type::Any), whole("If No", Type::Any)};
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            // Item i comes from If Yes or If No by the pattern's item i; the shorter lists repeat their last item.
            const std::vector<bool> p = pattern(a.in[0]);
            for (size_t i = 0; i < p.size(); ++i) {
                const Data& src = p[i] ? a.in[1] : a.in[2];
                if (!src.empty()) a.out[0].push_back(src[std::min(i, src.size() - 1)]);
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("list.weave", "Weave", "List");
        k.inputs = {whole("Pattern", Type::Integer, {Value::integer(0), Value::integer(1)})};
        for (const char* n : {"A", "B", "C", "D"}) k.inputs.push_back(maybe(whole(n, Type::Any)));
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<long long> p;
            for (const Value& v : withoutEmpty(a, 0, "Pattern")) p.push_back(*v.asInteger());
            if (p.empty()) {
                error = tr("The pattern is empty.");
                return false;
            }
            for (long long i : p)
                if (i < 0 || i > 3) {
                    error = tr("A weave pattern holds 0 to 3 (A to D).");
                    return false;
                }
            // Takes the next item of each input in the pattern's order, round and round, until a needed input runs out.
            std::vector<size_t> at(4, 0);
            for (size_t step = 0;; ++step) {
                const size_t src = size_t(p[step % p.size()]) + 1;
                if (at[src - 1] >= a.in[src].size()) break;
                a.out[0].push_back(a.in[src][at[src - 1]++]);
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.repeat", "Repeat List");
        k.inputs.push_back(in("Length", Type::Integer, integer(10)));
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[1]);
            if (n < 0 || n > 1000000) {
                error = tr("Length must be between 0 and 1000000.");
                return false;
            }
            if (a.in[0].empty()) return true;
            for (long long i = 0; i < n; ++i) a.out[0].push_back(a.in[0][size_t(i) % a.in[0].size()]);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.duplicate", "Duplicate List");
        k.inputs.push_back(in("Times", Type::Integer, integer(2)));
        k.inputs.push_back(in("Keep Order", Type::Boolean, boolean(true)));
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long t = integerOf(a.in[1]);
            if (t < 0 || t > 1000000 || countProduct({t, (long long)a.in[0].size()}, 1000000, 0) < 0) {  // card 40G: inf Times looped on an empty list
                error = tr("Times must be 0 or more, and the result at most 1000000 items.");
                return false;
            }
            // Keep Order: A B C A B C; otherwise A A B B C C.
            if (yes(a.in[2])) {
                for (long long i = 0; i < t; ++i) a.out[0].insert(a.out[0].end(), a.in[0].begin(), a.in[0].end());
            } else {
                for (const Value& v : a.in[0])
                    for (long long i = 0; i < t; ++i) a.out[0].push_back(v);
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("list.cross", "Cross Reference", "List");
        k.inputs = {whole("A", Type::Any), whole("B", Type::Any), in("Mode", Type::Text, text("Holistic"))};
        k.outputs = {out("A", Type::Any), out("B", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const Data &x = a.in[0], &y = a.in[1];
            std::string m = words(a.in[2]);
            for (char& c : m) c = char(std::tolower(static_cast<unsigned char>(c)));
            // Any start of the word will do ("h", "Long", "shortest").
            auto is = [&m](const std::string& word) { return !m.empty() && word.rfind(m, 0) == 0; };
            if (!is("holistic") && !is("longest") && !is("shortest")) {
                error = tr("Mode is Holistic, Longest or Shortest.");
                return false;
            }
            if (x.empty() || y.empty()) return true;
            if (is("holistic")) {
                // Every A with every B: A0 B0, A0 B1, ... A1 B0 ...
                for (const Value& u : x)
                    for (const Value& v : y) {
                        a.out[0].push_back(u);
                        a.out[1].push_back(v);
                    }
            } else {
                const size_t n = m[0] == 'l' ? std::max(x.size(), y.size()) : std::min(x.size(), y.size());
                for (size_t i = 0; i < n; ++i) {
                    a.out[0].push_back(x[std::min(i, x.size() - 1)]);
                    a.out[1].push_back(y[std::min(i, y.size() - 1)]);
                }
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.insert", "Insert Items");
        k.inputs.push_back(whole("Items", Type::Any));
        k.inputs.push_back(in("Index", Type::Integer, integer(0)));
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            Data l = a.in[0];
            const long long i = std::clamp(integerOf(a.in[2]), 0LL, (long long)l.size());
            l.insert(l.begin() + i, a.in[1].begin(), a.in[1].end());
            a.out[0] = std::move(l);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.replace", "Replace Items");
        k.inputs.push_back(whole("Items", Type::Any));
        k.inputs.push_back(whole("Indices", Type::Integer, integer(0)));
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            Data l = a.in[0];
            const Data& items = a.in[1];
            if (items.empty()) {
                error = tr("Items is empty: nothing to put in.");
                return false;
            }
            int outside = 0;
            const Data at = withoutEmpty(a, 2, "Indices");
            for (size_t j = 0; j < at.size(); ++j) {
                const long long i = *at[j].asInteger();
                if (i < 0 || i >= (long long)l.size()) {
                    ++outside;
                    continue;
                }
                l[size_t(i)] = items[std::min(j, items.size() - 1)];
            }
            if (outside) a.warnings.push_back(tr("%1 indices are outside the list and were skipped.", outside));
            a.out[0] = std::move(l);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // No data trees: the parts are numbered, and Part chooses which comes out (give it a Series for several).
        NodeKind k = listIn("list.partition", "Partition List");
        k.inputs.push_back(in("Size", Type::Integer, integer(2)));
        k.inputs.push_back(in("Part", Type::Integer, integer(0)));
        k.outputs = {out("List", Type::Any), out("Parts", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long s = integerOf(a.in[1]), n = (long long)a.in[0].size();
            if (s < 1) {
                error = tr("Size must be 1 or more.");
                return false;
            }
            const long long parts = (n + s - 1) / s, p = integerOf(a.in[2]);
            a.out[1].push_back(Value::integer(parts));
            if (p < 0 || p >= parts) {
                error = tr("There is no part %1: the list makes %2 parts.", p, parts);
                return false;
            }
            for (long long i = p * s; i < std::min(n, (p + 1) * s); ++i) a.out[0].push_back(a.in[0][size_t(i)]);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.split", "Split List");
        k.inputs.push_back(in("Index", Type::Integer, integer(1)));
        k.outputs = {out("A", Type::Any), out("B", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            const Data& l = a.in[0];
            const long long n = (long long)l.size();
            long long i = integerOf(a.in[1]);
            if (i < 0) i += n;  // from the end
            i = std::clamp(i, 0LL, n);
            a.out[0].assign(l.begin(), l.begin() + i);
            a.out[1].assign(l.begin() + i, l.end());
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.find", "Find Item");
        k.inputs.push_back(in("Item", Type::Any));
        k.outputs = {out("Index", Type::Integer), out("Found", Type::Boolean)};
        k.run = [](RunArgs& a, std::string&) {
            const std::string want = words(a.in[1]);
            long long at = -1;
            for (size_t i = 0; i < a.in[0].size() && at < 0; ++i)
                if (toText(a.in[0][i]) == want) at = (long long)i;
            a.out[0].push_back(Value::integer(at));
            a.out[1].push_back(Value::boolean(at >= 0));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.unique", "Unique Items");
        k.outputs = {out("List", Type::Any), out("Indices", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            // Two items are the same when they are written the same way (numbers to 12 digits).
            std::set<std::string> seen;
            for (size_t i = 0; i < a.in[0].size(); ++i)
                if (seen.insert(std::to_string(a.in[0][i].v.index()) + toText(a.in[0][i])).second) {
                    a.out[0].push_back(a.in[0][i]);
                    a.out[1].push_back(Value::integer((long long)i));
                }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.shuffle", "Shuffle List");
        k.inputs.push_back(in("Seed", Type::Integer, integer(1)));
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            Data l = a.in[0];
            // Fisher-Yates with a fixed generator, so a seed gives the same order everywhere.
            std::mt19937_64 gen(std::uint64_t(integerOf(a.in[1])));
            for (size_t i = l.size(); i > 1; --i) std::swap(l[i - 1], l[size_t(gen() % i)]);
            a.out[0] = std::move(l);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.clean", "Remove Empty");
        k.inputs.push_back(in("Blank Text", Type::Boolean, boolean(true)));
        k.outputs = {out("List", Type::Any), out("Removed", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            long long removed = 0;
            for (const Value& v : a.in[0])
                if (isEmpty(v, yes(a.in[1]))) ++removed;
                else a.out[0].push_back(v);
            a.out[1].push_back(Value::integer(removed));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = listIn("list.fill", "Fill Gaps");
        k.inputs.push_back(maybe(in("Fill", Type::Any)));
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            // An empty item takes Fill; without Fill, the item before it (the first non-empty one for leading gaps).
            const Data& l = a.in[0];
            Value last;
            for (const Value& v : l)
                if (!isEmpty(v, true)) {
                    last = v;
                    break;
                }
            for (const Value& v : l) {
                if (!isEmpty(v, true)) last = v;
                a.out[0].push_back(!isEmpty(v, true) ? v : (a.in[1].empty() ? last : a.in[1][0]));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

}  // namespace dn::nodes::kindlib
