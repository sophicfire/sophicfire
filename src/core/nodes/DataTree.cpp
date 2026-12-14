// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Data trees (docs/commands/nodes.md, 数据; batch 22 card C).
#include "core/nodes/DataTree.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <set>
#include <stdexcept>

#include "core/Tr.h"
#include "core/nodes/NodeOutputs.h"  // card NODEDRAG

namespace dn::nodes {

// ---- card NODEDRAG: shared outputs (NodeOutputs.h)

OutputBlock::OutputBlock(std::vector<Tree> trees) : m_trees(std::move(trees)), m_flat(m_trees.size()) {}

const Data& OutputBlock::flat(size_t o) const
{
    static const Data none;
    const Tree& t = m_trees[o];
    if (t.branches.empty()) return none;
    if (t.branches.size() == 1) return t.branches[0].items;  // most outputs: the one branch is the list
    const std::lock_guard<std::mutex> hold(m_lock);
    std::unique_ptr<const Data>& f = m_flat[o];
    if (!f) f = std::make_unique<const Data>(t.flatten());
    return *f;
}

OutputTrees& OutputTrees::operator=(std::vector<Tree> trees)
{
    m_block = std::make_shared<const OutputBlock>(std::move(trees));
    return *this;
}

OutputLists& OutputLists::operator=(std::vector<Data> lists)
{
    std::vector<Tree> trees;
    trees.reserve(lists.size());
    for (Data& d : lists) trees.push_back(Tree::list(std::move(d)));
    m_block = std::make_shared<const OutputBlock>(std::move(trees));
    return *this;
}

const Data& OutputLists::at(size_t i) const
{
    if (i >= size()) throw std::out_of_range("OutputLists::at");
    return (*this)[i];
}

std::vector<Data> OutputLists::toVector() const
{
    std::vector<Data> v;
    v.reserve(size());
    for (size_t i = 0; i < size(); ++i) v.push_back((*this)[i]);
    return v;
}

Tree Tree::list(Data items, Path path)
{
    Tree t;
    t.branches.push_back({std::move(path), std::move(items)});
    return t;
}

bool Tree::empty() const
{
    for (const Branch& b : branches)
        if (!b.items.empty()) return false;
    return true;
}

size_t Tree::count() const
{
    size_t n = 0;
    for (const Branch& b : branches) n += b.items.size();
    return n;
}

Data Tree::flatten() const
{
    Data d;
    d.reserve(count());
    for (const Branch& b : branches) d.insert(d.end(), b.items.begin(), b.items.end());
    return d;
}

const Data* Tree::find(const Path& path) const
{
    for (const Branch& b : branches)
        if (b.path == path) return &b.items;
    return nullptr;
}

Data& Tree::at(const Path& path)
{
    // Trees are mostly built in order, so the branch wanted is usually the last one.
    if (!branches.empty() && branches.back().path == path) return branches.back().items;
    constexpr size_t kSmall = 16;  // up to this many branches: looked through from the end, as always
    if (branches.size() <= kSmall) {
        for (auto it = branches.rbegin(); it != branches.rend(); ++it)
            if (it->path == path) return it->items;
        branches.push_back({path, {}});
        return branches.back().items;
    }
    // Card 40F: by the path index (the same branch the look from the end finds: the last one with the path).
    PathIndex& ix = pathIndex;
    auto rebuild = [&] {
        ix.where.clear();
        ix.indexed = 0;
    };
    if (ix.indexed > branches.size()) rebuild();  // branches taken away
    for (int pass = 0; pass < 2; ++pass) {
        for (; ix.indexed < branches.size(); ++ix.indexed) ix.where[branches[ix.indexed].path] = ix.indexed;
        const auto it = ix.where.find(path);
        if (it == ix.where.end()) break;
        if (it->second < branches.size() && branches[it->second].path == path) return branches[it->second].items;
        rebuild();  // branches moved under it: made again, then looked up once more
    }
    branches.push_back({path, {}});
    ix.where[path] = branches.size() - 1;
    ix.indexed = branches.size();
    return branches.back().items;
}

std::string pathText(const Path& path)
{
    std::string s = "{";
    for (size_t i = 0; i < path.size(); ++i) {
        if (i) s += ';';
        s += std::to_string(path[i]);
    }
    return s + "}";
}

std::optional<Path> readPath(const std::string& text)
{
    std::string s;
    for (char c : text)
        if (!std::isspace((unsigned char)c)) s += c;
    if (!s.empty() && s.front() == '{') {
        if (s.back() != '}') return std::nullopt;
        s = s.substr(1, s.size() - 2);
    }
    Path p;
    if (s.empty()) return p;
    size_t at = 0;
    while (at <= s.size()) {
        const size_t end = std::min(s.find(';', at), s.size());
        const std::string part = s.substr(at, end - at);
        if (part.empty()) return std::nullopt;
        size_t used = 0;
        try {
            const long v = std::stol(part, &used);
            if (used != part.size() || v < -1000000000L || v > 1000000000L) return std::nullopt;
            p.push_back(int(v));
        } catch (...) {
            return std::nullopt;
        }
        at = end + 1;
    }
    return p;
}

Tree graftTree(const Tree& t)
{
    Tree out;
    for (const Branch& b : t.branches) {
        if (b.items.empty()) {
            out.branches.push_back(b);  // an empty branch stays (nothing to give a branch of its own)
            continue;
        }
        for (size_t i = 0; i < b.items.size(); ++i) {
            Path p = b.path;
            p.push_back(int(i));
            out.branches.push_back({std::move(p), {b.items[i]}});
        }
    }
    return out;
}

Tree flattenTree(const Tree& t, const Path& to) { return Tree::list(t.flatten(), to); }

Tree simplifyTree(const Tree& t)
{
    if (t.branches.empty()) return t;
    // How many leading parts every path shares, keeping at least one part of the shortest path.
    size_t shortest = t.branches[0].path.size();
    for (const Branch& b : t.branches) shortest = std::min(shortest, b.path.size());
    size_t common = 0;
    while (common + 1 < shortest) {
        bool same = true;
        for (const Branch& b : t.branches) same = same && b.path[common] == t.branches[0].path[common];
        if (!same) break;
        ++common;
    }
    if (common == 0) return t;
    Tree out;
    for (const Branch& b : t.branches) out.branches.push_back({Path(b.path.begin() + long(common), b.path.end()), b.items});
    return out;
}

Tree reverseTree(const Tree& t)
{
    Tree out = t;
    for (Branch& b : out.branches) std::reverse(b.items.begin(), b.items.end());
    return out;
}

Tree applyModifiers(const Tree& t, unsigned mods)
{
    Tree out = t;
    if (mods & ModReverse) out = reverseTree(out);
    if (mods & ModFlatten) out = flattenTree(out);
    if (mods & ModGraft) out = graftTree(out);  // N-B: after Flatten too ("flatten,graft": every item in a branch {0;i})
    if (mods & ModSimplify) out = simplifyTree(out);
    return out;
}

Tree trimTree(const Tree& t, int depth)
{
    Tree out;
    for (const Branch& b : t.branches) {
        const size_t keep = b.path.size() > size_t(std::max(0, depth)) ? b.path.size() - size_t(std::max(0, depth)) : 1;
        Path p(b.path.begin(), b.path.begin() + long(std::min(keep, b.path.size())));
        if (p.empty()) p = {0};
        Data& d = out.at(p);
        d.insert(d.end(), b.items.begin(), b.items.end());
    }
    return out;
}

Tree flipTree(const Tree& t)
{
    size_t columns = 0;
    for (const Branch& b : t.branches) columns = std::max(columns, b.items.size());
    Tree out;
    for (size_t j = 0; j < columns; ++j) {
        Data& d = out.at({int(j)});
        for (const Branch& b : t.branches)
            if (j < b.items.size()) d.push_back(b.items[j]);
    }
    return out;
}

Tree mergeTrees(const std::vector<Tree>& trees)
{
    Tree out;
    for (const Tree& t : trees)
        for (const Branch& b : t.branches) {
            Data& d = out.at(b.path);
            d.insert(d.end(), b.items.begin(), b.items.end());
        }
    return out;
}

namespace {

// One part of a source pattern: a letter (any whole number) or a whole number that must match.
struct Part {
    std::string name;  // empty: a number
    int number = 0;
};

struct Pattern {
    std::vector<Part> parts;   // a source's parts
    std::vector<std::string> exprs;  // a target's parts: index arithmetic on the source's letters ("a", "b+1", "i-1", "(i/3)")
    std::string item;          // the "(...)" after the braces: a source's item letter, a target's item index (empty: none)
};

// Index arithmetic (N-B): whole numbers, the source's letters, + - * / (or \, rounding down) %, brackets.
class IndexExpr {
public:
    IndexExpr(const std::string& s, const std::map<std::string, int>& vars) : m_s(s), m_vars(vars) {}
    // The value; nothing (and `bad` the letter or text) when it cannot be worked out.
    std::optional<long long> value(std::string& bad)
    {
        m_bad.clear();
        const auto v = sum();
        if (!v || m_at != m_s.size()) {
            bad = m_bad.empty() ? m_s : m_bad;
            return std::nullopt;
        }
        return v;
    }
    // The letters it uses.
    static std::vector<std::string> letters(const std::string& s)
    {
        std::vector<std::string> out;
        for (size_t i = 0; i < s.size();) {
            if (!std::isalpha((unsigned char)s[i])) {
                ++i;
                continue;
            }
            std::string n;
            while (i < s.size() && std::isalpha((unsigned char)s[i])) n += s[i++];
            out.push_back(n);
        }
        return out;
    }

private:
    std::optional<long long> sum()
    {
        auto v = product();
        while (v && m_at < m_s.size() && (m_s[m_at] == '+' || m_s[m_at] == '-')) {
            const char op = m_s[m_at++];
            const auto r = product();
            if (!r) return std::nullopt;
            v = op == '+' ? *v + *r : *v - *r;
        }
        return v;
    }
    std::optional<long long> product()
    {
        auto v = factor();
        while (v && m_at < m_s.size() && (m_s[m_at] == '*' || m_s[m_at] == '/' || m_s[m_at] == '\\' || m_s[m_at] == '%')) {
            const char op = m_s[m_at++];
            const auto r = factor();
            if (!r) return std::nullopt;
            if (op == '*') v = *v * *r;
            else if (*r == 0) {
                m_bad = m_s;
                return std::nullopt;
            } else if (op == '%') v = ((*v % *r) + *r) % *r;
            else v = (*v - (((*v % *r) + *r) % *r)) / *r;  // rounds down
        }
        return v;
    }
    std::optional<long long> factor()
    {
        if (m_at >= m_s.size()) return std::nullopt;
        const char c = m_s[m_at];
        if (c == '-') {
            ++m_at;
            const auto v = factor();
            return v ? std::optional<long long>(-*v) : std::nullopt;
        }
        if (c == '(') {
            ++m_at;
            const auto v = sum();
            if (!v || m_at >= m_s.size() || m_s[m_at] != ')') return std::nullopt;
            ++m_at;
            return v;
        }
        if (std::isdigit((unsigned char)c)) {
            long long v = 0;
            while (m_at < m_s.size() && std::isdigit((unsigned char)m_s[m_at])) {
                v = v * 10 + (m_s[m_at++] - '0');
                if (v > 1000000000LL) return std::nullopt;
            }
            return v;
        }
        if (std::isalpha((unsigned char)c)) {
            std::string n;
            while (m_at < m_s.size() && std::isalpha((unsigned char)m_s[m_at])) n += m_s[m_at++];
            const auto it = m_vars.find(n);
            if (it == m_vars.end()) {
                m_bad = n;
                return std::nullopt;
            }
            return it->second;
        }
        return std::nullopt;
    }
    const std::string& m_s;
    const std::map<std::string, int>& m_vars;
    size_t m_at = 0;
    std::string m_bad;
};

// The parts between the braces, split at ';' outside brackets.
std::vector<std::string> splitParts(const std::string& inside)
{
    std::vector<std::string> out;
    if (inside.empty()) return out;
    std::string cur;
    int depth = 0;
    for (char c : inside) {
        if (c == '(') ++depth;
        if (c == ')') --depth;
        if (c == ';' && depth == 0) {
            out.push_back(cur);
            cur.clear();
        } else cur += c;
    }
    out.push_back(cur);
    return out;
}

bool exprChars(const std::string& e)
{
    if (e.empty()) return false;
    int depth = 0;
    for (char c : e) {
        if (c == '(') ++depth;
        if (c == ')' && --depth < 0) return false;
        if (!std::isalnum((unsigned char)c) && !std::strchr("+-*/\\%()", c)) return false;
    }
    return depth == 0;
}

std::optional<Pattern> readPattern(const std::string& text, bool target)
{
    std::string s;
    for (char c : text)
        if (!std::isspace((unsigned char)c)) s += c;
    Pattern p;
    const size_t open = s.find('{'), close = s.rfind('}');
    if (open != 0 || close == std::string::npos) return std::nullopt;
    const std::string inside = s.substr(1, close - 1);
    std::string rest = s.substr(close + 1);
    if (!rest.empty()) {
        if (rest.front() != '(' || rest.back() != ')' || rest.size() < 3) return std::nullopt;
        p.item = rest.substr(1, rest.size() - 2);
        if (target) {
            if (!exprChars(p.item)) return std::nullopt;
        } else
            for (char c : p.item)
                if (!std::isalpha((unsigned char)c)) return std::nullopt;
    }
    for (const std::string& tok : splitParts(inside)) {
        if (tok.empty()) return std::nullopt;
        if (target) {
            if (!exprChars(tok)) return std::nullopt;
            p.exprs.push_back(tok);
            continue;
        }
        Part part;
        size_t i = 0;
        while (i < tok.size() && std::isalpha((unsigned char)tok[i])) part.name += tok[i++];
        if (part.name.empty()) {
            try {
                size_t used = 0;
                part.number = std::stoi(tok, &used);
                if (used != tok.size()) return std::nullopt;
            } catch (...) {
                return std::nullopt;
            }
        } else if (i < tok.size())
            return std::nullopt;  // a source's part is a letter or a number
        p.parts.push_back(std::move(part));
    }
    return p;
}

}  // namespace

bool mapPaths(const Tree& t, const std::string& source, const std::string& target, Tree& out, std::string* why, int* leftOut)
{
    if (leftOut) *leftOut = 0;
    const auto src = readPattern(source, false);
    const auto dst = readPattern(target, true);
    if (!src || !dst) {
        if (why)
            *why = tr("A rule is written like {a;b} -> {b;a} (letters for any number, (i) for the item's index; a target may count: {a;b-1}, "
                      "{a;i/3}, {a}(i+1)): \"%1\" cannot be read.",
                      !src ? source : target);
        return false;
    }
    // Every letter the target uses must come from the source.
    std::set<std::string> known;
    for (const Part& q : src->parts)
        if (!q.name.empty()) known.insert(q.name);
    if (!src->item.empty()) known.insert(src->item);
    std::vector<std::string> used;
    for (const std::string& e : dst->exprs)
        for (const std::string& l : IndexExpr::letters(e)) used.push_back(l);
    for (const std::string& l : IndexExpr::letters(dst->item)) used.push_back(l);
    bool perItem = false;
    for (const std::string& l : used) {
        if (!known.count(l)) {
            if (why) *why = tr("The target uses \"%1\", which the source does not have.", l);
            return false;
        }
        perItem = perItem || l == src->item;
    }
    const bool placed = !dst->item.empty();
    out = Tree();
    std::string bad;
    for (const Branch& b : t.branches) {
        std::map<std::string, int> vars;
        bool match = b.path.size() == src->parts.size();
        for (size_t k = 0; match && k < b.path.size(); ++k) {
            const Part& p = src->parts[k];
            if (p.name.empty()) match = p.number == b.path[k];
            else if (const auto it = vars.find(p.name); it != vars.end()) match = it->second == b.path[k];
            else vars[p.name] = b.path[k];
        }
        if (!match) {
            Data& d = out.at(b.path);
            d.insert(d.end(), b.items.begin(), b.items.end());
            continue;
        }
        bool failed = false;
        const auto pathFor = [&](int item) {
            if (!src->item.empty()) vars[src->item] = item;
            Path p;
            for (const std::string& e : dst->exprs) {
                const auto v = IndexExpr(e, vars).value(bad);
                if (!v || *v < -1000000000LL || *v > 1000000000LL) {
                    failed = true;
                    return p;
                }
                p.push_back(int(*v));
            }
            return p;
        };
        const auto indexFor = [&](int item) -> long long {
            if (!src->item.empty()) vars[src->item] = item;
            const auto v = IndexExpr(dst->item, vars).value(bad);
            if (!v) {
                failed = true;
                return 0;
            }
            // Card N-G1: outside the list ("(i-1)" for the first item): that item is left out, the others go on.
            // Card NODEGAP: below 0 is the usual shift and is left out quietly (-3); only an absurd index counts (-2).
            if (*v < 0) return -3;
            if (*v > 10000000LL) return -2;
            return *v;
        };
        if (perItem || placed)
            for (size_t i = 0; i < b.items.size(); ++i) {
                const Path p = pathFor(int(i));
                const long long at = placed ? indexFor(int(i)) : -1;
                if (failed) break;
                if (at == -2 || at == -3) {
                    if (leftOut && at == -2) ++*leftOut;
                    out.at(p);  // its branch is still there
                    continue;
                }
                Data& d = out.at(p);
                if (at < 0) d.push_back(b.items[i]);
                else {
                    // An item index in the target places the item there; places skipped stay empty.
                    if (d.size() <= size_t(at)) d.resize(size_t(at) + 1);
                    d[size_t(at)] = b.items[i];
                }
            }
        else {
            const Path p = pathFor(0);
            if (!failed) {
                Data& d = out.at(p);
                d.insert(d.end(), b.items.begin(), b.items.end());
            }
        }
        if (failed) {
            if (why) *why = tr("The target \"%1\" cannot be worked out for branch %2 (%3).", target, pathText(b.path), bad);
            return false;
        }
    }
    return true;
}

std::string modifierLetters(unsigned mods)
{
    std::string s;
    if (mods & ModFlatten) s += 'F';
    if (mods & ModGraft) s += 'G';
    if (mods & ModSimplify) s += 'S';
    if (mods & ModReverse) s += 'R';
    return s;
}

const char* modifierName(Modifier m)
{
    switch (m) {
    case ModFlatten: return "Flatten";
    case ModGraft: return "Graft";
    case ModSimplify: return "Simplify";
    case ModReverse: return "Reverse";
    }
    return "";
}

std::vector<std::string> modifierWords(unsigned mods)
{
    std::vector<std::string> w;
    if (mods & ModFlatten) w.push_back("flatten");
    if (mods & ModGraft) w.push_back("graft");
    if (mods & ModSimplify) w.push_back("simplify");
    if (mods & ModReverse) w.push_back("reverse");
    return w;
}

unsigned modifiersFromWords(const std::vector<std::string>& words)
{
    unsigned m = 0;
    for (const std::string& w : words) {
        if (w == "flatten") m = (m & ~unsigned(ModGraft)) | ModFlatten;  // N-B: graft then flatten is flatten alone
        else if (w == "graft") m |= ModGraft;                            // flatten then graft does both
        else if (w == "simplify") m |= ModSimplify;
        else if (w == "reverse") m |= ModReverse;
    }
    return m;
}

bool isModifierWord(const std::string& w) { return w == "flatten" || w == "graft" || w == "simplify" || w == "reverse"; }

}  // namespace dn::nodes
