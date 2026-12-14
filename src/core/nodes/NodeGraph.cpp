// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/nodes/NodeGraph.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <queue>
#include <unordered_set>

#include "core/Document.h"
#include "core/Tr.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ModelRefs.h"  // card 37A
#include "core/nodes/Subnet.h"     // card 44F: a saved node's version

namespace dn::nodes {

bool needsMainThread(const NodeKind& k) { return k.mainThread || k.readsModel || k.category == "Command"; }

namespace {
std::uint64_t newStamp()
{
    static std::atomic<std::uint64_t> stamp{0};
    return ++stamp;
}
}  // namespace

void Graph::dataChanged() { m_dataRevision = newStamp(); }

void Graph::valueChanged(NodeId id)
{
    // Card NODEDRAG: a value is not the graph's shape (its nodes, kinds and links): the order and the canvas's index stay.
    ++m_revision;
    if (m_touched.size() < 64) m_touched.push_back(id);  // more than that: the editor lays everything out again
}

void Graph::changed()
{
    ++m_revision;
    m_shape = newStamp();
}

void Graph::indexNodes()
{
    m_nodeAt.clear();
    for (size_t i = 0; i < m_nodes.size(); ++i) m_nodeAt[m_nodes[i].id] = i;
}

void Graph::indexLinks()
{
    m_linksTo.clear();
    m_linksFrom.clear();
    for (size_t i = 0; i < m_links.size(); ++i) indexLink(i);
}

void Graph::indexLink(size_t i)
{
    m_linksTo[m_links[i].to].push_back(i);
    m_linksFrom[m_links[i].from].push_back(i);
}

void Graph::renamePort(NodeId id, bool output, const std::string& from, const std::string& to)
{
    if (from == to) return;
    for (Link& l : m_links) {
        if (output && l.from == id && l.out == from) l.out = to;
        if (!output && l.to == id && l.in == from) l.in = to;
    }
    for (Node& n : m_nodes)
        if (n.id == id) {
            auto& mods = output ? n.outputMods : n.inputMods;
            if (const auto it = mods.find(from); it != mods.end()) {
                const unsigned m = it->second;
                mods.erase(it);
                mods[to] = m;
            }
            if (!output)
                if (const auto it = n.values.find(from); it != n.values.end()) {
                    Data d = std::move(it->second);
                    n.values.erase(it);
                    n.values[to] = std::move(d);
                }
        }
    changed();
}

void Graph::kindChanged(NodeId id)
{
    const NodeKind* k = kindOf(id);
    if (!k) return;
    for (Node& n : m_nodes)
        if (n.id == id) {
            for (auto it = n.values.begin(); it != n.values.end();) it = k->input(it->first) ? std::next(it) : n.values.erase(it);
            for (auto it = n.inputMods.begin(); it != n.inputMods.end();) it = k->input(it->first) ? std::next(it) : n.inputMods.erase(it);
            for (auto it = n.outputMods.begin(); it != n.outputMods.end();) it = k->output(it->first) ? std::next(it) : n.outputMods.erase(it);
        }
    m_links.erase(std::remove_if(m_links.begin(), m_links.end(),
                                 [&](const Link& l) { return (l.to == id && !k->input(l.in)) || (l.from == id && !k->output(l.out)); }),
                  m_links.end());
    indexLinks();
    m_states[id] = NodeState{};
    dataChanged();  // card NODEDRAG: a result computed for the node it replaces is not this one's (passes take the data stamp)
    m_states[id].dirtiedAt = m_states[id].createdAt = m_dataRevision;
    changed();
    markDirty(id);
}

NodeId Graph::add(const std::string& kind, double x, double y)
{
    if (!findKind(kind)) return 0;
    Node n;
    n.kind = kind;
    n.x = x;
    n.y = y;
    if (kind.rfind("user:", 0) == 0)  // card 44F: a saved node remembers the version it was made with
        if (const int v = assetVersion(kind)) n.props[kAssetVersionProp] = std::to_string(v);
    return insert(std::move(n));
}

NodeId Graph::insert(Node node)
{
    ensureKind(node);  // a kind made from the node's own settings (a script node's ports)
    if (!node.id || this->node(node.id)) node.id = m_nextId;
    m_nextId = std::max(m_nextId, node.id + 1);
    const NodeId id = node.id;
    m_nodes.push_back(std::move(node));
    m_nodeAt[id] = m_nodes.size() - 1;
    m_states[id] = NodeState{};
    dataChanged();  // card NODEDRAG: a result computed for the node it replaces is not this one's (passes take the data stamp)
    m_states[id].dirtiedAt = m_states[id].createdAt = m_dataRevision;
    changed();
    dataChanged();
    return id;
}

bool Graph::remove(NodeId id)
{
    const auto it = std::find_if(m_nodes.begin(), m_nodes.end(), [&](const Node& n) { return n.id == id; });
    if (it == m_nodes.end()) return false;
    // What it fed loses that input.
    std::set<NodeId> fed;
    if (const auto out = m_linksFrom.find(id); out != m_linksFrom.end())
        for (size_t i : out->second) fed.insert(m_links[i].to);
    for (NodeId f : fed) markDirty(f);
    m_links.erase(std::remove_if(m_links.begin(), m_links.end(), [&](const Link& l) { return l.from == id || l.to == id; }),
                  m_links.end());
    indexLinks();
    for (Group& g : m_groups) g.members.erase(std::remove(g.members.begin(), g.members.end(), id), g.members.end());
    m_groups.erase(std::remove_if(m_groups.begin(), m_groups.end(), [](const Group& g) { return g.members.empty(); }), m_groups.end());
    m_nodes.erase(it);
    indexNodes();
    m_states.erase(id);
    modelSeen.erase(id);
    changed();
    dataChanged();
    return true;
}

const Node* Graph::node(NodeId id) const
{
    const auto it = m_nodeAt.find(id);
    return it == m_nodeAt.end() ? nullptr : &m_nodes[it->second];
}

const NodeKind* Graph::kindOf(NodeId id) const
{
    const Node* n = node(id);
    return n ? findKind(n->kind) : nullptr;
}

void Graph::move(NodeId id, double x, double y)
{
    for (Node& n : m_nodes)
        if (n.id == id && (n.x != x || n.y != y)) {
            n.x = x;
            n.y = y;
            changed();
        }
}

bool Graph::setPreview(NodeId id, bool on)
{
    for (Node& n : m_nodes)
        if (n.id == id) {
            if (n.preview != on) n.preview = on, changed();
            return true;
        }
    return false;
}

bool Graph::setBypass(NodeId id, bool on)
{
    for (Node& n : m_nodes)
        if (n.id == id) {
            if (n.bypass != on) {
                n.bypass = on;
                changed();
                markDirty(id);
            }
            return true;
        }
    return false;
}

bool Graph::setFrozen(NodeId id, bool on)
{
    for (Node& n : m_nodes)
        if (n.id == id) {
            if (n.frozen != on) {
                n.frozen = on;
                changed();
                if (!on) markDirty(id);  // card 40L: thawed, it and what follows it compute from what it is given now
            }
            return true;
        }
    return false;
}

bool Graph::setCollapsed(NodeId id, bool on)
{
    for (Node& n : m_nodes)
        if (n.id == id) {
            if (n.collapsed != on) n.collapsed = on, changed();
            return true;
        }
    return false;
}

std::vector<Tree> Graph::bypassOutputs(NodeId id) const
{
    const NodeKind* k = kindOf(id);
    if (!k) return {};
    std::vector<Tree> out(k->outputs.size());
    for (size_t o = 0; o < k->outputs.size(); ++o) {
        const Type want = k->outputs[o].type;
        for (const Port& p : k->inputs) {
            if (!(p.type == want || p.type == Type::Any || want == Type::Any)) continue;
            // Branch by branch, so a bypassed node keeps the tree it was given (batch 22 cards B and C).
            for (const Branch& b : inputTree(id, p.name).branches) {
                Data& items = out[o].at(b.path);
                for (const Value& v : b.items)
                    if (const auto c = convert(v, want)) items.push_back(*c);
            }
            break;  // the first input of a matching type, even when empty
        }
    }
    return out;
}

bool Graph::setValue(NodeId id, const std::string& input, Data value)
{
    const NodeKind* k = kindOf(id);
    if (!k || !k->input(input)) return false;
    if (const auto at = m_nodeAt.find(id); at != m_nodeAt.end()) m_nodes[at->second].values[input] = std::move(value);
    valueChanged(id);
    markDirty(id);
    // Batch 24 card L: a kind whose inputs follow this value (Evaluate) becomes the kind it should now be.
    if (k->reshape)
        if (const Node* n = node(id)) {
            Node probe = *n;
            probe.kind = k->reshape(*n);
            if (!probe.kind.empty() && probe.kind != n->kind && ensureKind(probe)) changeKind(id, probe.kind);
        }
    return true;
}

bool Graph::resetValue(NodeId id, const std::string& input)
{
    for (Node& n : m_nodes)
        if (n.id == id && n.values.erase(input)) {
            valueChanged(id);
            markDirty(id);
            return true;
        }
    return false;
}

bool Graph::setProp(NodeId id, const std::string& key, const std::string& value, bool recompute)
{
    for (Node& n : m_nodes)
        if (n.id == id) {
            const auto it = n.props.find(key);
            if (value.empty() ? it == n.props.end() : (it != n.props.end() && it->second == value)) return true;
            if (value.empty()) n.props.erase(it);
            else n.props[key] = value;
            changed();
            if (recompute) markDirty(id);
            return true;
        }
    return false;
}

bool Graph::changeKind(NodeId id, const std::string& kind)
{
    const NodeKind* k = findKind(kind);
    Node* n = nullptr;
    for (Node& x : m_nodes)
        if (x.id == id) n = &x;
    if (!k || !n) return false;
    if (n->kind == kind) return true;
    markDirty(id);
    n->kind = kind;
    for (auto it = n->values.begin(); it != n->values.end();)
        it = k->input(it->first) ? std::next(it) : n->values.erase(it);
    m_links.erase(std::remove_if(m_links.begin(), m_links.end(),
                                 [&](const Link& l) { return (l.to == id && !k->input(l.in)) || (l.from == id && !k->output(l.out)); }),
                  m_links.end());
    indexLinks();
    m_states[id] = NodeState{};
    dataChanged();  // card NODEDRAG: a result computed for the node it replaces is not this one's (passes take the data stamp)
    m_states[id].dirtiedAt = m_states[id].createdAt = m_dataRevision;
    changed();
    return true;
}

bool Graph::setRefs(NodeId id, std::vector<std::string> uuids)
{
    for (Node& n : m_nodes)
        if (n.id == id) {
            n.refs = std::move(uuids);
            modelSeen.erase(id);
            changed();
            markDirty(id);
            return true;
        }
    return false;
}

Data Graph::inputData(NodeId id, const std::string& input) const
{
    const std::vector<Link> wires = linksInto(id, input);
    if (wires.size() > 1) return inputTree(id, input).flatten();
    if (!wires.empty()) {
        const Link* l = &wires.front();
        const NodeKind* from = kindOf(l->from);
        const NodeState* s = state(l->from);
        const int o = from ? from->outputIndex(l->out) : -1;
        if (s && o >= 0 && size_t(o) < s->outputs.size()) return s->outputs[size_t(o)];
        return {};
    }
    const Node* n = node(id);
    if (!n) return {};
    if (const auto it = n->values.find(input); it != n->values.end()) return it->second;
    const NodeKind* k = findKind(n->kind);
    const Port* p = k ? k->input(input) : nullptr;
    return p ? p->defaults : Data{};
}

Tree Graph::inputTree(NodeId id, const std::string& input) const
{
    const std::vector<Link> wires = linksInto(id, input);
    auto treeOf = [this](const Link& l) {
        const NodeKind* from = kindOf(l.from);
        const NodeState* s = state(l.from);
        const int o = from ? from->outputIndex(l.out) : -1;
        if (s && o >= 0 && size_t(o) < s->trees.size()) return s->trees[size_t(o)];
        if (s && o >= 0 && size_t(o) < s->outputs.size()) return Tree::list(s->outputs[size_t(o)]);
        return Tree::list({});
    };
    if (wires.size() == 1) return treeOf(wires.front());
    if (wires.empty()) return Tree::list(inputData(id, input));
    // Card 38A: several links, in wiring order.
    std::vector<Tree> trees;
    bool lists = true;
    for (const Link& l : wires) {
        trees.push_back(treeOf(l));
        lists = lists && trees.back().branches.size() <= 1;
    }
    Tree out;
    if (lists) {
        Branch joined;
        for (const Tree& t : trees)
            for (const Branch& b : t.branches) {
                if (joined.path.empty()) joined.path = b.path;
                joined.items.insert(joined.items.end(), b.items.begin(), b.items.end());
            }
        if (joined.path.empty()) joined.path = {0};
        out.branches.push_back(std::move(joined));
        return out;
    }
    for (size_t w = 0; w < trees.size(); ++w)
        for (Branch& b : trees[w].branches) {
            Path p{int(w)};
            p.insert(p.end(), b.path.begin(), b.path.end());
            out.branches.push_back({std::move(p), std::move(b.items)});
        }
    return out;
}

bool Graph::setModifiers(NodeId id, bool output, const std::string& port, unsigned mods)
{
    const NodeKind* k = kindOf(id);
    if (!k || !(output ? k->output(port) : k->input(port))) return false;
    mods &= kAllModifiers;
    // N-B: Flatten and Graft together are kept (flatten, then graft: every item in a branch {0;i}).
    for (Node& n : m_nodes)
        if (n.id == id) {
            auto& m = output ? n.outputMods : n.inputMods;
            const auto it = m.find(port);
            if ((it == m.end() ? 0u : it->second) == mods) return true;
            if (mods) m[port] = mods;
            else m.erase(port);
        }
    changed();
    markDirty(id);
    return true;
}

unsigned Graph::modifiers(NodeId id, bool output, const std::string& port) const
{
    const Node* n = node(id);
    if (!n) return 0;
    const auto& m = output ? n->outputMods : n->inputMods;
    const auto it = m.find(port);
    return it == m.end() ? 0u : it->second;
}

bool Graph::setSize(NodeId id, double w, double h)
{
    for (Node& n : m_nodes)
        if (n.id == id) {
            if (n.w != w || n.h != h) n.w = w, n.h = h, changed();
            return true;
        }
    return false;
}

std::optional<Link> Graph::linkInto(NodeId to, const std::string& in) const
{
    if (const auto it = m_linksTo.find(to); it != m_linksTo.end())
        for (size_t i : it->second)
            if (m_links[i].in == in) return m_links[i];
    return std::nullopt;
}

std::vector<Link> Graph::linksInto(NodeId to, const std::string& in) const
{
    std::vector<Link> out;
    if (const auto it = m_linksTo.find(to); it != m_linksTo.end())
        for (size_t i : it->second)
            if (m_links[i].in == in) out.push_back(m_links[i]);
    return out;
}

std::vector<Link> Graph::linksIntoNode(NodeId to) const
{
    std::vector<Link> out;
    if (const auto it = m_linksTo.find(to); it != m_linksTo.end())
        for (size_t i : it->second) out.push_back(m_links[i]);
    return out;
}

bool Graph::reorderLinks(NodeId to, const std::string& in, const std::vector<Link>& order)
{
    const std::vector<Link> now = linksInto(to, in);
    if (order.size() != now.size()) return false;
    for (const Link& l : order)
        if (l.to != to || l.in != in || std::count(order.begin(), order.end(), l) != 1 || std::find(now.begin(), now.end(), l) == now.end())
            return false;
    if (order == now) return true;
    // In place: the input's links keep their slots in the list, each slot now holding the next of `order`.
    size_t k = 0;
    for (Link& l : m_links)
        if (l.to == to && l.in == in) l = order[k++];
    indexLinks();  // the same places, maybe from other nodes now
    changed();
    markDirty(to);
    return true;
}

bool Graph::wouldCycle(NodeId from, NodeId to) const
{
    // A link from -> to makes a cycle when `from` is already downstream of `to` (or is it).
    return downstream(to).count(from) != 0;
}

bool Graph::connect(NodeId from, const std::string& out, NodeId to, const std::string& in, std::string* why)
{
    const NodeKind* fk = kindOf(from);
    const NodeKind* tk = kindOf(to);
    if (!fk || !tk) {
        if (why) *why = tr("There is no such node.");
        return false;
    }
    if (!fk->output(out) || !tk->input(in)) {
        if (why) *why = tr("There is no such port.");
        return false;
    }
    if (from == to || wouldCycle(from, to)) {
        if (why) *why = tr("This link would make a loop: a node cannot take its own result.");
        return false;
    }
    const Link link{from, out, to, in};
    const std::vector<Link> old = linksInto(to, in);
    if (old.size() == 1 && old.front() == link) return true;
    if (!old.empty()) {
        m_links.erase(std::remove_if(m_links.begin(), m_links.end(), [&](const Link& l) { return l.to == to && l.in == in; }), m_links.end());
        indexLinks();
    }
    m_links.push_back(link);
    indexLink(m_links.size() - 1);
    changed();
    markDirty(to);
    return true;
}

bool Graph::addLink(NodeId from, const std::string& out, NodeId to, const std::string& in, std::string* why)
{
    const Link link{from, out, to, in};
    const std::vector<Link> into = linksInto(to, in);
    if (std::find(into.begin(), into.end(), link) != into.end()) return true;
    if (into.empty()) return connect(from, out, to, in, why);
    const NodeKind* fk = kindOf(from);
    const NodeKind* tk = kindOf(to);
    if (!fk || !tk) {
        if (why) *why = tr("There is no such node.");
        return false;
    }
    if (!fk->output(out) || !tk->input(in)) {
        if (why) *why = tr("There is no such port.");
        return false;
    }
    if (from == to || wouldCycle(from, to)) {
        if (why) *why = tr("This link would make a loop: a node cannot take its own result.");
        return false;
    }
    m_links.push_back(link);
    indexLink(m_links.size() - 1);
    changed();
    markDirty(to);
    return true;
}

void Graph::addLinks(const std::vector<Link>& links)
{
    const size_t before = m_links.size();
    std::vector<NodeId> fed;
    for (const Link& link : links) {
        // What addLink (and connect, for an input's first link) refuses, but the loop.
        const NodeKind* fk = kindOf(link.from);
        const NodeKind* tk = kindOf(link.to);
        if (!fk || !tk || !fk->output(link.out) || !tk->input(link.in) || link.from == link.to) continue;
        const std::vector<Link> into = linksInto(link.to, link.in);
        if (std::find(into.begin(), into.end(), link) != into.end()) continue;
        m_links.push_back(link);
        indexLink(m_links.size() - 1);
        fed.push_back(link.to);
    }
    if (m_links.size() == before) return;
    if (order().size() != m_nodes.size()) {
        // A loop: back to the links there were, then each added with addLink's own check (those closing a loop refused).
        m_links.resize(before);
        indexLinks();
        for (const Link& link : links) addLink(link.from, link.out, link.to, link.in);
        return;
    }
    changed();
    markDirtyAll(fed);
}

bool Graph::disconnect(NodeId to, const std::string& in)
{
    const size_t before = m_links.size();
    m_links.erase(std::remove_if(m_links.begin(), m_links.end(), [&](const Link& l) { return l.to == to && l.in == in; }), m_links.end());
    if (m_links.size() == before) return false;
    indexLinks();
    changed();
    markDirty(to);
    return true;
}

bool Graph::disconnect(const Link& link)
{
    const auto it = std::find(m_links.begin(), m_links.end(), link);
    if (it == m_links.end()) return false;
    m_links.erase(it);
    indexLinks();
    changed();
    markDirty(link.to);
    return true;
}

int Graph::addGroup(const std::string& name, std::vector<NodeId> members)
{
    members.erase(std::remove_if(members.begin(), members.end(), [&](NodeId id) { return !node(id); }), members.end());
    if (members.empty()) return 0;
    Group g;
    g.id = m_nextGroup++;
    g.name = name;
    g.members = std::move(members);
    m_groups.push_back(std::move(g));
    changed();
    return m_groups.back().id;
}

bool Graph::removeGroup(int id)
{
    const auto it = std::find_if(m_groups.begin(), m_groups.end(), [&](const Group& g) { return g.id == id; });
    if (it == m_groups.end()) return false;
    m_groups.erase(it);
    changed();
    return true;
}

bool Graph::renameGroup(int id, const std::string& name)
{
    for (Group& g : m_groups)
        if (g.id == id) {
            g.name = name;
            changed();
            return true;
        }
    return false;
}

bool Graph::setGroupLook(int id, const std::string& name, const std::string& note, unsigned colour, double titleSize)
{
    for (Group& g : m_groups)
        if (g.id == id) {
            g.name = name;
            g.note = note;
            g.colour = colour & 0xffffffu;
            g.titleSize = std::max(0.0, titleSize);
            changed();
            return true;
        }
    return false;
}

bool Graph::setGroupMembers(int id, std::vector<NodeId> members)
{
    members.erase(std::remove_if(members.begin(), members.end(), [&](NodeId n) { return !node(n); }), members.end());
    if (members.empty()) return removeGroup(id);
    for (Group& g : m_groups)
        if (g.id == id) {
            g.members = std::move(members);
            changed();
            return true;
        }
    return false;
}

std::vector<NodeId> Graph::order() const
{
    // Kahn's algorithm, keeping the nodes' own order among those ready together (so it is the same every time): sweeps
    // through the nodes in their order, each taking every node whose inputs are all taken, until a sweep takes none.
    // Card 40F: the same order in O((N + E) log N). A node that becomes ready in sweep s while the sweep is at node i is
    // taken later in that sweep when it comes after i, else in sweep s + 1: so nodes are taken by (sweep, place).
    const size_t n = m_nodes.size();
    std::vector<int> waiting(n, 0);
    for (const Link& l : m_links) {
        const auto from = m_nodeAt.find(l.from), to = m_nodeAt.find(l.to);
        if (from != m_nodeAt.end() && to != m_nodeAt.end()) ++waiting[to->second];
    }
    using Turn = std::pair<size_t, size_t>;  // (sweep, place in m_nodes)
    std::priority_queue<Turn, std::vector<Turn>, std::greater<Turn>> ready;
    for (size_t i = 0; i < n; ++i)
        if (waiting[i] == 0) ready.push({0, i});
    std::vector<NodeId> out;
    out.reserve(n);
    while (!ready.empty()) {
        const auto [sweep, i] = ready.top();
        ready.pop();
        out.push_back(m_nodes[i].id);
        const auto links = m_linksFrom.find(m_nodes[i].id);
        if (links == m_linksFrom.end()) continue;
        for (size_t li : links->second) {
            const auto to = m_nodeAt.find(m_links[li].to);
            if (to == m_nodeAt.end()) continue;
            if (--waiting[to->second] == 0) ready.push({to->second > i ? sweep : sweep + 1, to->second});
        }
    }
    return out;  // a cycle (never made by connect) would leave its nodes out
}

std::set<NodeId> Graph::downstream(NodeId id) const
{
    std::set<NodeId> seen{id};
    std::deque<NodeId> todo{id};
    while (!todo.empty()) {
        const NodeId n = todo.front();
        todo.pop_front();
        if (const auto it = m_linksFrom.find(n); it != m_linksFrom.end())
            for (size_t i : it->second)
                if (seen.insert(m_links[i].to).second) todo.push_back(m_links[i].to);
    }
    return seen;
}

void Graph::markDirty(NodeId id) { markDirtyAll({id}); }

void Graph::markDirtyAll(const std::vector<NodeId>& ids)
{
    // Batch 24 card N: a Data Dam holds the change back: it is marked, the nodes after it are not (until it is released,
    // which marks the dam itself and so everything after it). Card 40F: several nodes in one walk (a file's links),
    // marking what marking each in turn marks.
    // Card NODEDRAG: the marked nodes take the graph's new data stamp, so a result computed before it is known as stale.
    dataChanged();
    const std::uint64_t stamp = m_dataRevision;
    const std::unordered_set<NodeId> starts(ids.begin(), ids.end());
    std::unordered_set<NodeId> seen(starts);
    std::vector<NodeId> todo(starts.begin(), starts.end());
    while (!todo.empty()) {
        const NodeId n = todo.back();
        todo.pop_back();
        if (auto it = m_states.find(n); it != m_states.end()) it->second.dirty = true, it->second.dirtiedAt = stamp;
        if (!starts.count(n))
            if (const Node* nd = node(n); nd && (nd->kind == "input.dam" || nd->frozen)) continue;  // card 40L: a frozen node too
        if (const auto it = m_linksFrom.find(n); it != m_linksFrom.end())
            for (size_t i : it->second)
                if (seen.insert(m_links[i].to).second) todo.push_back(m_links[i].to);
    }
    for (auto& [n, s] : m_states) s.stopped = false;
}

void Graph::markAllDirty()
{
    dataChanged();
    for (auto& [n, s] : m_states) s.dirty = true, s.stopped = false, s.dirtiedAt = m_dataRevision;
}

void Graph::modelChanged(const Document& model)
{
    for (const Node& n : m_nodes) {
        const NodeKind* k = findKind(n.kind);
        if (!k || !k->readsModel) continue;
        std::vector<const ON_Geometry*> now;
        // Card 37A: a Pick from Model node's objects (picked, or by name / layer: core/nodes/ModelRefs.h).
        if (n.kind == kPickKind) now = refsFingerprint(n, model);
        else if (n.refs.empty()) {
            // Batch 24 card N: a node that queries the model (its layers, objects, blocks, styles ...) holds no picked
            // objects; it computes again when anything it may read changed: a fingerprint of the model in the same list.
            auto mark = [&now](std::uintptr_t v) { now.push_back(reinterpret_cast<const ON_Geometry*>(v)); };
            for (const Object& o : model.objects()) {
                now.push_back(o.geometry.get());
                mark(std::uintptr_t(o.layer) * 2654435761u ^ unsigned(o.color) ^ (o.hidden ? 1u : 0u) ^ std::hash<std::string>{}(o.name));
            }
            mark(model.layers().size());
            for (const Layer& l : model.layers()) mark(unsigned(l.color) ^ (l.visible ? 2u : 0u) ^ (l.locked ? 4u : 0u) ^ std::hash<std::string>{}(l.name));
            mark(model.blocksVersion());
            mark(model.linetypes().size());
            mark(model.hatchPatterns().size());
            mark(model.dimStyles().size());
            mark(model.namedViews().size());
            mark(std::uintptr_t(model.units()));
            // Card 64A: the document's texts too (the scores ReadMusic keeps, DNURBS.Music, read by Read Music's Name).
            for (const auto& [key, text] : model.named().documentText) mark(std::hash<std::string>{}(key) * 31u ^ std::hash<std::string>{}(text));
        }
        if (n.kind != kPickKind)
            for (const std::string& u : n.refs) {
                const ON_UUID id = ON_UuidFromString(u.c_str());
                const Object* o = ON_UuidIsNil(id) ? nullptr : model.findUuid(id);
                now.push_back(o ? o->geometry.get() : nullptr);
            }
        const auto it = modelSeen.find(n.id);
        if (it == modelSeen.end() || it->second != now) {
            // A query seen the first time computes again too (it may have run before this model was looked at).
            const bool query = n.kind != kPickKind ? n.refs.empty() : refsByQuery(n);
            modelSeen[n.id] = now;
            if (it != modelSeen.end() || query) markDirty(n.id);
        }
    }
}

const NodeState* Graph::state(NodeId id) const
{
    const auto it = m_states.find(id);
    return it == m_states.end() ? nullptr : &it->second;
}

NodeState* Graph::state(NodeId id)
{
    const auto it = m_states.find(id);
    return it == m_states.end() ? nullptr : &it->second;
}

bool Graph::anyDirty() const
{
    for (const auto& [n, s] : m_states)
        if (s.dirty) return true;
    return false;
}

std::vector<std::shared_ptr<const ON_Geometry>> Graph::geometryOf(NodeId id) const
{
    std::vector<std::shared_ptr<const ON_Geometry>> out;
    const NodeState* s = state(id);
    if (!s) return out;
    const NodeKind* k = kindOf(id);
    for (size_t o = 0; o < s->outputs.size(); ++o) {
        if (k && o < k->outputs.size() && k->outputs[o].aside) continue;  // card 39P
        for (const Value& v : s->outputs[o]) {
            // Geometry of no known type (a physics goal, batch 23) is neither drawn nor baked.
            if (const auto* g = v.asGeometry(); g && *g) {
                if ((*g)->ObjectType() != ON::unknown_object_type) out.push_back(*g);
            }
            else if (const auto* p = v.asPoint()) out.push_back(std::make_shared<ON_Point>(*p));
        }
    }
    return out;
}

namespace {
// Card 41A: props that only change how the node is drawn in the editor (a watched port's card, card 40K; a wire's look,
// card 40M) do not decide its results: a node differing only in these keeps its result on undo / redo.
bool displayOnlyProp(const std::string& key) { return key.rfind("watch.", 0) == 0 || key.rfind("wire.", 0) == 0 || key == "title"; }  // card 77H: a node's own title

bool sameComputeProps(const std::map<std::string, std::string>& a, const std::map<std::string, std::string>& b)
{
    auto ia = a.begin(), ib = b.begin();
    for (;;) {
        while (ia != a.end() && displayOnlyProp(ia->first)) ++ia;
        while (ib != b.end() && displayOnlyProp(ib->first)) ++ib;
        if (ia == a.end() || ib == b.end()) return ia == a.end() && ib == b.end();
        if (ia->first != ib->first || ia->second != ib->second) return false;
        ++ia, ++ib;
    }
}

// What decides a node's results, apart from its upstream nodes' results.
bool sameInputs(const Graph& a, const Graph& b, const Node& na, const Node& nb)
{
    if (na.kind != nb.kind || na.refs != nb.refs || na.bypass != nb.bypass || na.frozen != nb.frozen || !sameComputeProps(na.props, nb.props) || na.values.size() != nb.values.size()) return false;
    if (na.inputMods != nb.inputMods || na.outputMods != nb.outputMods) return false;
    for (const auto& [port, d] : na.values) {
        const auto it = nb.values.find(port);
        if (it == nb.values.end() || it->second.size() != d.size()) return false;
        for (size_t i = 0; i < d.size(); ++i)
            if (d[i].type() != it->second[i].type() || toText(d[i]) != toText(it->second[i])) return false;
    }
    // Card 38A: in the same order too (an input's links join in wiring order).
    return a.linksIntoNode(na.id) == b.linksIntoNode(nb.id);
}
}  // namespace

void Graph::adoptStates(const Graph& from)
{
    std::set<NodeId> kept;
    for (NodeId id : order()) {
        const Node* mine = node(id);
        const Node* theirs = from.node(id);
        const NodeState* st = from.state(id);
        if (!mine || !theirs || !st) continue;
        // Card 40L: a frozen node in both keeps the result it was frozen with, whatever changed before it or on it (a
        // watch, its own values: it computes nothing while frozen); what follows it may then be kept too.
        if (mine->frozen && theirs->frozen && mine->kind == theirs->kind && st->revision > 0) {
            m_states[id] = *st;
            m_states[id].dirty = false;
            kept.insert(id);
            continue;
        }
        if (st->dirty || !sameInputs(*this, from, *mine, *theirs)) continue;
        bool upstreamKept = true;
        for (const Link& l : linksIntoNode(id))
            if (!kept.count(l.from)) upstreamKept = false;
        if (!upstreamKept) continue;
        m_states[id] = *st;
        if (const auto it = from.modelSeen.find(id); it != from.modelSeen.end()) modelSeen[id] = it->second;
        kept.insert(id);
    }
}

void Graph::adoptFrozen(const Graph& from)
{
    for (const Node& mine : m_nodes) {
        if (!mine.frozen) continue;
        const Node* theirs = from.node(mine.id);
        const NodeState* st = from.state(mine.id);
        if (!theirs || !theirs->frozen || theirs->kind != mine.kind || !st || st->revision == 0) continue;
        m_states[mine.id] = *st;
        m_states[mine.id].dirty = false;
    }
}

void Graph::clear()
{
    m_nodes.clear();
    m_links.clear();
    m_nodeAt.clear();
    m_linksTo.clear();
    m_linksFrom.clear();
    m_groups.clear();
    m_states.clear();
    modelSeen.clear();
    m_nextId = 1;
    m_nextGroup = 1;
    changed();
    dataChanged();
}

std::vector<std::pair<std::string, std::string>> portChoices(const Graph& g, NodeId id, const Port& p)
{
    if (p.choicesFrom) {
        const Port::InputText read = [&g, id](const std::string& input) {
            std::string t;
            for (const Value& v : g.inputData(id, input)) {
                const std::string s = toText(v);
                if (!s.empty()) t += (t.empty() ? "" : "; ") + s;
            }
            return t;
        };
        return p.choicesFrom(read);
    }
    if (p.choices) return p.choices();
    return {};
}

}  // namespace dn::nodes
