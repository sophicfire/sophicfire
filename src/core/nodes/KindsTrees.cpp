// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card L, trees (docs/commands/maths_sets_nodes.md): more tree nodes, beside the ones of batch 22 card C
// (TreeNodes.cpp). Each works on whole trees (NodeKind::wholeTree). Path masks: {0;*}, {?;1}, {*;(0,2)}, {(1 to 3)}.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/KindsMathsSets.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {

namespace {
using namespace kindlib;

NodeKind treeKind(const char* key, const char* name, const char* description)
{
    NodeKind k = kind(key, name, "Tree");
    k.wholeTree = true;
    addKindDescription(key, description);
    return k;
}
Port treeIn(const char* name, Type t = Type::Any, Data d = {})
{
    Port p = in(name, t, std::move(d));
    p.optional = true;
    return p;
}

std::string trim(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    return s;
}

// One part of a mask.
struct MaskPart {
    enum { Number, One, Any, Set } what = Number;
    std::vector<std::pair<long long, long long>> ranges;  // Number: one range a..a; Set: several
};

bool readInteger(const std::string& t, long long& v)
{
    const std::string s = trim(t);
    if (s.empty()) return false;
    char* end = nullptr;
    v = std::strtoll(s.c_str(), &end, 10);
    return end && *end == 0;
}

std::optional<std::vector<MaskPart>> readMask(const std::string& text)
{
    std::string t = trim(text);
    if (t.size() >= 2 && t.front() == '{' && t.back() == '}') t = t.substr(1, t.size() - 2);
    std::vector<MaskPart> out;
    if (trim(t).empty()) return out;
    size_t s = 0;
    while (true) {
        // Split at ';' outside brackets.
        size_t c = s;
        int depth = 0;
        while (c < t.size() && !(t[c] == ';' && depth == 0)) depth += t[c] == '(' ? 1 : t[c] == ')' ? -1 : 0, ++c;
        const std::string part = trim(t.substr(s, c - s));
        MaskPart m;
        long long v = 0;
        if (part == "*") m.what = MaskPart::Any;
        else if (part == "?") m.what = MaskPart::One;
        else if (readInteger(part, v)) m.ranges.push_back({v, v});
        else if (part.size() >= 2 && part.front() == '(' && part.back() == ')') {
            m.what = MaskPart::Set;
            const std::string inner = part.substr(1, part.size() - 2);
            size_t a = 0;
            while (true) {
                const size_t b = inner.find(',', a);
                const std::string item = trim(inner.substr(a, b == std::string::npos ? std::string::npos : b - a));
                const size_t to = item.find(" to ");
                long long x = 0, y = 0;
                if (to != std::string::npos ? !(readInteger(item.substr(0, to), x) && readInteger(item.substr(to + 4), y))
                                            : !readInteger(item, x))
                    return std::nullopt;
                if (to == std::string::npos) y = x;
                m.ranges.push_back({std::min(x, y), std::max(x, y)});
                if (b == std::string::npos) break;
                a = b + 1;
            }
        } else return std::nullopt;
        out.push_back(std::move(m));
        if (c >= t.size()) break;
        s = c + 1;
    }
    return out;
}

bool matchFrom(const Path& p, size_t i, const std::vector<MaskPart>& m, size_t j)
{
    if (j == m.size()) return i == p.size();
    if (m[j].what == MaskPart::Any) {
        for (size_t k = i; k <= p.size(); ++k)
            if (matchFrom(p, k, m, j + 1)) return true;
        return false;
    }
    if (i >= p.size()) return false;
    if (m[j].what != MaskPart::One) {
        bool ok = false;
        for (const auto& [lo, hi] : m[j].ranges) ok = ok || (p[i] >= lo && p[i] <= hi);
        if (!ok) return false;
    }
    return matchFrom(p, i + 1, m, j + 1);
}

bool masksOf(const Data& d, std::vector<std::vector<MaskPart>>& out, std::string& error)
{
    for (const Value& v : d) {
        const std::string t = toText(v);
        const auto m = readMask(t);
        if (!m) {
            error = tr("\"%1\" is not a path mask; write it like {0;*} or {?;(0,2)}.", t);
            return false;
        }
        out.push_back(*m);
    }
    return true;
}
bool anyMatch(const Path& p, const std::vector<std::vector<MaskPart>>& masks)
{
    for (const auto& m : masks)
        if (matchFrom(p, 0, m, 0)) return true;
    return false;
}

bool pathsOf(const Data& d, std::vector<Path>& out, std::string& error)
{
    for (const Value& v : d) {
        const std::string t = toText(v);
        const auto p = readPath(t);
        if (!p) {
            error = tr("\"%1\" is not a path; write it like {0;1}.", t);
            return false;
        }
        out.push_back(*p);
    }
    return true;
}

// Relative Item's offset: "{0;1}[1]" (the path part added to the paths' last parts, the item part to the index); either
// part may be left out ("[1]", "{1}"), and (1) may stand for [1].
bool readOffset(const std::string& text, Path& path, long long& item, std::string& error)
{
    std::string t = trim(text);
    path.clear(), item = 0;
    const size_t open = t.find('{'), close = t.find('}');
    if (open != std::string::npos) {
        const auto p = close == std::string::npos ? std::nullopt : readPath(t.substr(open, close - open + 1));
        if (!p) {
            error = tr("\"%1\" is not an offset; write it like {1}[1] (branches, then items).", text);
            return false;
        }
        path = *p;
        t = t.substr(0, open) + t.substr(close + 1);
    }
    t = trim(t);
    if (!t.empty()) {
        if (t.size() >= 2 && ((t.front() == '[' && t.back() == ']') || (t.front() == '(' && t.back() == ')'))) t = t.substr(1, t.size() - 2);
        if (!readInteger(t, item)) {
            error = tr("\"%1\" is not an offset; write it like {1}[1] (branches, then items).", text);
            return false;
        }
    }
    return true;
}

// The partner of item j of branch `bi` of `from`, in `to`: the branch whose path is the offset away (or, wrapping, the
// branch that many places on), the item `item` places on. False when there is none.
bool partner(const Tree& from, size_t bi, long long j, const Tree& to, const Path& off, long long item, bool wrapPaths,
             bool wrapItems, const Data*& branch, size_t& at)
{
    const Path& p = from.branches[bi].path;
    Path q = p;
    for (size_t k = 0; k < off.size() && k < q.size(); ++k) q[q.size() - 1 - k] += off[off.size() - 1 - k];
    branch = to.find(q);
    if (!branch && wrapPaths && !to.branches.empty()) {
        const long long n = (long long)to.branches.size(), step = off.empty() ? 0 : off.back();
        branch = &to.branches[size_t(((long long)bi + step) % n + n) % size_t(n)].items;
    }
    if (!branch || branch->empty()) return false;
    long long k = j + item;
    const long long n = (long long)branch->size();
    if (k < 0 || k >= n) {
        if (!wrapItems) return false;
        k = (k % n + n) % n;
    }
    at = size_t(k);
    return true;
}

bool isBroken(const Value& v)
{
    if (v.empty()) return true;
    if (const auto* g = v.asGeometry()) return !*g || !(*g)->IsValid();
    if (const double* d = v.asNumber()) return !std::isfinite(*d);
    return false;
}

std::vector<NodeKind> makeTreesKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = treeKind("trees.clean", "Clean Tree", QT_TRANSLATE_NOOP("DNURBS", "A tree without its empty items, and without invalid items and empty branches when asked"));
        k.inputs = {treeIn("Tree"), in("Remove Invalid", Type::Boolean, boolean(true)), in("Remove Empty", Type::Boolean, boolean(true))};
        k.outputs = {out("Tree", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            const bool invalid = yes(a.in[1]), emptyBranches = yes(a.in[2]);
            Tree t;
            for (const Branch& b : (*a.inTrees)[0].branches) {
                Branch c{b.path, {}};
                for (const Value& v : b.items)
                    if (!v.empty() && !(invalid && isBroken(v))) c.items.push_back(v);
                if (!c.items.empty() || !emptyBranches) t.branches.push_back(std::move(c));
            }
            (*a.outTrees)[0] = std::move(t);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("trees.path.construct", "Construct Path", "Tree");
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A path written from a list of whole numbers: 0, 2 gives {0;2}"));
        k.inputs = {whole("Indices", Type::Integer, integer(0))};
        k.outputs = {out("Path", Type::Text)};
        k.run = [](RunArgs& a, std::string&) {
            Path p;
            for (const Value& v : withoutEmpty(a, 0, "Indices")) p.push_back(int(*v.asInteger()));
            a.out[0].push_back(Value::text(pathText(p)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("trees.path.deconstruct", "Deconstruct Path", "Tree");
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The whole numbers of a path: {0;2} gives 0, 2"));
        k.inputs = {in("Path", Type::Text, text("{0;2}"))};
        k.outputs = {out("Indices", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<Path> p;
            if (!pathsOf(a.in[0], p, error)) return false;
            for (int i : p[0]) a.out[0].push_back(Value::integer(i));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("trees.path.compare", "Path Compare", "Tree");
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Whether a path fits a mask: ? any one part, * any parts, (0,2) one of these, (1 to 3) a range"));
        k.inputs = {in("Path", Type::Text, text("{0;2}")), in("Mask", Type::Text, text("{0;*}"))};
        k.outputs = {out("Match", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<Path> p;
            if (!pathsOf(a.in[0], p, error)) return false;
            std::string why;
            const auto m = pathMatches(p[0], words(a.in[1]), &why);
            if (!m) {
                error = why;
                return false;
            }
            a.out[0].push_back(Value::boolean(*m));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("trees.match", "Match Tree", QT_TRANSLATE_NOOP("DNURBS", "A tree given the guide's paths: branch by branch when they have as many, else its items poured into the guide's branch sizes"));
        k.inputs = {treeIn("Tree"), treeIn("Guide")};
        k.outputs = {out("Tree", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            const Tree &t = (*a.inTrees)[0], &g = (*a.inTrees)[1];
            Tree out;
            if (t.branches.size() == g.branches.size()) {
                for (size_t i = 0; i < t.branches.size(); ++i) out.branches.push_back({g.branches[i].path, t.branches[i].items});
            } else {
                const Data all = t.flatten();
                size_t at = 0;
                for (const Branch& b : g.branches) {
                    const size_t n = std::min(b.items.size(), all.size() - at);
                    out.branches.push_back({b.path, Data(all.begin() + long(at), all.begin() + long(at + n))});
                    at += n;
                }
                if (at < all.size()) a.warnings.push_back(tr("%1 items left over: the guide has fewer places.", all.size() - at));
            }
            (*a.outTrees)[0] = std::move(out);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("trees.unflatten", "Unflatten Tree", QT_TRANSLATE_NOOP("DNURBS", "The items of a tree, in order, put back into the guide's branches (as many each as the guide has)"));
        k.inputs = {treeIn("Tree"), treeIn("Guide")};
        k.outputs = {out("Tree", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            const Data all = (*a.inTrees)[0].flatten();
            Tree out;
            size_t at = 0;
            for (const Branch& b : (*a.inTrees)[1].branches) {
                const size_t n = std::min(b.items.size(), all.size() - at);
                out.branches.push_back({b.path, Data(all.begin() + long(at), all.begin() + long(at + n))});
                at += n;
            }
            if (at < all.size()) a.warnings.push_back(tr("%1 items left over: the guide has fewer places.", all.size() - at));
            (*a.outTrees)[0] = std::move(out);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("trees.nullcheck", "Null Check", QT_TRANSLATE_NOOP("DNURBS", "For each branch, whether it holds an empty or invalid item, and how many"));
        k.inputs = {treeIn("Tree")};
        k.outputs = {out("Empty", Type::Boolean), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            Tree flag, count;
            for (const Branch& b : (*a.inTrees)[0].branches) {
                const long long n = (long long)std::count_if(b.items.begin(), b.items.end(), isBroken);
                flag.branches.push_back({b.path, {Value::boolean(n > 0)}});
                count.branches.push_back({b.path, {Value::integer(n)}});
            }
            (*a.outTrees)[0] = std::move(flag);
            (*a.outTrees)[1] = std::move(count);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("trees.prune", "Prune Tree", QT_TRANSLATE_NOOP("DNURBS", "Drops the branches with fewer than Minimum items, or more than Maximum (0: no maximum)"));
        k.inputs = {treeIn("Tree"), in("Minimum", Type::Integer, integer(1)), in("Maximum", Type::Integer, integer(0))};
        k.outputs = {out("Tree", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            const long long lo = integerOf(a.in[1]), hi = integerOf(a.in[2]);
            Tree t;
            for (const Branch& b : (*a.inTrees)[0].branches) {
                const long long n = (long long)b.items.size();
                if (n >= lo && (hi <= 0 || n <= hi)) t.branches.push_back(b);
            }
            (*a.outTrees)[0] = std::move(t);
            return true;
        };
        ks.push_back(std::move(k));
    }
    for (const bool two : {false, true}) {
        NodeKind k = treeKind(two ? "trees.relative2" : "trees.relative", two ? "Relative Items" : "Relative Item",
                              two ? QT_TRANSLATE_NOOP("DNURBS", "Each item of tree A with its partner in tree B an offset away ({1}[1]: next branch, next item)")
                                  : QT_TRANSLATE_NOOP("DNURBS", "Each item with its partner an offset away in the same tree ({1}[1]: next branch, next item)"));
        if (two) k.inputs = {treeIn("Tree A"), treeIn("Tree B")};
        else k.inputs = {treeIn("Tree")};
        k.inputs.push_back(in("Offset", Type::Text, text("[1]")));
        k.inputs.push_back(in("Wrap Paths", Type::Boolean, boolean(false)));
        k.inputs.push_back(in("Wrap Items", Type::Boolean, boolean(false)));
        k.outputs = {out("A", Type::Any), out("B", Type::Any)};
        k.run = [two](RunArgs& a, std::string& error) {
            const size_t o = two ? 2 : 1;
            Path off;
            long long item = 0;
            if (!readOffset(words(a.in[o]), off, item, error)) return false;
            const bool wp = yes(a.in[o + 1]), wi = yes(a.in[o + 2]);
            const Tree& from = (*a.inTrees)[0];
            const Tree& to = (*a.inTrees)[two ? 1 : 0];
            Tree ta, tb;
            for (size_t bi = 0; bi < from.branches.size(); ++bi) {
                Branch ba{from.branches[bi].path, {}}, bb{from.branches[bi].path, {}};
                for (size_t j = 0; j < from.branches[bi].items.size(); ++j) {
                    const Data* branch = nullptr;
                    size_t at = 0;
                    if (!partner(from, bi, (long long)j, to, off, item, wp, wi, branch, at)) continue;
                    ba.items.push_back(from.branches[bi].items[j]);
                    bb.items.push_back((*branch)[at]);
                }
                // Card NODEGAP: a branch none of whose items has a partner (the last branch with offset {1} and Wrap
                // Paths off) is left out, not given as an empty branch that warns downstream.
                if (ba.items.empty() && !from.branches[bi].items.empty()) continue;
                ta.branches.push_back(std::move(ba));
                tb.branches.push_back(std::move(bb));
            }
            (*a.outTrees)[0] = std::move(ta);
            (*a.outTrees)[1] = std::move(tb);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("trees.replacepaths", "Replace Paths", QT_TRANSLATE_NOOP("DNURBS", "Branches whose path fits a Search mask get the Replace path at the same place"));
        k.inputs = {treeIn("Tree"), whole("Search", Type::Text, text("{0}")), whole("Replace", Type::Text, text("{1}"))};
        k.outputs = {out("Tree", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::vector<MaskPart>> masks;
            std::vector<Path> to;
            if (!masksOf(a.in[1], masks, error) || !pathsOf(a.in[2], to, error)) return false;
            if (to.empty()) {
                (*a.outTrees)[0] = (*a.inTrees)[0];
                return true;
            }
            std::vector<Tree> parts;
            for (const Branch& b : (*a.inTrees)[0].branches) {
                Path p = b.path;
                for (size_t m = 0; m < masks.size(); ++m)
                    if (matchFrom(b.path, 0, masks[m], 0)) {
                        p = to[std::min(m, to.size() - 1)];
                        break;
                    }
                Tree one;
                one.branches.push_back({p, b.items});
                parts.push_back(std::move(one));
            }
            (*a.outTrees)[0] = mergeTrees(parts);  // branches that now share a path join
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("trees.shiftpaths", "Shift Paths", QT_TRANSLATE_NOOP("DNURBS", "Every path loses Offset parts at its start (or, negative, at its end); branches that then share a path join"));
        k.inputs = {treeIn("Tree"), in("Offset", Type::Integer, integer(1))};
        k.outputs = {out("Tree", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            const long long s = integerOf(a.in[1]);
            std::vector<Tree> parts;
            for (const Branch& b : (*a.inTrees)[0].branches) {
                Path p = b.path;
                const size_t n = std::min<size_t>(size_t(std::llabs(s)), p.size() > 0 ? p.size() - 1 : 0);  // one part stays
                if (s > 0) p.erase(p.begin(), p.begin() + long(n));
                else p.resize(p.size() - n);
                Tree one;
                one.branches.push_back({p, b.items});
                parts.push_back(std::move(one));
            }
            (*a.outTrees)[0] = mergeTrees(parts);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("trees.split", "Split Tree", QT_TRANSLATE_NOOP("DNURBS", "The branches whose path fits one of the masks, and the rest"));
        k.inputs = {treeIn("Tree"), whole("Masks", Type::Text, text("{0;*}"))};
        k.outputs = {out("Matching", Type::Any), out("Rest", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::vector<MaskPart>> masks;
            if (!masksOf(a.in[1], masks, error)) return false;
            Tree yesT, noT;
            for (const Branch& b : (*a.inTrees)[0].branches) (anyMatch(b.path, masks) ? yesT : noT).branches.push_back(b);
            (*a.outTrees)[0] = std::move(yesT);
            (*a.outTrees)[1] = std::move(noT);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = treeKind("trees.item", "Tree Item", QT_TRANSLATE_NOOP("DNURBS", "The item at Index in the branch at Path (Wrap: past the end goes round)"));
        k.inputs = {treeIn("Tree"), in("Path", Type::Text, text("{0}")), in("Index", Type::Integer, integer(0)), in("Wrap", Type::Boolean, boolean(false))};
        k.outputs = {out("Item", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<Path> paths;
            if (!pathsOf(a.in[1], paths, error)) return false;
            if (paths.empty()) return error = tr("Path is empty: give the branch's path, such as {0}."), false;  // card 40G
            const bool wrap = yes(a.in[3]);
            Data out;
            const Data idx = withoutEmpty(a, 2, "Index");
            for (size_t i = 0; i < std::max(paths.size(), idx.size()); ++i) {
                const Path& p = paths[std::min(i, paths.size() - 1)];
                const long long* ji = idx.empty() ? nullptr : idx[std::min(i, idx.size() - 1)].asInteger();
                const long long j = ji ? *ji : 0;
                const Data* d = (*a.inTrees)[0].find(p);
                if (!d || d->empty()) {
                    a.warnings.push_back(tr("There is no branch %1.", pathText(p)));
                    continue;
                }
                const long long n = (long long)d->size();
                if (j < 0 || j >= n) {
                    if (!wrap) {
                        a.warnings.push_back(tr("Branch %1 has no item %2.", pathText(p), j));
                        continue;
                    }
                }
                out.push_back((*d)[size_t(((j % n) + n) % n)]);
            }
            (*a.outTrees)[0] = Tree::list(std::move(out));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool kTreesAdded = addKindSource(makeTreesKinds);

}  // namespace

std::optional<bool> pathMatches(const Path& path, const std::string& mask, std::string* why)
{
    const auto m = readMask(mask);
    if (!m) {
        if (why) *why = tr("\"%1\" is not a path mask; write it like {0;*} or {?;(0,2)}.", mask);
        return std::nullopt;
    }
    return matchFrom(path, 0, *m, 0);
}

}  // namespace dn::nodes
