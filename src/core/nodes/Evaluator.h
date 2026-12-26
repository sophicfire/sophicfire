// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Recomputes a graph's dirty nodes (docs/commands/nodes.md, 重算). Work goes in steps: each step runs one item of one
// node (one run of the matching rules: branch by branch, then longest list inside a branch; 数据), so the window can draw, answer the mouse and offer Stop between steps
// (section 4 item 9: no second thread). A node is taken when every node it takes input from is clean; its results
// replace the cached ones when its last item is done.

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_set>

#include "core/nodes/Limits.h"
#include "core/nodes/NodeKinds.h"

namespace dn::nodes {

// Card NODEOPT (docs/commands/node_benchmark.md, 2026-12-23): the tree an input takes from its one link, not copied: the
// source's own tree, shared with the source's state (read only, kept alive by the pointer). Null when the input is not
// linked, takes several links (Graph::inputTree joins them), or its source has not computed that output.
std::shared_ptr<const Tree> sharedInputTree(const Graph& g, NodeId id, const std::string& input);

class Evaluator {
public:
    explicit Evaluator(Graph& graph);
    ~Evaluator();

    // Does one step; true while dirty nodes remain (call again), false when everything is clean or stopped.
    bool step(EvalContext& ctx);
    // Steps until clean (tests, NodePlayer).
    void runAll(EvalContext& ctx);
    // Stops: the node under way and the dirty ones after it stay dirty, marked stopped. The next edit starts again.
    void stop();
    bool stopped() const { return m_stopped; }
    // Starts again after stop() (an edit, or the window's Recompute).
    void resume() { m_stopped = false; }
    bool busy() const { return !m_stopped && m_graph.anyDirty(); }
    // How far the current pass has got (0..1) and the node being run now (0 when none).
    double progress() const;
    NodeId current() const;
    // The graph changed under a running job (a node removed, a link changed): the job is dropped and run again.
    void drop();
    // Batch 23: how far the pass has got when the node being run says it is `fraction` (0..1) through its own item.
    double progressWithin(double fraction) const;
    // Batch 23: called each time a node is done (its new state is in the graph), on the thread that steps.
    std::function<void(NodeId, const NodeState&)> finished;

private:
    // One node being computed: its inputs, what its runs gave so far, its limits (Evaluator.cpp; kept out of this header,
    // which most of the node code includes, so that a change to it compiles one file).
    struct Job;
    bool begin(NodeId id, EvalContext& ctx);  // false: finished at once (an error, empty input)
    void finish(const std::string& error);
    void assemble();  // N-B: the runs' results into the output trees (per-run branches, empty items)
    void mergeWarnings();  // card N-G1: one line per failing error with its runs, and repeated lines counted
    Graph& m_graph;
    std::unique_ptr<Job> m_job;
    // Card NODEOPT: what the runs of a node use again one after another (a run's inputs), kept here and not made anew for
    // every run (Evaluator.cpp).
    struct Work;
    std::unique_ptr<Work> m_work;
    bool m_stopped = false;
    int m_passDone = 0, m_passTotal = 0;
    // Card N-A: every geometry object the graph's computed nodes hold (each once), for the objects limit; made again at
    // the start of each pass, added to as nodes finish.
    std::unordered_set<const void*> m_held;
    void holdAll();
    // Card 40F: the graph's order, sorted once a pass (again when the graph's nodes or links change: shapeRevision),
    // and how far the pass has looked through it: the nodes before m_cursor are clean, m_dirty more are dirty (counted
    // again when something was marked dirty: dataRevision). Was a sort and a look through every node per node.
    std::vector<NodeId> m_order;
    std::uint64_t m_orderShape = 0;
    bool m_haveOrder = false;
    size_t m_cursor = 0;
    std::uint64_t m_cursorData = 0;
    int m_dirty = 0;
    // The first dirty node in order (0: none), with the number of dirty nodes in `count`.
    NodeId nextDirty(int* count = nullptr);
    // What step() returns: whether dirty nodes remain (was Graph::anyDirty(), a look through every node, after each item).
    bool pending();
    // The memory above which the node being run stops (its limit, or a little above what DNURBS used when it started).
    double memoryCeiling() const;
    // Why the node being run must stop now (empty: it need not); `more`: it has items still to run.
    std::string checkLimits(bool memory, bool more);
};

}  // namespace dn::nodes
