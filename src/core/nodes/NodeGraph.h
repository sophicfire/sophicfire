// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Node-based parametric modelling, the core (docs/commands/nodes.md). No Qt here: the editor window (src/NodeEditor*)
// and step 2's NodePlayer build on this API.
//
//   NodeKind   what a kind of node takes and gives (its ports) and how it runs; listed by nodeKinds() (NodeKinds.h).
//   Graph      the nodes, links and groups a person made, each node's own input values, and what was last computed for
//              each node (its outputs, error, warnings, time). Every edit marks the node changed and the nodes
//              downstream of it dirty; nothing else is recomputed.
//   Evaluator  recomputes the dirty nodes in order, one item of one node per step (Evaluator.h).
//   File       the graph as JSON ("dnurbs-nodes", version 3): NodeFile.h.
//   Trees      what flows along a link is a data tree: branches with paths, each a flat list (DataTree.h).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/nodes/DataTree.h"
#include "core/nodes/NodeOutputs.h"  // card NODEDRAG
#include "core/nodes/NodeValue.h"

namespace dn {
class Document;
}

namespace dn::nodes {

using NodeId = std::uint64_t;

struct Port {
    std::string name;  // English, unique within the node's inputs (or outputs); what links and files name
    Type type = Type::Any;
    Data defaults;           // an input's value when it is neither linked nor set
    bool wholeList = false;  // an input that takes its whole list in one run (List Item's List), not item by item
    bool multiline = false;  // a text input edited on several lines (a command node's Steps)
    bool optional = false;   // may be empty without stopping the node (a command node's A-D)
    // N-B: an output that gives a list on each run (Divide Curve's Points, Explode's Segments). When a node runs more than
    // once in a branch, each run's list goes in a branch of its own {path;run}. An output any run gives two or more items
    // on counts as one too; the others give one item a run (an empty item when a run gives none, so lists stay in step).
    bool list = false;
    // Card 39P: an output that is a by-product (Face Frames' Openings, the faces of the holes): neither drawn in the preview
    // nor baked with the node's other results, so it does not cover them. It is still given downstream, and baked when
    // that output is baked by itself.
    bool aside = false;
    // An output still given when the node fails (a command node's Message: what the command said, so the reason it
    // failed can be read downstream too). The node's other outputs stay empty on a failure.
    bool keptOnError = false;
    // An input with a known set of values (the user, 2026-11-29: the Architectural Style node's Style was a bare text
    // field): the editor shows them in a list to pick from, searched as typed; anything else may still be typed.
    // (value, label) pairs; a label starting "## " is a heading in the list (its value unused).
    std::function<std::vector<std::pair<std::string, std::string>>()> choices;
    // Card 65F: choices that follow the node's other inputs (Architectural Style's Work lists the works of the style on
    // its Style input). `inputText(name)` reads another input as it is now (its own value, or what its link brings, as
    // text; empty when there is nothing). portChoices() calls this when set, else `choices`.
    using InputText = std::function<std::string(const std::string& input)>;
    std::function<std::vector<std::pair<std::string, std::string>>(const InputText& inputText)> choicesFrom;
    bool hasChoices() const { return bool(choices) || bool(choicesFrom); }
};

struct Node;
struct EvalContext;
class Graph;

// A wholeTree kind's inputs, each as its whole tree (RunArgs::inTrees): read as a list of trees ((*a.inTrees)[i], size(),
// a loop over it). Card NODEOPT (docs/commands/node_benchmark.md, 2026-12-23): the trees are not the list's own. An input
// that takes its one link as it is reads the source's own tree; it was copied for every such node, a whole tree each.
class TreeList {
public:
    class const_iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = Tree;
        using difference_type = std::ptrdiff_t;
        using pointer = const Tree*;
        using reference = const Tree&;
        const_iterator() = default;
        explicit const_iterator(const Tree* const* at) : m_at(at) {}
        reference operator*() const { return **m_at; }
        pointer operator->() const { return *m_at; }
        const_iterator& operator++()
        {
            ++m_at;
            return *this;
        }
        const_iterator operator++(int)
        {
            const_iterator t = *this;
            ++m_at;
            return t;
        }
        bool operator==(const const_iterator& o) const { return m_at == o.m_at; }
        bool operator!=(const const_iterator& o) const { return m_at != o.m_at; }

    private:
        const Tree* const* m_at = nullptr;
    };
    size_t size() const { return m_trees.size(); }
    bool empty() const { return m_trees.empty(); }
    const Tree& operator[](size_t i) const { return *m_trees[i]; }
    const Tree& at(size_t i) const { return *m_trees.at(i); }
    const Tree& front() const { return *m_trees.front(); }
    const Tree& back() const { return *m_trees.back(); }
    const_iterator begin() const { return const_iterator(m_trees.data()); }
    const_iterator end() const { return const_iterator(m_trees.data() + m_trees.size()); }
    // Adds a tree to the list: not copied, it must be there for as long as the list is read.
    void add(const Tree& tree) { m_trees.push_back(&tree); }

private:
    std::vector<const Tree*> m_trees;
};

// What one run of a node is given and gives back.
struct RunArgs {
    const Node& node;
    // One entry per input: a single value for an item-by-item input, the whole list for a wholeList input; each
    // converted to the input's type already.
    const std::vector<Data>& in;
    // One entry per output: what this run adds (appended over the runs of a list).
    std::vector<Data>& out;
    std::vector<std::string>& warnings;
    EvalContext& ctx;
    int item = 0;  // which run this is (0 ...), and how many there are
    int items = 1;
    // A wholeTree kind only (NodeKind::wholeTree): every input's whole tree (converted), and one tree per output to fill
    // (an output left with no branches gets `out` as the plain list {0}). Null for every other kind.
    const TreeList* inTrees = nullptr;
    std::vector<Tree>* outTrees = nullptr;
    // Batch 23: a subnet (or a saved subnet node) puts the graph it computed inside here, so the editor can show the
    // results of the nodes inside it (NodeState::inner). Null when nobody keeps it.
    std::shared_ptr<const Graph>* inner = nullptr;
    // N-B: a run may split an output's items into sub-branches of these sizes (Divide Surface: one per U column); they
    // get paths {path;(run;)k}. Null for a wholeTree kind. joinRuns: the node joins its runs into one list per branch
    // (a graph saved before per-run branches, Node "runs" = "join"), so a kind keeps its old order.
    std::vector<std::vector<size_t>>* groups = nullptr;
    bool joinRuns = false;
    // Card 41A (last, as kinds fill RunArgs in order): the graph this subnet computed inside last time (its NodeState::inner), or null: the nodes frozen inside
    // keep the results they had there.
    const Graph* previousInner = nullptr;
    // Card 72B (LoopPair.h): the graph the node is computed in (set by the Evaluator; null elsewhere). A Loop End reads
    // its loop's inside from it.
    const Graph* graph = nullptr;
    void group(size_t output, std::vector<size_t> sizes)
    {
        if (groups && output < groups->size()) (*groups)[output] = std::move(sizes);
    }
};

// Card 40A (docs/commands/batch40_plan.md): one run of a node's items, computed with all the others at once (NodeKind::
// runBatch): its inputs as RunArgs::in, and what it gives as a run would give it.
struct BatchItem {
    std::vector<Data> in;
    std::vector<Data> out;              // one entry per output (sized already)
    std::vector<std::string> warnings;
    std::string error;
    bool ok = false;
    bool skip = false;                  // an empty input item: not run (the evaluator handles it as it always has)
    bool done = false;                  // computed (runBatch sets it; one it leaves undone is asked for again later)
};

struct NodeKind {
    std::string key;       // "number", "slider" ... and "cmd:curve.circle" for command nodes (the registry id)
    std::string name;      // English: "Number", "Circle"; a command node's is its command name
    std::string category;  // "Params", "Vector", "List", "Math", "Model", or "Command" (see group)
    std::string group;     // a command node's registry category ("curve", "surface" ...); empty otherwise
    std::string command;   // a command node's command name ("Circle"); empty otherwise
    std::vector<Port> inputs, outputs;
    // Runs once per item (longest list) or, when every input is wholeList, once. False and `error` when it fails.
    std::function<bool(RunArgs&, std::string& error)> run;
    // Card 40A: a kind that does all of a node's runs in one go (the script nodes: one Python worker request for the whole
    // list). When set and the node has more than one run (not wholeTree), the evaluator calls it before the first run,
    // with every run's inputs; the runs then take its results instead of calling `run` (errors, warnings, limits and the
    // output trees as before). It may do only the first ones not done yet (marking them done; at least one): it is
    // called again when the first undone run's turn comes. On the model's thread when the kind needs it (needsMainThread).
    std::function<void(const Node& node, std::vector<BatchItem>& items, EvalContext& ctx)> runBatch;
    // A node whose outputs come from the model (Pick from Model): it is dirty whenever the model's objects change.
    bool readsModel = false;
    // A node that works on whole trees (Graft Tree, Path Mapper, Panel ...): it runs once, with RunArgs::inTrees and
    // outTrees, instead of once per branch and item.
    bool wholeTree = false;
    // Batch 23 (background computing): a kind whose run must happen on the thread that owns the model (it reads the
    // model, or uses state that is not made for threads). Command nodes and Pick from Model count as such anyway
    // (needsMainThread).
    bool mainThread = false;
    // Batch 23: the colour of its band on the canvas (0xRRGGBB; 0: the category's colour). Saved subnet nodes set it.
    unsigned colour = 0;
    // Batch 24 card L: a kind whose inputs follow one of its values (Evaluate: the names its expression uses). After a
    // value is set, Graph::setValue asks it for the kind the node should now be (empty: keep it) and changes to it.
    std::function<std::string(const Node&)> reshape;
    const Port* input(const std::string& n) const;
    const Port* output(const std::string& n) const;
    int inputIndex(const std::string& n) const;
    int outputIndex(const std::string& n) const;
};

struct Node {
    NodeId id = 0;
    std::string kind;
    double x = 0, y = 0;                // place on the canvas (the node's top-left corner)
    std::map<std::string, Data> values;  // inputs set on the node (used when not linked)
    std::vector<std::string> refs;       // Pick from Model: the picked objects' UUIDs ("{...}" text)
    bool preview = true;                 // its geometry shown in the viewports
    // Port modifiers (Modifier bits, DataTree.h) by input and by output name; ports without any are not listed.
    std::map<std::string, unsigned> inputMods, outputMods;
    double w = 0, h = 0;                 // a Panel's size on the canvas (0: the default)
    bool bypass = false;                 // switched off: passes its inputs through (Graph::bypassOutputs), not run
    bool collapsed = false;              // drawn as its title bar only (the canvas)
    // Card 40L (docs/commands/batch40_plan.md): keeps the result it has; not computed again when its inputs change (the
    // evaluator leaves it as it is, Evaluator::begin) and a change upstream stops at it (Graph::markDirtyAll). A frozen
    // node never computed yet (a graph just read: results are not saved) computes once.
    bool frozen = false;
    // ---- batch 22, node player card (docs/commands/nodes.md, 第二步): settings a node keeps beside its inputs, as text:
    // (N-B: "runs" = "join" puts every run's results of a branch in one list, as graphs saved before version 3 did.)
    // a script node's code and ports ("script.code", "script.inputs", "script.outputs"), NodePlayer's "player.ask" and
    // "player.bake" ("1" / "0"), and "name" (what NodePlayer calls it). Saved in the file; not inputs.
    std::map<std::string, std::string> props;
    std::string prop(const std::string& key, const std::string& fallback = {}) const
    {
        const auto it = props.find(key);
        return it == props.end() ? fallback : it->second;
    }
};

struct Link {
    NodeId from = 0;
    std::string out;
    NodeId to = 0;
    std::string in;
    bool operator==(const Link&) const = default;
};

// A group is drawn as a comment frame behind its members: a title, a note, a colour.
struct Group {
    int id = 0;
    std::string name;
    std::vector<NodeId> members;
    std::string note;      // text under the title (may be several lines)
    unsigned colour = 0;   // 0xRRGGBB; 0: the default colour
    double titleSize = 0;  // the title's point size; 0: the default
};

// What was last computed for a node.
struct NodeState {
    bool dirty = true;
    bool stopped = false;              // the last run was stopped before it got here
    // One per output: every item of its tree, branch after branch; and one per output: the same items in their branches.
    // Card NODEDRAG: both read the same outputs, kept once and shared by every copy of the state (NodeOutputs.h); set
    // them with setTrees (or assign lists to `outputs`).
    OutputLists outputs;
    OutputTrees trees;
    void setTrees(std::vector<Tree> t)
    {
        trees = std::move(t);
        outputs = trees;
    }
    std::string error;                 // why it failed (empty: it did not)
    std::vector<std::string> warnings;
    // Card N-G1: what it did that was asked for but is worth knowing (a grafted input meeting a whole list: every item
    // against all); said plainly, not as a warning (the node is not marked).
    std::vector<std::string> notes;
    double ms = 0;                     // how long it took, in milliseconds
    int runs = 0;                      // how many items it ran
    unsigned revision = 0;             // goes up each time it is computed
    // Card NODEDRAG: the graph's data stamp (Graph::dataRevision) when it was last marked dirty; a result computed from a
    // copy of the graph stamped before it is out of date (shown until the next one comes, but the node stays dirty).
    std::uint64_t dirtiedAt = 0;
    // Card NODEDRAG: the stamp when this state was made (the node added, or its kind changed): a result computed before
    // it was for another node (or kind) under the same id, and is never taken.
    std::uint64_t createdAt = 0;
    // Batch 23: a subnet's graph as it was computed (its nodes' results), shown when the editor goes inside it.
    std::shared_ptr<const Graph> inner;
};

// Batch 23: whether a kind's run must happen on the model's thread (NodeKind::mainThread, command nodes, Pick from Model).
bool needsMainThread(const NodeKind& k);

class Graph {
public:
    Graph() = default;

    // ---- nodes
    // Adds a node of this kind at (x, y); 0 when the kind is unknown.
    NodeId add(const std::string& kind, double x = 0, double y = 0);
    // Adds a node as it is given (a file, a paste, undo); its id is kept when free, else a new one is given. Returns it.
    NodeId insert(Node node);
    bool remove(NodeId id);  // with its links; dropped from its groups
    const Node* node(NodeId id) const;
    const std::vector<Node>& nodes() const { return m_nodes; }
    const NodeKind* kindOf(NodeId id) const;
    void move(NodeId id, double x, double y);
    bool setPreview(NodeId id, bool on);
    // Bypass: the node is not run; each output takes the first input of a matching type (else it is empty). Marks dirty.
    bool setBypass(NodeId id, bool on);
    bool setCollapsed(NodeId id, bool on);
    bool setFrozen(NodeId id, bool on);  // card 40L: switched off, it computes again from what it is given now
    // What a bypassed node gives: for each output, the first input whose type matches it (Any matches all), converted.
    std::vector<Tree> bypassOutputs(NodeId id) const;
    // An input's own value (used when it is not linked); false when the node or input is unknown.
    bool setValue(NodeId id, const std::string& input, Data value);
    bool resetValue(NodeId id, const std::string& input);  // back to the kind's default
    // A node's own setting (Node::props); an empty value takes it off. Marks the node dirty when `recompute`.
    bool setProp(NodeId id, const std::string& key, const std::string& value, bool recompute = true);
    // Gives a node another kind (a script node whose ports changed): its links into and out of ports the new kind still
    // has stay, the others go; its values for inputs the new kind lacks go. False when the node or kind is unknown.
    bool changeKind(NodeId id, const std::string& kind);
    // Pick from Model's objects.
    bool setRefs(NodeId id, std::vector<std::string> uuids);
    // What an input takes in now: its link's source, or its own value, or the default. (Not converted.)
    Data inputData(NodeId id, const std::string& input) const;
    // The same as a tree (a link brings its source's tree; an own value or default is the plain list {0}), before the
    // input's modifiers. Card 38A, several links: when each brings one branch, their items join into one list in wiring
    // order (the first one's path); when any brings more, each link's branches are kept apart under its place in the
    // wiring order: {0;...} for the first link, {1;...} for the second ...
    Tree inputTree(NodeId id, const std::string& input) const;
    // A port's modifiers (Modifier bits); setting them marks the node dirty. False when the node or port is unknown.
    bool setModifiers(NodeId id, bool output, const std::string& port, unsigned mods);
    unsigned modifiers(NodeId id, bool output, const std::string& port) const;
    // A Panel's size on the canvas.
    bool setSize(NodeId id, double w, double h);

    // ---- links
    // Links an output to an input. connect replaces what the input took before (its links); addLink (card 38A) keeps
    // them and adds this one after them (a link already there is left as it is). An input with several links takes them
    // all, in wiring order (inputTree). False and `why` when a node or port is unknown or the link would make a cycle.
    bool connect(NodeId from, const std::string& out, NodeId to, const std::string& in, std::string* why = nullptr);
    bool addLink(NodeId from, const std::string& out, NodeId to, const std::string& in, std::string* why = nullptr);
    bool disconnect(NodeId to, const std::string& in);  // every link into the input
    bool disconnect(const Link& link);
    const std::vector<Link>& links() const { return m_links; }
    // The first link into an input (its only one, mostly); linksInto gives them all in wiring order.
    std::optional<Link> linkInto(NodeId to, const std::string& in) const;
    std::vector<Link> linksInto(NodeId to, const std::string& in) const;
    // Card 40F: every link into the node (all its inputs), in wiring order.
    std::vector<Link> linksIntoNode(NodeId to) const;
    // Card 38A: the links into an input put in another order (`order` holds the same links, each once). False when it
    // does not.
    bool reorderLinks(NodeId to, const std::string& in, const std::vector<Link>& order);
    bool wouldCycle(NodeId from, NodeId to) const;
    // Card 40F, a file read: the links added in order as addLink adds them (a link to an unknown node or port, or one
    // already there, is left out), with one look for a loop after them all instead of one per link. When they make a
    // loop, they are added again one by one with addLink's check, so the links that would close it are refused as before.
    void addLinks(const std::vector<Link>& links);

    // ---- groups
    int addGroup(const std::string& name, std::vector<NodeId> members);
    bool removeGroup(int id);
    bool renameGroup(int id, const std::string& name);
    bool setGroupLook(int id, const std::string& name, const std::string& note, unsigned colour, double titleSize);
    bool setGroupMembers(int id, std::vector<NodeId> members);  // an empty list removes the group
    const std::vector<Group>& groups() const { return m_groups; }

    // ---- order and state
    // The nodes in an order where each comes after the nodes it takes input from.
    std::vector<NodeId> order() const;
    // The node and everything downstream of it.
    std::set<NodeId> downstream(NodeId id) const;
    // Marks the node and everything downstream dirty (their results are kept until recomputed).
    void markDirty(NodeId id);
    void markAllDirty();
    // Marks dirty the nodes that read the model (Pick from Model) whose objects' geometry changed since they last ran.
    void modelChanged(const Document& model);
    const NodeState* state(NodeId id) const;
    NodeState* state(NodeId id);
    bool anyDirty() const;
    // Every geometry output of the node, flattened (what is previewed and baked), but outputs set aside (Port::aside).
    std::vector<std::shared_ptr<const ON_Geometry>> geometryOf(NodeId id) const;

    // Every change made to the graph's content (not its computed state) counts up; the editor saves when it moves.
    unsigned revision() const { return m_revision; }
    // Card 40F: a stamp that changes with revision(), unique across all graphs (a copy has the same nodes and links and
    // keeps its stamp): the evaluator sorts the nodes again when it moves.
    std::uint64_t shapeRevision() const { return m_shape; }
    // Batch 23: changes that matter to computing (a node made dirty, added or removed) take a new stamp, unique across
    // all graphs; moving a node or switching its preview does not. The editor's background computing drops results
    // computed for an older stamp.
    std::uint64_t dataRevision() const { return m_dataRevision; }
    // Batch 23: a port renamed on a node (a subnet's port): its links, own value and modifiers follow. No checks.
    void renamePort(NodeId id, bool output, const std::string& from, const std::string& to);
    // Batch 23: the node's kind was changed under it (a saved subnet node saved again): links, values and modifiers of
    // ports it no longer has go; it computes again.
    void kindChanged(NodeId id);
    // After this graph replaced another (a load, undo): count on from that one's revision.
    void continueRevisionFrom(unsigned r) { m_revision = std::max(m_revision, r) + 1; }
    // Takes over `from`'s computed results for the nodes that are the same there (same id, kind, values, refs and
    // links in) and whose upstream nodes are all taken over too; the rest stay dirty. Undo and redo keep what need not be
    // computed again this way.
    void adoptStates(const Graph& from);
    // Card 41A: only the frozen nodes' results (a node frozen in both, of the same kind, computed in `from`): a subnet's
    // inside, read again from its text on each run, keeps what its frozen nodes had.
    void adoptFrozen(const Graph& from);
    void clear();

    // For Pick from Model: the geometry each picked object had when the node last ran (to see it change).
    std::map<NodeId, std::vector<const ON_Geometry*>> modelSeen;

    // Card 72A (core/NodeUi.h): the graph's own window, its layout as JSON text (empty: none). Saved in the file as
    // "ui"; a change counts as an edit (revision) but computes nothing.
    const std::string& ui() const { return m_ui; }
    void setUi(std::string text)
    {
        if (text == m_ui) return;
        m_ui = std::move(text);
        changed();
    }

    // Card NODEDRAG: the nodes whose values (setValue, resetValue) changed since clearTouched(), once per change; with
    // revision() it tells the editor when an edit changed nothing but values (the canvas then lays out only those nodes).
    const std::vector<NodeId>& touched() const { return m_touched; }
    void clearTouched() { m_touched.clear(); }

private:
    void changed();
    void valueChanged(NodeId id);
    void dataChanged();
    // Card 40F: marks dirty as markDirty does for each of these nodes, in one walk.
    void markDirtyAll(const std::vector<NodeId>& ids);
    std::vector<Node> m_nodes;
    std::vector<Link> m_links;
    // Card 40F: where each node is in m_nodes, and which links (their places in m_links, in wiring order) go into and
    // out of each node. Kept up to date by every change to m_nodes and m_links.
    std::unordered_map<NodeId, size_t> m_nodeAt;
    std::unordered_map<NodeId, std::vector<size_t>> m_linksTo, m_linksFrom;
    void indexNodes();
    void indexLinks();
    void indexLink(size_t i);
    std::uint64_t m_shape = 0;
    std::vector<Group> m_groups;
    std::map<NodeId, NodeState> m_states;
    NodeId m_nextId = 1;
    int m_nextGroup = 1;
    unsigned m_revision = 0;
    std::uint64_t m_dataRevision = 0;
    std::string m_ui;  // card 72A
    std::vector<NodeId> m_touched;  // card NODEDRAG
};

// Card 65F: an input's choices on this node (Port::choicesFrom given the node's other inputs, else Port::choices; empty
// when it has none).
std::vector<std::pair<std::string, std::string>> portChoices(const Graph& g, NodeId id, const Port& p);

}  // namespace dn::nodes
