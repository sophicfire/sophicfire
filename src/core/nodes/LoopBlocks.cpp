// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 43C (docs/commands/nodes_loops.md): For Each and Branch, and what Loop shares with them (LoopBlocks.h).
#include "core/nodes/LoopBlocks.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <numeric>
#include <set>
#include <unordered_set>

#include "core/Tr.h"
#include "core/nodes/AttrOps.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Limits.h"
#include "core/nodes/NodeCache.h"
#include "core/nodes/NodeFile.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {

namespace {

constexpr int kDeepest = 16;  // as Subnet.cpp: a saved node that holds itself stops here

// The words the block kinds show, for translation.
[[maybe_unused]] const char* const kBlockWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "For Each"), QT_TRANSLATE_NOOP("DNURBS", "Branch"),  QT_TRANSLATE_NOOP("DNURBS", "Piece"),
    QT_TRANSLATE_NOOP("DNURBS", "Choose"),   QT_TRANSLATE_NOOP("DNURBS", "Pieces"),  QT_TRANSLATE_NOOP("DNURBS", "By"),
    QT_TRANSLATE_NOOP("DNURBS", "Count"),    QT_TRANSLATE_NOOP("DNURBS", "Condition"), QT_TRANSLATE_NOOP("DNURBS", "If True"),
    QT_TRANSLATE_NOOP("DNURBS", "If False"), QT_TRANSLATE_NOOP("DNURBS", "Value"),   QT_TRANSLATE_NOOP("DNURBS", "Name")};

std::string lowerTrim(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    s.erase(0, i);
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string firstText(const Tree& t)
{
    const Data d = t.flatten();
    if (d.empty()) return {};
    if (const auto v = convert(d.front(), Type::Text); v && v->asText()) return *v->asText();
    return {};
}

bool truthOf(const Tree& t)
{
    const Data d = t.flatten();
    if (d.empty()) return false;
    const auto b = convert(d.front(), Type::Boolean);
    return b && b->asBoolean() && *b->asBoolean();
}

Port wholePort(const char* name, Type type, Data defaults = {})
{
    Port p;
    p.name = name;
    p.type = type;
    p.wholeList = true;
    p.optional = true;
    p.defaults = std::move(defaults);
    return p;
}

// ---- pieces
// The connected pieces of one geometry value: faces sharing a point are one piece (meshes, SubDs, surfaces and
// polysurfaces); anything else, or a geometry of one piece, is itself.
void connectedPieces(const Value& v, std::vector<Tree>& out, std::string& error)
{
    const auto* gp = v.asGeometry();
    if (!gp || !*gp) {
        out.push_back(Tree::list({v}));
        return;
    }
    const auto faces = attr::elementPoints(**gp, attr::Domain::Face);
    if (faces.size() < 2) {
        out.push_back(Tree::list({v}));
        return;
    }
    size_t points = 0;
    for (const auto& f : faces)
        for (int p : f) points = std::max(points, size_t(std::max(p, 0)) + 1);
    std::vector<int> root(points);
    std::iota(root.begin(), root.end(), 0);
    auto find = [&](int x) {
        while (root[size_t(x)] != x) x = root[size_t(x)] = root[size_t(root[size_t(x)])];
        return x;
    };
    for (const auto& f : faces)
        for (size_t k = 1; k < f.size(); ++k)
            if (f[0] >= 0 && f[k] >= 0) root[size_t(find(f[k]))] = find(f[0]);
    std::vector<int> pieceOf(faces.size(), -1);
    std::vector<int> pieceRoot;
    for (size_t f = 0; f < faces.size(); ++f) {
        if (faces[f].empty() || faces[f][0] < 0) continue;
        const int r = find(faces[f][0]);
        auto it = std::find(pieceRoot.begin(), pieceRoot.end(), r);
        if (it == pieceRoot.end()) {
            pieceRoot.push_back(r);
            it = pieceRoot.end() - 1;
        }
        pieceOf[f] = int(it - pieceRoot.begin());
    }
    if (pieceRoot.size() <= 1) {
        out.push_back(Tree::list({v}));
        return;
    }
    for (size_t p = 0; p < pieceRoot.size(); ++p) {
        std::vector<unsigned char> keep(faces.size(), 0);
        for (size_t f = 0; f < faces.size(); ++f) keep[f] = pieceOf[f] == int(p) ? 1 : 0;
        std::string why;
        attr::GeomPtr part = attr::keepOnly(*gp, attr::Domain::Face, keep, why);
        if (!why.empty()) {
            error = why;
            return;
        }
        if (part) out.push_back(Tree::list({Value::geometry(part)}));
    }
}

// Each point or face group of one geometry value: the geometry keeping that group's elements (attributes following).
// Card 44B: `only` (not empty): just those groups, in that order (one not there is an error).
void groupPieces(const Value& v, std::vector<Tree>& out, std::vector<std::string>* names, std::string& error, const std::vector<std::string>& only = {})
{
    const auto* gp = v.asGeometry();
    const attr::AttrPtr a = gp && *gp ? attr::attributesOf(*gp) : nullptr;
    if (!a) {
        if (!only.empty()) error = tr("By group: this geometry has no groups.");
        return;
    }
    std::vector<attr::ColumnPtr> cols = a->columns;
    if (!only.empty()) {
        cols.clear();
        for (const std::string& n : only) {
            attr::ColumnPtr c = a->findPtr(n);
            if (!c || !c->isGroup()) {
                error = tr("By group: there is no group \"%1\" on this geometry.", n);
                return;
            }
            cols.push_back(c);
        }
    }
    for (attr::ColumnPtr c : cols) {
        if (c->isGroup() && (c->domain == attr::Domain::Vertex || c->domain == attr::Domain::Edge)) {  // card 44B: the faces they touch
            auto fc = attr::makeColumn(c->name, attr::Domain::Face, attr::AType::Flag, 0);
            fc->flag = attr::facesTouching(**gp, c->domain, c->flag);
            c = fc;
        }
        if (!c->isGroup() || (c->domain != attr::Domain::Point && c->domain != attr::Domain::Face)) continue;
        if (std::none_of(c->flag.begin(), c->flag.end(), [](unsigned char f) { return f != 0; })) continue;
        std::string why;
        attr::GeomPtr part = attr::keepOnly(*gp, c->domain, c->flag, why);
        if (!why.empty()) {
            error = tr("Group %1: %2", c->name, why);
            return;
        }
        if (!part) continue;
        out.push_back(Tree::list({Value::geometry(part)}));
        if (names) names->push_back(c->name);
    }
}

// Card 44B: one piece per different value of a point or face attribute (named by the value).
void valuePieces(const Value& v, const std::string& name, std::vector<Tree>& out, std::vector<std::string>* names, std::string& error)
{
    const auto* gp = v.asGeometry();
    const attr::AttrPtr a = gp && *gp ? attr::attributesOf(*gp) : nullptr;
    const attr::Column* c = a ? a->find(name) : nullptr;
    if (!c) {
        error = tr("By value: there is no attribute \"%1\" on this geometry.", name);
        return;
    }
    if (c->domain != attr::Domain::Point && c->domain != attr::Domain::Face) {
        error = tr("By value: \"%1\" is on %2; it takes a point or face attribute.", name, attr::domainWord(c->domain));
        return;
    }
    std::vector<std::string> keys(c->size()), order;
    std::set<std::string> seen;
    for (size_t i = 0; i < keys.size(); ++i) {
        keys[i] = toText(c->value(i));
        if (seen.insert(keys[i]).second) order.push_back(keys[i]);
    }
    for (const std::string& k : order) {
        std::vector<unsigned char> keep(keys.size(), 0);
        for (size_t i = 0; i < keys.size(); ++i) keep[i] = keys[i] == k;
        std::string why;
        attr::GeomPtr part = attr::keepOnly(*gp, c->domain, keep, why);
        if (!why.empty()) {
            error = tr("Value %1: %2", k, why);
            return;
        }
        if (!part) continue;
        out.push_back(Tree::list({Value::geometry(part)}));
        if (names) names->push_back(k);
    }
}

}  // namespace

std::vector<Tree> forEachPieces(const Tree& pieces, const std::string& byText, std::string& error, std::vector<std::string>* names)
{
    std::vector<Tree> out;
    const std::string by = lowerTrim(byText);
    if (by.empty() || by == "item" || by == "items" || by == "object" || by == "objects") {
        for (const Branch& b : pieces.branches)
            for (const Value& v : b.items) out.push_back(Tree::list({v}));
    } else if (by == "branch" || by == "branches" || by == "list" || by == "lists") {
        for (const Branch& b : pieces.branches) out.push_back(Tree::list(b.items, b.path));
    } else if (by == "connected" || by == "piece" || by == "pieces" || by == "part" || by == "parts") {
        for (const Branch& b : pieces.branches)
            for (const Value& v : b.items) {
                connectedPieces(v, out, error);
                if (!error.empty()) return {};
            }
    } else if (by == "group" || by == "groups") {
        for (const Branch& b : pieces.branches)
            for (const Value& v : b.items) {
                groupPieces(v, out, names, error);
                if (!error.empty()) return {};
            }
    } else if (by.rfind("group:", 0) == 0 || by.rfind("groups:", 0) == 0) {  // card 44B: only the groups named
        std::vector<std::string> only;
        const std::string list = byText.substr(byText.find(':') + 1);
        for (size_t p = 0, q; p <= list.size(); p = q + 1) {
            q = list.find(',', p);
            if (q == std::string::npos) q = list.size();
            std::string nm = list.substr(p, q - p);
            while (!nm.empty() && nm.front() == ' ') nm.erase(0, 1);
            while (!nm.empty() && nm.back() == ' ') nm.pop_back();
            if (!nm.empty()) only.push_back(nm);
        }
        if (only.empty()) {
            error = tr("By group: name the groups after the colon (group:roof,walls).");
            return {};
        }
        for (const Branch& b : pieces.branches)
            for (const Value& v : b.items) {
                groupPieces(v, out, names, error, only);
                if (!error.empty()) return {};
            }
    } else if (by.rfind("value:", 0) == 0) {  // card 44B: one piece per value of an attribute (no groups first)
        std::string name = byText.substr(byText.find(':') + 1);
        while (!name.empty() && name.front() == ' ') name.erase(0, 1);
        while (!name.empty() && name.back() == ' ') name.pop_back();
        for (const Branch& b : pieces.branches)
            for (const Value& v : b.items) {
                valuePieces(v, name, out, names, error);
                if (!error.empty()) return {};
            }
    } else if (by == "count" || by == "times" || by == "n" || by == "number") {
        const Data d = pieces.flatten();
        long long n = 0;
        if (!d.empty())
            if (const auto v = convert(d.front(), Type::Integer); v && v->asInteger()) n = *v->asInteger();
        const long long most = std::max(1LL, runLimits().runs);
        if (n > most) {
            error = tr("By count: %1 times is more than one node may make (%2 results, the node limits).", std::to_string(n), std::to_string(most));
            return {};
        }
        for (long long i = 0; i < n; ++i) out.push_back(Tree::list({Value::integer(i)}));
    } else {
        error = tr("By is item, branch, connected, group (or group:a,b for some), value:name or count, not \"%1\".", byText);
        return {};
    }
    if (names && names->size() < out.size()) names->resize(out.size());
    return out;
}

// ---- what the blocks share
Block blockOf(const std::string& kind)
{
    if (kind == kLoopKind || kind.rfind("loop:", 0) == 0) return Block::Loop;
    if (kind == kForEachKind || kind.rfind("foreach:", 0) == 0) return Block::ForEach;
    if (kind == kBranchKind || kind.rfind("branch:", 0) == 0) return Block::Branch;
    if (kind == kCacheKind || kind.rfind("cache:", 0) == 0) return Block::Cache;  // card 44B
    return Block::Subnet;
}
bool isForEachNode(const Node& n) { return blockOf(n.kind) == Block::ForEach; }
bool isBranchNode(const Node& n) { return blockOf(n.kind) == Block::Branch; }

const char* blockWord(Block b)
{
    switch (b) {
    case Block::Loop: return kLoopKind;
    case Block::ForEach: return kForEachKind;
    case Block::Branch: return kBranchKind;
    case Block::Cache: return kCacheKind;
    case Block::Subnet: break;
    }
    return kSubnetKind;
}

std::optional<Block> readBlock(const std::string& text)
{
    const std::string t = lowerTrim(text);
    if (t == "subnet" || t == "plain" || t.empty()) return Block::Subnet;
    if (t == "loop" || t == "feedback" || t == "repeat") return Block::Loop;
    if (t == "foreach" || t == "for each" || t == "for-each" || t == "for_each" || t == "each") return Block::ForEach;
    if (t == "branch" || t == "if" || t == "switch") return Block::Branch;
    if (t == "cache" || t == "cache to disk" || t == "disk cache" || t == "file cache") return Block::Cache;  // card 44B
    return std::nullopt;
}

NodeKind blockKind(const std::string& key, const SubnetPorts& p, Block b)
{
    switch (b) {
    case Block::Loop: return loopKind(key, p);
    case Block::ForEach: return forEachKind(key, p);
    case Block::Branch: return branchKind(key, p);
    case Block::Cache: return cacheKind(key, p);
    case Block::Subnet: break;
    }
    return subnetKind(key, p);
}

bool blocks::mustStop(RunArgs& a, const std::string& what, double fraction, std::string& error)
{
    if (a.ctx.progress && !a.ctx.progress(what, std::clamp(fraction, 0.0, 1.0))) {
        error = tr("Stopped.");
        return true;
    }
    if (a.ctx.cancel && a.ctx.cancel->load()) {
        error = tr("Stopped.");
        return true;
    }
    if (std::chrono::steady_clock::now() > a.ctx.deadline) {
        error = tr("Stopped: it ran longer than one node may (%1 s, the node limits).", std::to_string(int(runLimits().seconds)));
        return true;
    }
    return false;
}

blocks::IterationWatch::IterationWatch(RunArgs& a, const std::string& word) : m_a(a), m_word(word)
{
    const std::string show = a.node.prop(kSubnetShowProp);
    if (!show.empty()) {
        char* end = nullptr;
        const long long v = std::strtoll(show.c_str(), &end, 10);
        if (end && end != show.c_str()) m_show = v;
    }
}

void blocks::IterationWatch::after(long long it, const Graph& inner)
{
    bool failedNow = false;
    for (const Node& n : inner.nodes()) {
        const NodeState* s = inner.state(n.id);
        if (!s) continue;
        if (auto& seen = m_seen[n.id]; s->revision != seen) {  // computed this iteration: its time counts
            seen = s->revision;
            m_ms[n.id] += s->ms;
            m_runs[n.id] += s->runs;
        }
        if (s->error.empty()) continue;
        failedNow = true;
        const std::string line = tr("Inside, %1: %2", nodeTitle(inner, n), s->error);
        if (m_said.size() < 20 && std::find(m_said.begin(), m_said.end(), line) == m_said.end()) {
            m_said.push_back(line);
            m_a.warnings.push_back(m_word == "Piece" ? tr("Piece %1: %2", int(it), line) : tr("Iteration %1: %2", int(it), line));
        }
    }
    const bool firstFail = failedNow && m_failedAt < 0;
    if (firstFail) m_failedAt = it;
    if (it == m_show) m_shown = true;
    if (it == m_show || (firstFail && m_show < 0)) {
        m_kept.emplace(inner);
        if (failedNow)  // the problems list goes to the node; its error says which iteration
            for (const Node& n : m_kept->nodes())
                if (NodeState* s = m_kept->state(n.id); s && !s->error.empty())
                    s->error = m_word == "Piece" ? tr("Piece %1: %2", int(it), s->error) : tr("Iteration %1: %2", int(it), s->error);
    }
}

void blocks::IterationWatch::keep(Graph&& last)
{
    if (m_show >= 0 && !m_shown)
        m_a.warnings.push_back(tr("subnet.show asks for iteration %1, which was not computed: the inside shown is the last one.", std::to_string(m_show)));
    if (!m_a.inner) return;
    Graph g = m_kept ? std::move(*m_kept) : std::move(last);
    for (const Node& n : g.nodes())
        if (NodeState* s = g.state(n.id)) {
            if (const auto it = m_ms.find(n.id); it != m_ms.end()) s->ms = it->second;
            if (const auto it = m_runs.find(n.id); it != m_runs.end()) s->runs = it->second;
        }
    *m_a.inner = std::make_shared<const Graph>(std::move(g));
}

namespace {

// ---- For Each
bool runForEach(RunArgs& a, std::string& error, const NodeKind& self, Graph inner, const SubnetPorts& ports)
{
    if (a.ctx.depth >= kDeepest) {
        error = tr("Subnets inside subnets go deeper than %1: does a saved node hold itself?", kDeepest);
        return false;
    }
    const Tree none = Tree::list({});
    const Tree& piecesIn = a.inTrees && !a.inTrees->empty() ? (*a.inTrees)[0] : none;
    const std::string by = a.inTrees && a.inTrees->size() > 1 ? firstText((*a.inTrees)[1]) : std::string();
    std::vector<std::string> names;
    const std::vector<Tree> pieces = forEachPieces(piecesIn, by, error, &names);
    if (!error.empty()) return false;
    std::map<NodeId, Tree> ins;
    for (size_t i = 0; i < ports.inputs.size(); ++i) ins[ports.inputs[i].node] = a.inTrees && i + 2 < a.inTrees->size() ? (*a.inTrees)[i + 2] : Tree{};
    // Where a piece starts: Piece and Loop Index (what follows them computes again; the rest keeps the first piece's).
    std::vector<NodeId> starts;
    for (const Node& n : inner.nodes())
        if (n.kind == kLoopPiece || n.kind == kLoopIndex) starts.push_back(n.id);
    std::vector<Tree> collected(ports.outputs.size());
    EvalContext c = a.ctx;
    c.subnetInputs = &ins;
    c.depth = a.ctx.depth + 1;
    c.forEachCount = int(std::min<size_t>(pieces.size(), 2147483647u));
    blocks::IterationWatch watch(a, "Piece");
    const long long n = (long long)pieces.size();
    std::vector<std::string> pieceNames;
    for (long long it = 0; it < n; ++it) {
        c.loopIndex = int(std::min<long long>(it, 2147483647LL));
        c.forEachPiece = &pieces[size_t(it)];
        c.forEachName = it < (long long)names.size() ? &names[size_t(it)] : nullptr;
        if (it == 0) {
            inner.markAllDirty();
            if (a.previousInner) inner.adoptFrozen(*a.previousInner);
        } else
            for (NodeId s : starts) inner.markDirty(s);
        Evaluator ev(inner);
        while (ev.step(c))
            if (blocks::mustStop(a, self.name, (double(it) + ev.progress()) / double(n), error)) return false;
        if (blocks::mustStop(a, self.name, double(it + 1) / double(n), error)) return false;
        watch.after(it, inner);
        for (size_t o = 0; o < ports.outputs.size(); ++o) {
            Tree t = inner.node(ports.outputs[o].node) ? blocks::outputTree(inner, ports.outputs[o]) : Tree::list({});
            for (Branch& b : t.branches) {
                Path path{int(std::min<long long>(it, 2147483647LL))};
                path.insert(path.end(), b.path.begin(), b.path.end());
                collected[o].branches.push_back({std::move(path), std::move(b.items)});
            }
        }
    }
    if (n == 0) a.warnings.push_back(tr("There are no pieces: nothing was computed inside."));
    for (size_t o = 0; o < ports.outputs.size() && a.outTrees && o < a.outTrees->size(); ++o) {
        Tree t = std::move(collected[o]);
        if (t.branches.empty()) t = Tree::list({});
        (*a.outTrees)[o] = std::move(t);
    }
    if (a.outTrees && a.outTrees->size() > ports.outputs.size()) (*a.outTrees)[ports.outputs.size()] = Tree::list({Value::integer(n)});
    watch.keep(std::move(inner));
    return true;
}

// ---- Branch
// The nodes inside a Branch that are not computed for this condition: those only the other side of a Choose needs,
// and what follows only them.
std::unordered_set<NodeId> otherSide(const Graph& inner, bool condition)
{
    const char* const taken = condition ? "If True" : "If False";
    const char* const notTaken = condition ? "If False" : "If True";
    std::unordered_set<NodeId> needed;
    std::vector<NodeId> todo;
    auto walkBack = [&](std::unordered_set<NodeId>& into, std::vector<NodeId>& stack, bool chooseRule) {
        while (!stack.empty()) {
            const NodeId id = stack.back();
            stack.pop_back();
            const Node* n = inner.node(id);
            for (const Link& l : inner.linksIntoNode(id)) {
                if (chooseRule && n && n->kind == kBranchChoose && l.in != taken) continue;
                if (into.insert(l.from).second) stack.push_back(l.from);
            }
        }
    };
    for (const Node& n : inner.nodes())
        if (n.kind == kSubnetOutput && needed.insert(n.id).second) todo.push_back(n.id);
    walkBack(needed, todo, true);
    std::unordered_set<NodeId> other;
    for (const Node& n : inner.nodes())
        if (n.kind == kBranchChoose)
            for (const Link& l : inner.linksInto(n.id, notTaken))
                if (!needed.count(l.from) && other.insert(l.from).second) todo.push_back(l.from);
    // Upstream of the side not taken, all inputs (a Choose there follows its own condition: the same one).
    walkBack(other, todo, true);
    for (auto it = other.begin(); it != other.end();)
        it = needed.count(*it) ? other.erase(it) : std::next(it);
    // And whatever follows only them (a panel showing the side not taken).
    std::vector<NodeId> down(other.begin(), other.end());
    while (!down.empty()) {
        const NodeId id = down.back();
        down.pop_back();
        for (const Link& l : inner.links())
            if (l.from == id && !needed.count(l.to) && other.insert(l.to).second) down.push_back(l.to);
    }
    return other;
}

bool runBranch(RunArgs& a, std::string& error, const NodeKind& self, Graph inner, const SubnetPorts& ports)
{
    if (a.ctx.depth >= kDeepest) {
        error = tr("Subnets inside subnets go deeper than %1: does a saved node hold itself?", kDeepest);
        return false;
    }
    const bool condition = a.inTrees && !a.inTrees->empty() && truthOf((*a.inTrees)[0]);
    std::map<NodeId, Tree> ins;
    for (size_t i = 0; i < ports.inputs.size(); ++i) ins[ports.inputs[i].node] = a.inTrees && i + 1 < a.inTrees->size() ? (*a.inTrees)[i + 1] : Tree{};
    EvalContext c = a.ctx;
    c.subnetInputs = &ins;
    c.depth = a.ctx.depth + 1;
    c.branchCondition = condition ? 1 : 0;
    inner.markAllDirty();
    if (a.previousInner) inner.adoptFrozen(*a.previousInner);
    const std::string skipped = condition ? tr("Not computed: the Branch's Condition is true, this is the If False side.")
                                          : tr("Not computed: the Branch's Condition is false, this is the If True side.");
    for (NodeId id : otherSide(inner, condition))
        if (NodeState* s = inner.state(id)) {
            *s = NodeState{};
            s->dirty = false;
            s->notes = {skipped};
        }
    Evaluator ev(inner);
    while (ev.step(c))
        if (blocks::mustStop(a, self.name, ev.progress(), error)) return false;
    for (size_t o = 0; o < ports.outputs.size() && a.outTrees && o < a.outTrees->size(); ++o)
        if (inner.node(ports.outputs[o].node)) (*a.outTrees)[o] = blocks::outputTree(inner, ports.outputs[o]);
    for (const Node& n : inner.nodes())
        if (const NodeState* s = inner.state(n.id); s && !s->error.empty())
            a.warnings.push_back(tr("Inside, %1: %2", blocks::nodeTitle(inner, n), s->error));
    if (a.inner) *a.inner = std::make_shared<const Graph>(std::move(inner));
    return true;
}

template <class F>
NodeKind blockOfPorts(const std::string& key, const SubnetPorts& p, const char* name, F runner, const char* cantRead)
{
    NodeKind k = subnetKind(key, p);
    k.name = name;
    k.run = [runner, cantRead](RunArgs& a, std::string& error) {
        Graph inner;
        const std::string text = a.node.prop(kSubnetGraphProp);
        std::string why;
        if (!text.empty() && !readGraph(text, inner, &why)) {
            error = tr(cantRead, why);
            return false;
        }
        const NodeKind* self = findKind(a.node.kind);
        static const NodeKind none;
        return runner(a, error, self ? *self : none, std::move(inner), readSubnetPorts(a.node.prop(kSubnetPortsProp)));
    };
    return k;
}

NodeKind pieceKind()
{
    NodeKind k;
    k.key = kLoopPiece;
    k.name = "Piece";
    k.category = "Subnet";
    k.wholeTree = true;
    Port piece;
    piece.name = "Piece";
    piece.type = Type::Any;
    Port index;
    index.name = "Index";
    index.type = Type::Integer;
    Port count;
    count.name = "Count";
    count.type = Type::Integer;
    Port name;
    name.name = "Name";
    name.type = Type::Text;
    k.outputs = {piece, index, count, name};
    k.run = [](RunArgs& a, std::string&) {
        if (!a.outTrees || a.outTrees->size() < 4) return true;
        if (!a.ctx.forEachPiece) {
            a.warnings.push_back(tr("Piece gives the piece a For Each is computing: use it inside one."));
            return true;
        }
        (*a.outTrees)[0] = a.ctx.forEachPiece->branches.empty() ? Tree::list({}) : *a.ctx.forEachPiece;
        (*a.outTrees)[1] = Tree::list({Value::integer(std::max(0, a.ctx.loopIndex))});
        (*a.outTrees)[2] = Tree::list({Value::integer(a.ctx.forEachCount)});
        (*a.outTrees)[3] = Tree::list(a.ctx.forEachName && !a.ctx.forEachName->empty() ? Data{Value::text(*a.ctx.forEachName)} : Data{});
        return true;
    };
    return k;
}

NodeKind chooseKind()
{
    NodeKind k;
    k.key = kBranchChoose;
    k.name = "Choose";
    k.category = "Subnet";
    k.wholeTree = true;
    k.inputs = {wholePort("If True", Type::Any), wholePort("If False", Type::Any)};
    Port v;
    v.name = "Value";
    v.type = Type::Any;
    k.outputs = {v};
    k.run = [](RunArgs& a, std::string&) {
        if (!a.inTrees || a.inTrees->size() < 2 || !a.outTrees || a.outTrees->empty()) return true;
        int c = a.ctx.branchCondition;
        if (c < 0) {
            a.warnings.push_back(tr("Choose passes one side on by its Branch's Condition: outside a Branch it passes If True on."));
            c = 1;
        }
        const Tree& t = (*a.inTrees)[c ? 0 : 1];
        (*a.outTrees)[0] = t.branches.empty() ? Tree::list({}) : t;
        return true;
    };
    return k;
}

[[maybe_unused]] const bool kBlockKindsAdded = [] {
    addKindSource([] { return std::vector<NodeKind>{forEachKind(kForEachKind, {}), branchKind(kBranchKind, {}), pieceKind(), chooseKind()}; });
    registerKindMaker("foreach:", [](const Node& n) -> std::optional<NodeKind> { return forEachKind(n.kind, readSubnetPorts(n.prop(kSubnetPortsProp))); });
    registerKindMaker("branch:", [](const Node& n) -> std::optional<NodeKind> { return branchKind(n.kind, readSubnetPorts(n.prop(kSubnetPortsProp))); });
    addKindDescription(kForEachKind, QT_TRANSLATE_NOOP("DNURBS", "Computes the graph inside once for each piece of Pieces and gathers each output, a branch {i} per piece. By: item (each value), branch (each list), connected (each connected piece of a mesh, SubD or polysurface), group (each point or face group of a geometry) or count (Pieces is a number N: N times). Inside, Piece gives the piece, its index and how many there are."));
    addKindDescription(kBranchKind, QT_TRANSLATE_NOOP("DNURBS", "Computes only one side of the graph inside: each Choose inside passes on its If True or its If False by Condition, and the nodes only the other side needs are not run."));
    addKindDescription(kLoopPiece, QT_TRANSLATE_NOOP("DNURBS", "Inside a For Each: the piece being computed, its index (0, 1, 2 ...), how many pieces there are, and the group's name (By group)."));
    addKindDescription(kBranchChoose, QT_TRANSLATE_NOOP("DNURBS", "Inside a Branch: passes If True on when the Branch's Condition is true, else If False; only the side passed on is computed."));
    return true;
}();

}  // namespace

NodeKind forEachKind(const std::string& key, const SubnetPorts& p)
{
    NodeKind k = blockOfPorts(key, p, "For Each", runForEach, QT_TRANSLATE_NOOP("DNURBS", "The For Each's inside cannot be read: %1"));
    k.inputs.insert(k.inputs.begin(), {wholePort(kForEachPieces, Type::Any), wholePort(kForEachBy, Type::Text, {Value::text("item")})});
    Port count;
    count.name = kForEachCount;
    count.type = Type::Integer;
    k.outputs.push_back(count);
    return k;
}

NodeKind branchKind(const std::string& key, const SubnetPorts& p)
{
    NodeKind k = blockOfPorts(key, p, "Branch", runBranch, QT_TRANSLATE_NOOP("DNURBS", "The Branch's inside cannot be read: %1"));
    k.inputs.insert(k.inputs.begin(), wholePort(kBranchCondition, Type::Boolean, {Value::boolean(false)}));
    return k;
}

}  // namespace dn::nodes
