// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/nodes/Evaluator.h"

#include "core/nodes/LoopPair.h"  // card 77J: a Loop End showing a round

#include <algorithm>
#include <cstdio>
#include <memory>

#include "core/Interrupt.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"

namespace dn::nodes {

namespace {

// Card 43A (docs/commands/nodes_attributes.md): a run that made geometry from geometry carrying attributes, and did not
// set attributes on it itself, has them carried over: shared as they are when the elements are the same (a transform),
// else from the nearest element; a domain the result does not have loses its attributes (said once on the node).
// Only called while attributes exist at all (attr::liveAttributeSets), so graphs without them never get here.
void carryAttributes(const std::vector<Data>& in, std::vector<Data>& out, std::vector<std::string>& warnings, std::vector<std::string>& notes)
{
    std::vector<attr::GeomPtr> sources;
    for (const Data& d : in)
        for (const Value& v : d)
            if (const auto* g = v.asGeometry(); g && *g)
                if (const attr::AttrPtr a = attr::attributesOf(*g); a && !a->empty()) sources.push_back(*g);
    if (sources.empty()) return;
    bool nearest = false;
    std::vector<std::string> dropped;
    for (Data& d : out) {
        size_t idx = 0;
        for (Value& v : d) {
            const auto* g = v.asGeometry();
            if (!g || !*g) continue;
            const size_t pair = idx++;
            if (attr::attributesOf(*g)) continue;  // the kind set them (or took them off) itself
            bool byNearest = false;
            attr::AttrPtr a = attr::carry(sources, pair, **g, byNearest, dropped);
            nearest = nearest || byNearest;
            if (a) v = Value::geometry(attr::withAttributes(*g, std::move(a)));
        }
    }
    if (nearest) {
        const std::string n = tr("Attributes carried over from the nearest point, face or edge (the elements changed).");
        if (std::find(notes.begin(), notes.end(), n) == notes.end()) notes.push_back(n);
    }
    if (!dropped.empty()) {
        std::sort(dropped.begin(), dropped.end());
        dropped.erase(std::unique(dropped.begin(), dropped.end()), dropped.end());
        std::string names;
        for (size_t i = 0; i < dropped.size() && i < 8; ++i) names += (i ? ", " : "") + dropped[i];
        warnings.push_back(tr("Attributes dropped (the result has no elements of their kind): %1", names));
    }
}

}  // namespace

struct Evaluator::Job {
    NodeId node = 0;
    const NodeKind* kind = nullptr;
    // One tree per input, converted and modified. Card NODEOPT: the source's own tree, shared with its state and not
    // copied, when the input takes it as it is (one link, no modifiers, nothing to convert); else a tree of its own.
    struct Input {
        std::shared_ptr<const Tree> shared;
        Tree own;
        const Tree& tree() const { return shared ? *shared : own; }
    };
    std::vector<Input> inputs;
    TreeList wholeInputs;  // a wholeTree kind's inputs as one list of trees (RunArgs::inTrees): the trees of `inputs`
    std::vector<Tree> outputs;  // one tree per output, filled branch by branch
    std::vector<Path> paths;    // the output path of each matched branch
    struct Unit {
        int branch = 0, item = 0;
    };
    std::vector<Unit> units;    // every run: which branch, which item in it
    // N-B: what each run gave, kept apart until the node is done (assemble() then makes the output trees).
    struct Run {
        std::vector<Data> out;
        std::vector<std::vector<size_t>> groups;  // RunArgs::group
        bool ok = true;       // false: it failed (warned), or an input item was empty (skipped)
        bool skipped = false;
    };
    std::vector<Run> runs;
    std::vector<std::string> warnings;
    std::vector<std::string> notes;  // card N-G1: NodeState::notes
    int items = 0, next = 0, failed = 0;
    std::string firstError;
    // Card N-G1: runs that failed with the same error, merged into one warning (121 lines of "Item n: Radius must be
    // more than zero." became one): the error, where its line is in `warnings`, and which runs ("3" or "{0;1}(3)").
    struct ItemError {
        std::string error;
        size_t line = 0;
        std::vector<std::string> runs;
    };
    std::vector<ItemError> itemErrors;
    double ms = 0;
    unsigned graphRevision = 0;
    std::shared_ptr<const Graph> inner;  // batch 23: a subnet's computed graph
    // Card N-A (docs/commands/node_editor_gh.md): the limits it runs under (Limits.h), when it started, the memory then
    // and the geometry objects it has made so far.
    RunLimits limits;
    std::chrono::steady_clock::time_point started;
    double memoryAtStart = 0;
    std::chrono::steady_clock::time_point memoryCheckAt;
    long long newObjects = 0;
    long long values = 0;  // every value its runs have given so far
    // Card 38B: about how much memory what its runs have given holds (the values, and the geometry new to the graph by
    // its own size), in bytes.
    double madeBytes = 0;
    // Card 40A: a kind with runBatch: every run's result, computed before the first (batched: done).
    std::vector<BatchItem> batch;
    bool batched = false;
    // Card NODEOPT: the node's "runs" = "join" setting, read once (it was looked up for every run).
    bool joinRuns = false;
};

// Card NODEOPT (docs/commands/node_benchmark.md, 2026-12-23): a run's inputs and its groups, used again by the next run.
// They were made for every run of every node: a list per input and the list of them, the groups' list (about ten small
// allocations a run before the kind did anything). Kept apart from the job: a run may stop the evaluator from inside
// (its progress callback), which drops the job while the kind still reads its inputs.
struct Evaluator::Work {
    std::vector<Data> in;
    std::vector<std::vector<size_t>> groups;
};

Evaluator::Evaluator(Graph& graph) : m_graph(graph), m_work(std::make_unique<Work>()) {}
Evaluator::~Evaluator() = default;
NodeId Evaluator::current() const { return m_job ? m_job->node : 0; }
void Evaluator::drop() { m_job.reset(); }

std::shared_ptr<const Tree> sharedInputTree(const Graph& g, NodeId id, const std::string& input)
{
    const std::vector<Link> wires = g.linksInto(id, input);
    if (wires.size() != 1) return nullptr;  // none: the input's own value; several: Graph::inputTree joins them
    const Link& l = wires.front();
    const NodeKind* from = g.kindOf(l.from);
    const NodeState* s = g.state(l.from);
    const int o = from ? from->outputIndex(l.out) : -1;
    if (!s || o < 0 || size_t(o) >= s->trees.size()) return nullptr;
    const std::shared_ptr<const OutputBlock>& block = s->trees.block();
    return std::shared_ptr<const Tree>(block, &block->trees()[size_t(o)]);
}

double Evaluator::progress() const
{
    if (m_passTotal <= 0) return 1;
    double part = 0;
    if (m_job && m_job->items > 0) part = double(m_job->next) / double(m_job->items);
    return std::min(1.0, (double(m_passDone) + part) / double(m_passTotal));
}

double Evaluator::progressWithin(double fraction) const
{
    if (m_passTotal <= 0) return 0;
    double part = 0;
    if (m_job && m_job->items > 0) part = (double(m_job->next) + std::clamp(fraction, 0.0, 1.0)) / double(m_job->items);
    return std::min(1.0, (double(m_passDone) + part) / double(m_passTotal));
}

NodeId Evaluator::nextDirty(int* count)
{
    if (!m_haveOrder || m_orderShape != m_graph.shapeRevision()) {
        m_order = m_graph.order();
        m_orderShape = m_graph.shapeRevision();
        m_haveOrder = true;
        m_cursorData = m_graph.dataRevision() + 1;  // counted again below
    }
    auto recount = [&] {
        m_cursor = 0;
        m_cursorData = m_graph.dataRevision();
        m_dirty = 0;
        for (NodeId id : m_order)
            if (const NodeState* s = m_graph.state(id); s && s->dirty) ++m_dirty;
    };
    if (m_cursorData != m_graph.dataRevision()) recount();
    for (int pass = 0; pass < 2; ++pass) {
        for (; m_cursor < m_order.size(); ++m_cursor)
            if (const NodeState* s = m_graph.state(m_order[m_cursor]); s && s->dirty) {
                if (count) *count = std::max(m_dirty, 1);
                return m_order[m_cursor];
            }
        // At the end: a node made dirty behind the cursor without a mark (a state copied in) is looked for once more.
        if (pass == 0) recount();
    }
    if (count) *count = 0;
    return 0;
}

bool Evaluator::pending()
{
    if (m_job) return true;
    return nextDirty() != 0 || m_graph.anyDirty();  // anyDirty only at the end of a pass (a node left out of the order)
}

void Evaluator::stop()
{
    m_job.reset();
    m_stopped = true;
    for (const Node& n : m_graph.nodes())
        if (NodeState* s = m_graph.state(n.id); s && s->dirty) s->stopped = true;
    m_passDone = m_passTotal = 0;
}

namespace {
bool keepsOnError(const NodeKind& k)
{
    return std::any_of(k.outputs.begin(), k.outputs.end(), [](const Port& p) { return p.keptOnError; });
}
}  // namespace

void Evaluator::finish(const std::string& error)
{
    NodeState* s = m_graph.state(m_job->node);
    if (s && (error.empty() || keepsOnError(*m_job->kind))) assemble();  // N-B: before the warnings are taken (it may add one)
    mergeWarnings();
    if (s) {
        if (s->dirty && m_dirty > 0) --m_dirty;  // card 40F
        s->dirty = false;
        s->stopped = false;
        s->error = error;
        s->warnings = std::move(m_job->warnings);
        s->notes = std::move(m_job->notes);
        const size_t n = m_job->kind->outputs.size();
        // Card NODEDRAG: each output kept once, as its tree (the flat list is read from it), shared by the state's copies.
        std::vector<Tree> trees(n);
        if (error.empty()) {
            const Node* node = m_graph.node(m_job->node);
            for (size_t o = 0; o < n && o < m_job->outputs.size(); ++o) {
                const auto mod = node ? node->outputMods.find(m_job->kind->outputs[o].name) : std::map<std::string, unsigned>::const_iterator();
                Tree t = node && mod != node->outputMods.end() ? applyModifiers(m_job->outputs[o], mod->second) : std::move(m_job->outputs[o]);
                for (const Branch& b : t.branches)
                    for (const Value& v : b.items)
                        if (const auto* g = v.asGeometry(); g && *g) m_held.insert(g->get());
                trees[o] = std::move(t);
            }
        } else
            for (size_t o = 0; o < n && o < m_job->outputs.size(); ++o)
                if (m_job->kind->outputs[o].keptOnError) trees[o] = std::move(m_job->outputs[o]);
        s->setTrees(std::move(trees));
        s->ms = m_job->ms;
        s->runs = m_job->next;
        s->inner = error.empty() ? std::move(m_job->inner) : nullptr;
        ++s->revision;
        if (finished) finished(m_job->node, *s);
        // Card 77J: a Loop End showing a round puts that round's results on the nodes inside its loop.
        if (s->inner && error.empty())
            if (const Node* node = m_graph.node(m_job->node); node && isLoopEndKey(node->kind))
                for (NodeId id : copyShownRound(m_graph, m_job->node))
                    if (finished)
                        if (const NodeState* is = m_graph.state(id)) finished(id, *is);
    }
    m_job.reset();
    ++m_passDone;
    // Card NODEOPT: a run's input lists are used again by the next node's runs, but a long one is not kept (a whole list
    // of 100,000 values would stay held until the evaluator goes).
    for (Data& d : m_work->in)
        if (d.capacity() > 64) Data().swap(d);
}

void Evaluator::mergeWarnings()
{
    Job& j = *m_job;
    for (const Job::ItemError& e : j.itemErrors) {
        if (e.line >= j.warnings.size()) continue;
        if (e.runs.size() == 1) {
            const bool branched = e.runs[0].find('{') != std::string::npos;
            j.warnings[e.line] = branched ? tr("Run %1: %2", e.runs[0], e.error) : tr("Item %1: %2", e.runs[0], e.error);
            continue;
        }
        std::string which;
        for (size_t i = 0; i < e.runs.size() && i < 6; ++i) which += (i ? ", " : "") + e.runs[i];
        if (e.runs.size() > 6) which += " ...";
        j.warnings[e.line] = tr("%1 of %2 runs: %3 (items %4)", std::to_string(e.runs.size()), std::to_string(j.items), e.error, which);
    }
    j.itemErrors.clear();
    // The same line said again (a kind warning on every run): once, with how many times.
    std::vector<std::string> kept;
    std::vector<int> times;
    for (std::string& w : j.warnings) {
        if (w.empty()) continue;
        const auto it = std::find(kept.begin(), kept.end(), w);
        if (it != kept.end()) {
            ++times[size_t(it - kept.begin())];
            continue;
        }
        kept.push_back(std::move(w));
        times.push_back(1);
    }
    for (size_t i = 0; i < kept.size(); ++i)
        if (times[i] > 1) kept[i] = tr("%1 (%2 times)", kept[i], std::to_string(times[i]));
    j.warnings = std::move(kept);
}

void Evaluator::assemble()
{
    Job& j = *m_job;
    if (j.kind->wholeTree || j.runs.empty()) return;
    const Node* node = m_graph.node(j.node);
    const bool join = node && node->prop("runs") == "join";
    const size_t nOut = j.kind->outputs.size();
    // The runs of each branch (units are made branch after branch).
    std::vector<std::vector<size_t>> byBranch(j.paths.size());
    for (size_t r = 0; r < j.runs.size() && r < j.units.size(); ++r) byBranch[size_t(j.units[r].branch)].push_back(r);
    size_t most = 0;
    for (const auto& b : byBranch) most = std::max(most, b.size());
    j.outputs.assign(nOut, Tree{});
    for (size_t o = 0; o < nOut; ++o) {
        Tree& t = j.outputs[o];
        if (join) {  // as before version 3: every run's items in one list per branch, nothing in place of a run that gave none
            for (size_t b = 0; b < byBranch.size(); ++b) {
                Data& d = t.at(j.paths[b]);
                for (size_t r : byBranch[b])
                    if (o < j.runs[r].out.size()) d.insert(d.end(), j.runs[r].out[o].begin(), j.runs[r].out[o].end());
            }
            continue;
        }
        bool list = j.kind->outputs[o].list, anyItem = false;
        const bool kept = j.kind->outputs[o].keptOnError;  // a failed run's items too
        for (const Job::Run& r : j.runs) {
            if ((r.ok || kept) && o < r.out.size() && (r.out[o].size() > 1 || (o < r.groups.size() && !r.groups[o].empty()))) list = true;
            if ((r.ok || kept) && o < r.out.size() && !r.out[o].empty()) anyItem = true;
        }
        // No run gave anything for this output: it stays empty (nothing to keep in step with), as a single run that misses.
        int gaveNone = 0, ran = 0;
        for (size_t b = 0; b < byBranch.size(); ++b) {
            const Path& base = j.paths[b];
            if (byBranch[b].empty()) {
                t.at(base);  // every matched branch is in the result, empty or not
                continue;
            }
            for (size_t r : byBranch[b]) {
                Job::Run& run = j.runs[r];
                Data none;
                Data& items = (run.ok || kept) && o < run.out.size() ? run.out[o] : none;
                if (!list) {  // one item a run: an empty item when it gave none, so the list stays in step with its inputs
                    Data& d = t.at(base);
                    if (items.empty()) {
                        if (anyItem) d.push_back(Value{});
                    }
                    else d.push_back(std::move(items.front()));
                    if (!run.skipped) {
                        ++ran;
                        if (run.ok && items.empty()) ++gaveNone;
                    }
                    continue;
                }
                Path p = base;
                if (most > 1) p.push_back(j.units[r].item);  // each run's list in a branch of its own
                const std::vector<size_t>* sizes = run.ok && o < run.groups.size() && !run.groups[o].empty() ? &run.groups[o] : nullptr;
                if (!sizes) {
                    Data& d = t.at(p);
                    d.insert(d.end(), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
                    continue;
                }
                size_t at = 0;
                for (size_t k = 0; k < sizes->size() || at < items.size(); ++k) {
                    Path q = p;
                    q.push_back(int(k));
                    const size_t n = k < sizes->size() ? (*sizes)[k] : items.size() - at;
                    Data& d = t.at(q);
                    for (size_t i = 0; i < n && at < items.size(); ++i) d.push_back(std::move(items[at++]));
                }
            }
        }
        if (gaveNone > 0 && anyItem)
            j.warnings.push_back(tr("%1: %2 of %3 runs gave nothing; each left an empty item, so the list stays in step with its inputs.",
                                    j.kind->outputs[o].name, std::to_string(gaveNone), std::to_string(ran)));
    }
    j.runs.clear();
}

namespace {
const Data& branchOf(const Tree& t, size_t b)
{
    static const Data none;
    if (t.branches.empty()) return none;
    return t.branches[std::min(b, t.branches.size() - 1)].items;  // fewer branches: the last one repeats
}
// A whole number of MB or seconds, as text.
std::string wholeText(double v)
{
    char t[32];
    std::snprintf(t, sizeof t, v >= 1 || v <= 0 ? "%.0f" : "%.2g", v);  // card N-G1: a limit under a second shows as such
    return t;
}

bool makesGeometry(const NodeKind& k)
{
    for (const Port& p : k.outputs)
        if (p.type == Type::Geometry) return true;
    return false;
}
}  // namespace

// ---- card N-A (docs/commands/node_editor_gh.md): limits

void Evaluator::holdAll()
{
    m_held.clear();
    for (const Node& n : m_graph.nodes()) {
        const NodeState* s = m_graph.state(n.id);
        if (!s || s->dirty) continue;
        if (s->trees.size() == s->outputs.size() && s->trees.block() == s->outputs.block()) {  // card NODEDRAG: no flat lists made
            for (const Tree& t : s->trees)
                for (const Branch& b : t.branches)
                    for (const Value& v : b.items)
                        if (const auto* g = v.asGeometry(); g && *g) m_held.insert(g->get());
            continue;
        }
        for (const Data& d : s->outputs)
            for (const Value& v : d)
                if (const auto* g = v.asGeometry(); g && *g) m_held.insert(g->get());
    }
}

double Evaluator::memoryCeiling() const
{
    // A DNURBS already above the limit (a big model) is not stopped for that: a node stops when it adds half a GB more.
    return m_job ? std::max(m_job->limits.memoryMB, m_job->memoryAtStart + 512) : 0;
}

std::string Evaluator::checkLimits(bool memory, bool more)
{
    Job& job = *m_job;
    const RunLimits& l = job.limits;
    const auto now = std::chrono::steady_clock::now();
    // Card N-G1: the advice by case: one run (one object) cannot be grafted or flattened smaller. Card NODEOPT: written
    // only when a limit is passed (it was made, and in another language looked up, after every run of every node).
    auto fixes = [&job] { return job.items <= 1 ? limitFixesOneObject() : limitFixes(); };
    // Values: ten times the results limit (768 runs each giving 3,072 numbers made 2.4 million values).
    if (job.values > 10 * l.runs)
        return tr("Stopped after %1 of %2 runs: it has made %3 values, more than the limit of %4 for one node (ten times its results limit). %5",
                  std::to_string(job.next), std::to_string(job.items), std::to_string(job.values), std::to_string(10 * l.runs), fixes());
    if (job.newObjects > 0 && (long long)m_held.size() + job.newObjects > l.objects)
        return tr("Stopped at %1 objects: with the %2 the graph holds already that is more than the limit of %3 objects for one recompute. %4",
                  std::to_string(job.newObjects), std::to_string(m_held.size()), std::to_string(l.objects), fixes());
    if (more && std::chrono::duration<double>(now - job.started).count() > l.seconds)
        return tr("Stopped after %1 s, the time limit for one node: simplify what it is given, or raise the limit (Limits in the node editor; MCP: nodes op=limits).",
                  wholeText(l.seconds));
    if (memory && now >= job.memoryCheckAt) {
        job.memoryCheckAt = now + std::chrono::milliseconds(5);
        const double m = processMemoryMB(), ceiling = memoryCeiling();
        if (m > ceiling)
            return tr("Stopped: Sophicfire uses %1 MB, above the limit of %2 MB; what this node made is dropped. %3", wholeText(m), wholeText(l.memoryMB), fixes());
        // What the runs so far took, times the runs still to do: stopped before it gets there (768 copies of a mesh took
        // DNURBS from 0.3 to 2 GB in 0.4 s). Card 38B: the growth counted is at most about what the node's results hold
        // (twice that, and 16 MB): DNURBS's memory also moves with work that is not this node's (the viewports drawing the
        // last results, the window, other threads), and 15,531 closest points, each a few values, were stopped after 904
        // runs "at this rate about 2767 MB" though they held under a megabyte. The limit itself still stops it.
        const double grown = std::min(m - job.memoryAtStart, 2 * job.madeBytes / (1024.0 * 1024.0) + 16);
        if (more && job.next >= 4 && grown > 64) {
            const double expect = job.memoryAtStart + grown * double(job.items) / double(job.next);
            if (expect > ceiling)
                return tr("Stopped after %1 of %2 runs: at this rate Sophicfire would use about %3 MB, above the limit of %4 MB; what this node made is dropped. %5",
                          std::to_string(job.next), std::to_string(job.items), wholeText(expect), wholeText(l.memoryMB), fixes());
        }
    }
    return {};
}

bool Evaluator::begin(NodeId id, EvalContext& ctx)
{
    const Node* node = m_graph.node(id);
    const NodeKind* kind = node ? findKind(node->kind) : nullptr;
    m_job = std::make_unique<Job>();
    m_job->node = id;
    m_job->graphRevision = m_graph.revision();
    m_job->limits = runLimits();
    m_job->started = m_job->memoryCheckAt = std::chrono::steady_clock::now();
    m_job->memoryAtStart = processMemoryMB();
    if (!kind || !kind->run) {
        static const NodeKind none;
        m_job->kind = kind ? kind : &none;
        finish(tr("This kind of node (%1) is not known to this Sophicfire.", node ? node->kind : std::string()));
        return false;
    }
    m_job->kind = kind;
    m_job->joinRuns = node->prop("runs") == "join";
    // Card 40L: frozen with a result: it stays as it is (same outputs, same revision), only no longer waiting. Told as a
    // result all the same (the editor's thread copies states back through `finished`), so a pass ends.
    if (NodeState* s = m_graph.state(id); node->frozen && s && s->revision > 0) {
        if (s->dirty && m_dirty > 0) --m_dirty;
        s->dirty = false;
        s->stopped = false;
        if (finished) finished(id, *s);
        m_job.reset();
        ++m_passDone;
        return false;
    }
    if (node->bypass) {  // switched off: its inputs pass through (Graph::bypassOutputs), nothing runs (batch 22 card B)
        m_job->outputs = m_graph.bypassOutputs(id);
        finish({});
        return false;
    }
    m_job->outputs.assign(kind->outputs.size(), Tree{});
    // Inputs as trees: the input's modifiers, then each item converted to the port's type.
    bool anyItem = false, nothing = false;
    for (const Port& p : kind->inputs) {
        const auto mod = node->inputMods.find(p.name);
        // Card NODEOPT: an input that takes one link as it is (no modifiers, every item of the port's type already) reads
        // its source's own tree, shared with the source's state. Was a copy of the whole tree for every input of every
        // node, kept while the node ran.
        Job::Input input;
        if (mod == node->inputMods.end())
            if (std::shared_ptr<const Tree> source = sharedInputTree(m_graph, id, p.name)) {
                bool asItIs = true;
                if (p.type != Type::Any)
                    for (const Branch& b : source->branches) {
                        for (const Value& v : b.items)
                            if (!v.empty() && v.type() != p.type) {
                                asItIs = false;
                                break;
                            }
                        if (!asItIs) break;
                    }
                if (asItIs) input.shared = std::move(source);
            }
        Tree& conv = input.own;
        if (!input.shared) {
            conv = m_graph.inputTree(id, p.name);
            if (mod != node->inputMods.end()) conv = applyModifiers(conv, mod->second);
        }
        // Card NODEDRAG: converted in place, only the items not of the port's type already (was a second copy of every
        // input, item by item).
        if (p.type != Type::Any && !input.shared)
            for (Branch& b : conv.branches)
                for (Value& v : b.items) {
                    if (v.empty() || v.type() == p.type) continue;
                    auto c = convert(v, p.type);
                    if (!c) {
                        finish(tr("%1 takes %2, not %3 (\"%4\").", p.name, typeName(p.type), typeName(v.type()), toText(v)));
                        return false;
                    }
                    v = std::move(*c);
                }
        for (const Link& l : m_graph.linksInto(id, p.name)) {
            const NodeState* up = m_graph.state(l.from);
            if (up && !up->error.empty()) {
                m_job->warnings.push_back(tr("%1: the node it comes from failed.", p.name));
                break;
            }
        }
        if (!p.wholeList && !kind->wholeTree) {
            anyItem = true;
            if (input.tree().empty() && !p.optional) {
                m_job->warnings.push_back(tr("%1 is empty: nothing to do.", p.name));
                nothing = true;
            }
        }
        m_job->inputs.push_back(std::move(input));
    }
    (void)ctx;
    if (kind->wholeTree) {
        for (const Job::Input& in : m_job->inputs) m_job->wholeInputs.add(in.tree());  // RunArgs::inTrees (not copied)
        m_job->units.push_back({0, 0});
        m_job->items = 1;
        return true;
    }
    if (nothing) {
        m_job->items = 0;
        finish({});
        return false;
    }
    // Branches: as many as the input with the most; that input gives the outputs their paths (the first such input
    // when several tie). Inputs with fewer branches repeat their last one.
    size_t most = 0, master = 0;
    for (size_t i = 0; i < m_job->inputs.size(); ++i)
        if (m_job->inputs[i].tree().branches.size() > most) most = m_job->inputs[i].tree().branches.size(), master = i;
    if (most == 0) {
        most = 1;
        m_job->paths.push_back({0});
    } else
        for (size_t b = 0; b < most; ++b) m_job->paths.push_back(m_job->inputs[master].tree().branches[b].path);
    bool warnedEmpty = false;
    std::vector<std::pair<int, int>> spans;  // card N-A: each branch's runs, counted before they are made
    long long runs = 0;
    for (size_t b = 0; b < most; ++b) {
        for (Tree& t : m_job->outputs) t.at(m_job->paths[b]);  // every matched branch is in the result, empty or not
        // Items inside the branch: the longest list; an empty (not optional) input leaves this branch empty.
        int longest = anyItem ? 0 : 1;
        bool empty = false;
        for (size_t i = 0; i < m_job->inputs.size(); ++i) {
            const Port& p = kind->inputs[i];
            if (p.wholeList) continue;
            const Data& d = branchOf(m_job->inputs[i].tree(), b);
            if (d.empty()) {
                if (!p.optional) {
                    empty = true;
                    if (!warnedEmpty) m_job->warnings.push_back(tr("%1 has nothing in branch %2: that branch is left empty.", p.name, pathText(m_job->paths[b])));
                    warnedEmpty = true;
                }
                continue;
            }
            longest = std::max(longest, int(d.size()));
        }
        if (anyItem && longest == 0 && !empty) longest = 1;  // only optional inputs, all empty here: one run
        if (empty) continue;
        spans.push_back({int(b), longest});
        runs += longest;
    }
    // Card N-A: a node that would make more results than the limit stops before it starts (a cross product of two big
    // trees made 53,124 circles and took DNURBS to 8 GB).
    const RunLimits& lim = m_job->limits;
    std::string over;
    if (runs > lim.runs)
        over = tr("Would make %1 results, more than the limit of %2 for one node.", std::to_string(runs), std::to_string(lim.runs));
    else if (makesGeometry(*kind) && m_held.empty() && runs > lim.objects)
        over = tr("Would make about %1 objects, more than the limit of %2 for one recompute.", std::to_string(runs), std::to_string(lim.objects));
    else if (makesGeometry(*kind) && (long long)m_held.size() + runs > lim.objects)
        over = tr("Would make about %1 objects; with the %2 the graph holds already that is more than the limit of %3 for one recompute.",
                  std::to_string(runs), std::to_string(m_held.size()), std::to_string(lim.objects));
    if (!over.empty()) {
        std::string shapes;
        for (size_t i = 0; i < m_job->inputs.size(); ++i) {
            if (kind->inputs[i].wholeList || m_job->inputs[i].tree().count() <= 1) continue;
            if (!shapes.empty()) shapes += "; ";
            shapes += tr("%1: %2 branches, %3 items", kind->inputs[i].name, std::to_string(m_job->inputs[i].tree().branches.size()),
                         std::to_string(m_job->inputs[i].tree().count()));
        }
        // Card NODEGAP: the usual cause named: a tree of many branches against one plain list (each branch takes the whole
        // list again). Grafting the list gives each branch one item of its own, which is what such a graph usually means.
        std::string hint;
        if (most > 1)
            for (size_t i = 0; i < m_job->inputs.size() && hint.empty(); ++i) {
                const Tree& t = m_job->inputs[i].tree();
                if (kind->inputs[i].wholeList || t.branches.size() != 1 || t.branches[0].items.size() < 2) continue;
                for (size_t j = 0; j < m_job->inputs.size(); ++j)
                    if (j != i && !kind->inputs[j].wholeList && m_job->inputs[j].tree().branches.size() == most) {
                        const size_t n = t.branches[0].items.size();
                        hint = n == most ? tr("%1 is one plain list of %2 items, used whole in each of the %3 branches of %4: Graft %1 so each "
                                              "branch takes its own item (%3 branches, %2 items: one each).",
                                              kind->inputs[i].name, std::to_string(n), std::to_string(most), kind->inputs[j].name)
                                         : tr("%1 is one plain list of %2 items, used whole in each of the %3 branches of %4: Graft %1 (one "
                                              "item per branch) or Flatten %4 so they pair item by item.",
                                              kind->inputs[i].name, std::to_string(n), std::to_string(most), kind->inputs[j].name);
                        break;
                    }
            }
        finish(over + (shapes.empty() ? std::string() : " (" + shapes + ")") + " " + (hint.empty() ? std::string() : hint + " ") + limitFixes());
        return false;
    }
    m_job->units.reserve(size_t(runs));
    for (const auto& [b, longest] : spans)
        for (int i = 0; i < longest; ++i) m_job->units.push_back({b, i});
    // Batch 30D: a tree of several branches against one plain list of several items multiplies the runs (every branch
    // takes the whole list again: 5 branches × 25 items → 125 runs). The results stay as the matching rules make them;
    // the node says so, since it is usually a pairing that was meant item by item.
    if (most > 1) {
        size_t many = kind->inputs.size(), flat = kind->inputs.size();
        for (size_t i = 0; i < m_job->inputs.size(); ++i) {
            if (kind->inputs[i].wholeList) continue;
            const Tree& t = m_job->inputs[i].tree();
            if (t.branches.size() == most && many == kind->inputs.size()) many = i;
            if (t.branches.size() == 1 && t.branches[0].items.size() > 1 && flat == kind->inputs.size()) flat = i;
        }
        if (many < kind->inputs.size() && flat < kind->inputs.size()) {
            const size_t n = m_job->inputs[flat].tree().branches[0].items.size();
            // Card N-G1: grafted on purpose (each item against the whole list), it is what was asked: a note, not a warning.
            const auto gm = node->inputMods.find(kind->inputs[many].name);
            // Card 77H: grafted upstream too (an output's Graft, a Graft Tree node): every branch holds one item, which is a
            // graft's shape, so the crossing is what was asked.
            const Tree& mt = m_job->inputs[many].tree();
            const bool graftShape = std::all_of(mt.branches.begin(), mt.branches.end(), [](const auto& br) { return br.items.size() <= 1; });
            if ((gm != node->inputMods.end() && (gm->second & ModGraft)) || graftShape)
                m_job->notes.push_back(tr("%1 is grafted: each of its %2 branches meets all %3 items of %4 (%5 runs, every item against all).",
                                          kind->inputs[many].name, std::to_string(most), std::to_string(n), kind->inputs[flat].name,
                                          std::to_string(m_job->units.size())));
            else
                m_job->warnings.push_back(tr("%1 has %2 branches but %3 is one plain list of %4 items, used whole in every branch: "
                                             "%2 branches × %4 items → %5 runs. To pair them item by item, Flatten %1; for each item "
                                             "against all of the others, Graft one input and leave the other a plain list.",
                                             kind->inputs[many].name, std::to_string(most), kind->inputs[flat].name, std::to_string(n),
                                             std::to_string(m_job->units.size())));
        }
    }
    // N-B: two lists of different lengths in one branch pair item by item, the shorter repeating its last item; when
    // each against all was meant (every point's distance to every other), Graft says how.
    if (most == 1) {
        size_t a = kind->inputs.size(), b = kind->inputs.size();
        for (size_t i = 0; i < m_job->inputs.size(); ++i) {
            if (kind->inputs[i].wholeList || m_job->inputs[i].tree().branches.empty()) continue;
            const size_t n = m_job->inputs[i].tree().branches[0].items.size();
            if (n < 2) continue;
            if (a == kind->inputs.size()) a = i;
            else if (b == kind->inputs.size() && n != m_job->inputs[a].tree().branches[0].items.size()) b = i;
        }
        if (b < kind->inputs.size())
            m_job->warnings.push_back(tr("%1 has %2 items and %3 has %4: they are paired item by item, the shorter repeating its last. "
                                         "For each item against all of the others, Graft %1 (each of its items then meets the whole of %3).",
                                         kind->inputs[a].name, std::to_string(m_job->inputs[a].tree().branches[0].items.size()), kind->inputs[b].name,
                                         std::to_string(m_job->inputs[b].tree().branches[0].items.size())));
    }
    m_job->items = int(m_job->units.size());
    if (m_job->items == 0) {
        finish({});
        return false;
    }
    return true;
}

bool Evaluator::step(EvalContext& ctx)
{
    if (m_stopped) return false;
    if (m_job && (!m_graph.node(m_job->node) || m_job->graphRevision != m_graph.revision())) m_job.reset();
    if (!m_job) {
        // The first dirty node whose inputs are all clean (the order puts upstream nodes first).
        int dirty = 0;
        const NodeId next = nextDirty(&dirty);
        if (!next) {
            m_passDone = m_passTotal = 0;
            return false;
        }
        if (m_passTotal == 0) holdAll();  // card N-A: a new pass counts what the graph holds
        if (m_passTotal == 0 || m_passDone + dirty > m_passTotal) m_passTotal = m_passDone + dirty;
        if (!begin(next, ctx)) return pending();
    }
    // One item.
    Job& job = *m_job;
    const int item = job.next;
    const Job::Unit unit = job.units[size_t(item)];
    const bool whole = job.kind->wholeTree;
    // A run's inputs (and whether one of its items is empty).
    // (Card NODEOPT: written into the lists `in` has already, so the runs of a node use the same lists again.)
    auto inputsOf = [&](const Job::Unit& u, std::vector<Data>& in, bool& emptyItem) {
        in.resize(job.inputs.size());
        for (size_t i = 0; i < job.inputs.size(); ++i) {
            const Port& p = job.kind->inputs[i];
            Data& one = in[i];
            if (whole) one = job.inputs[i].tree().flatten();
            else if (p.wholeList) one = branchOf(job.inputs[i].tree(), size_t(u.branch));
            else {
                const Data& d = branchOf(job.inputs[i].tree(), size_t(u.branch));
                const Value* v = d.empty() ? nullptr : &d[std::min(size_t(u.item), d.size() - 1)];  // shorter lists repeat their last value
                if (v && v->empty()) {  // N-B: an empty item (one upstream could not compute) gives empty results, not a run
                    if (!p.optional) emptyItem = true;
                    v = nullptr;
                }
                one.clear();  // an optional input left empty stays so
                if (v) one.push_back(*v);
            }
        }
    };
    std::vector<Data>& in = m_work->in;
    bool emptyItem = false;
    inputsOf(unit, in, emptyItem);
    // Card 40A: a kind that does all its runs at once does them now, before the first (its results wait in job.batch).
    // (It may do them a part at a time: the ones it has not done yet are asked for again when their turn comes.)
    const bool batchNow = !whole && job.kind->runBatch && job.items > 1 &&
                          (!job.batched || (size_t(item) < job.batch.size() && !job.batch[size_t(item)].done));
    if (emptyItem) {
        job.runs.push_back({std::vector<Data>(job.kind->outputs.size()), {}, false, true});
        ++job.next;
        if (job.next >= job.items) finish({});
        return pending();
    }
    std::vector<Data> out(job.kind->outputs.size());
    std::vector<Tree> outTrees(whole ? job.kind->outputs.size() : 0);
    std::vector<std::vector<size_t>>& groups = m_work->groups;  // card NODEOPT: the same list for every run, emptied
    groups.resize(whole ? 0 : job.kind->outputs.size());
    for (std::vector<size_t>& sizes : groups) sizes.clear();
    // What a run keeps of them: nothing when it split no output (nearly every run of every kind).
    auto groupsKept = [&groups] {
        for (const std::vector<size_t>& sizes : groups)
            if (!sizes.empty()) return groups;
        return std::vector<std::vector<size_t>>{};
    };
    std::string error;
    const Node* node = m_graph.node(job.node);
    RunArgs args{*node, in, out, job.warnings, ctx, item, job.items};
    if (whole) {
        args.inTrees = &job.wholeInputs;
        args.outTrees = &outTrees;
    } else {
        args.groups = &groups;
        args.joinRuns = job.joinRuns;
    }
    args.inner = &job.inner;
    if (const NodeState* was = m_graph.state(job.node)) args.previousInner = was->inner.get();  // card 41A
    args.graph = &m_graph;  // card 72B: a Loop End reads its loop from the graph
    const auto t0 = std::chrono::steady_clock::now();
    // Card N-A: long geometry work inside the run gives up at the node's time limit, at Stop or above the memory limit
    // (dn::interrupted(), asked in long loops); what it made is dropped.
    ctx.deadline = job.started + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(job.limits.seconds));
    bool ok = false;
    InterruptReason why = InterruptReason::None;
    {
        InterruptScope scope(ctx.deadline, ctx.cancel, memoryCeiling());
        if (batchNow) {
            if (!job.batched) {
                job.batched = true;
                job.batch.resize(job.units.size());
                for (size_t k = 0; k < job.units.size(); ++k) {
                    inputsOf(job.units[k], job.batch[k].in, job.batch[k].skip);
                    job.batch[k].out.resize(job.kind->outputs.size());
                }
            }
            if (ctx.runOnMain && needsMainThread(*job.kind)) {
                NodeKind k;
                k.key = job.kind->key;
                k.run = [&](RunArgs& b, std::string&) {
                    job.kind->runBatch(*node, job.batch, b.ctx);
                    return true;
                };
                ctx.runOnMain(k, args, error);
            } else job.kind->runBatch(*node, job.batch, ctx);
        }
        if (job.batched && size_t(item) < job.batch.size() && job.batch[size_t(item)].done) {
            BatchItem& b = job.batch[size_t(item)];
            out = std::move(b.out);
            out.resize(job.kind->outputs.size());
            for (std::string& w : b.warnings) job.warnings.push_back(std::move(w));
            error = std::move(b.error);
            ok = b.ok;
            b.in.clear();
        } else
            // Batch 23: a kind that needs the model's thread runs there when the evaluator is on another one.
            ok = ctx.runOnMain && needsMainThread(*job.kind) ? ctx.runOnMain(*job.kind, args, error) : job.kind->run(args, error);
        why = scope.reason();  // only when the run itself noticed (a run that finished keeps its result)
    }
    job.ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (m_stopped) return false;  // stopped from inside the run (its progress callback)
    if (!m_job) return pending();
    if (why == InterruptReason::Cancel) {
        finish(tr("Stopped."));
        return pending();
    }
    if (why != InterruptReason::None) {
        std::vector<Data>().swap(out);  // card N-G1: what the interrupted run made, given back below
        std::vector<Tree>().swap(outTrees);
        const std::string e = checkLimits(true, true);
        finish(!e.empty() ? e
               : why == InterruptReason::Memory
                   ? tr("Stopped: Sophicfire uses %1 MB, above the limit of %2 MB; what this node made is dropped. %3", wholeText(processMemoryMB()),
                        wholeText(job.limits.memoryMB), job.items <= 1 ? limitFixesOneObject() : limitFixes())
                   : tr("Stopped after %1 s, the time limit for one node: simplify what it is given, or raise the limit (Limits in the node editor; MCP: nodes op=limits).",
                        wholeText(job.limits.seconds)));
        releaseFreeMemory();  // card N-G1
        return pending();
    }
    ++job.next;
    if (!ok) {
        if (job.items > 1) {
            // One item failing does not sink the rest: it is warned about and the others go on.
            // Card N-G1: the same error on several runs is one warning (mergeWarnings() writes it when the node is done).
            const std::string run = job.paths.size() > 1 ? pathText(job.paths[size_t(unit.branch)]) + "(" + std::to_string(unit.item + 1) + ")"
                                                         : std::to_string(item + 1);
            auto it = std::find_if(job.itemErrors.begin(), job.itemErrors.end(), [&](const Job::ItemError& e) { return e.error == error; });
            if (it == job.itemErrors.end()) {
                job.itemErrors.push_back({error, job.warnings.size(), {}});
                job.warnings.emplace_back();  // its place: filled in by mergeWarnings()
                it = job.itemErrors.end() - 1;
            }
            it->runs.push_back(run);
            if (job.failed++ == 0) job.firstError = error;
        } else {
            // What the failed run gave on outputs kept on an error (a command node's Message) is still given.
            if (!whole && keepsOnError(*job.kind)) job.runs.push_back({std::move(out), groupsKept(), false, false});
            finish(error);
            return pending();
        }
    }
    if (ok && !whole && attr::liveAttributeSets() > 0) carryAttributes(in, out, job.warnings, job.notes);  // card 43A
    // Card N-A: the objects it has made so far (geometry the graph does not hold already), its values, time and memory.
    const long long valuesBefore = job.values;
    for (const Data& d : out) job.values += (long long)d.size();
    for (const Tree& t : outTrees) job.values += (long long)t.count();
    job.madeBytes += double(job.values - valuesBefore) * double(sizeof(Value));
    auto made = [&](const Value& v) {
        if (const auto* g = v.asGeometry(); g && *g && !m_held.count(g->get())) {
            ++job.newObjects;
            job.madeBytes += double((*g)->SizeOf());  // card 38B
        }
    };
    for (const Data& d : out)
        for (const Value& v : d) made(v);
    for (const Tree& t : outTrees)
        for (const Branch& br : t.branches)
            for (const Value& v : br.items) made(v);
    if (const std::string e = checkLimits(true, job.next < job.items); !e.empty()) {
        finish(e);
        // What it made is dropped: given back. Card N-G1: this run's own results first (they were still held here, so a
        // million dropped values stayed in DNURBS's memory after the stop).
        std::vector<Data>().swap(out);
        std::vector<Tree>().swap(outTrees);
        releaseFreeMemory();
        return pending();
    }
    if (whole)
        for (size_t o = 0; o < out.size(); ++o)
            job.outputs[o] = outTrees[o].branches.empty() ? Tree::list(std::move(out[o])) : std::move(outTrees[o]);
    else job.runs.push_back({std::move(out), groupsKept(), ok, false});
    if (job.next >= job.items) {
        std::string error;
        if (job.failed == job.items) {
            error = tr("Every item failed; the first: %1", job.firstError);
            // Card 39P: a node run once per branch whose runs all failed is often one that wanted the branches together
            // (Explode Curve's 20 branches into MeshFromLines: each run got one curve's lines and closed nothing).
            if (job.paths.size() > 1)
                for (size_t i = 0; i < job.inputs.size(); ++i)
                    if (job.inputs[i].tree().branches.size() > 1) {
                        error += " " + tr("%1 has %2 branches, so the node ran once for each branch, with only that branch's items; to use all "
                                          "of them in one run, Flatten %1 (or join the branches upstream).",
                                          job.kind->inputs[i].name, std::to_string(job.inputs[i].tree().branches.size()));
                        break;
                    }
        }
        finish(error);
    }
    return pending();
}

void Evaluator::runAll(EvalContext& ctx)
{
    m_stopped = false;
    while (step(ctx)) {
    }
}

}  // namespace dn::nodes
