// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72B (docs/commands/batch72_node_ecosystem.md, "72B 循环和状态"): a loop drawn on the canvas as a pair of nodes,
// Loop Start and Loop End, the nodes between them computed again round after round. (The idea of a start/end pair is
// from the public documentation of a third-party Grasshopper add-on; the design, names and code are our own.)
//
//   Inside   the nodes that are downstream of the Loop Start and upstream of its Loop End (both, not just one). Nodes
//            upstream of the Loop End but not after the Loop Start are computed once and read by every round; nodes
//            after an inside node that do not lead to the Loop End are outside the loop (they see the first round).
//   Pair     the Loop End's Loop input is wired from the Loop Start's Loop output. One Loop Start feeds one Loop End.
//   Streams  both carry 1 to 8 data streams, A, B, C ... (Streams on each node; they must agree). Each stream is a whole
//            data tree: round r's Loop End input A becomes round r + 1's Loop Start output A, paths kept.
//   Rounds   round 0 is computed by the graph's usual pass (the Loop Start gives what comes into it); the Loop End then
//            computes rounds 1 ... on a copy of the nodes it needs, only the inside computed again. With Rounds = N the
//            inside runs N times and the Loop End gives what the N-th round gave (N = 0: what came into the Loop Start).
//   Until    when the Loop End's Until is wired (or set true) the loop stops after the first round it is true in (that
//            round kept); Rounds is then the most it may run.
//   Limits   Rounds is at most a million; Max Seconds (0: none) stops it between rounds, or inside one (that round
//            dropped); the node time limit (40G) still holds above it. Stop (the editor's, MCP nodes op=stop) stops it at
//            once. Each says the round it stopped after (output Stopped By and a warning).
//   Keep     Keep true gives Kept A ...: every round's data as branches {r;...}, r = 0 (what came in) ... the last; Loop
//            Round (with a Slider on its Round Index) picks one to look at without computing the loop again. Kept rounds also
//            make storyboard frames (MCP nodes op=loop_storyboard).
//   Settle   (card 77J) Tolerance > 0: the loop also stops after the first round whose streams moved no more than it
//            from the round before (numbers, points and vectors by their difference, curves by their control points,
//            meshes by their vertices; another count or structure is a change). Stopped By says "settled".
//   Stop     (card 77J) Stop (the editor's, MCP's, a cancel flag) no longer fails the Loop End: it gives the last whole
//            round and the rounds kept so far, Stopped By "stopped" and a warning. The node time limit still fails it.
//   Show     (card 77J) prop loop.show = r (1 ...): the inside nodes show round r instead of round 0 (the Loop End keeps
//            that round's copy in NodeState::inner and the evaluator copies the inside nodes' results from it after the
//            Loop End computed, copyShownRound). Nodes outside the loop that read inside nodes are not computed again.
//            setLoopShow sets it and marks the loop to compute again. The editor frames each loop on the canvas.
//   Nesting  a whole loop pair inside another's inside runs whole in each round of the outer one. Pairs that overlap
//            (one starts inside the other and ends outside it) are refused with a sentence on both Loop Ends.
// Works anywhere the Evaluator runs a graph: the top graph, a subnet's inside, a Loop block's, a 71F node tool.

#include <string>
#include <vector>

#include "core/nodes/NodeKinds.h"

namespace dn::nodes {

constexpr const char* kLoopStartKind = "loop.start";  // one stream; "loop.start:N" carries N
constexpr const char* kLoopEndKind = "loop.end";
constexpr const char* kLoopRoundKind = "loop.round";
constexpr int kLoopMaxStreams = 8;
constexpr long long kLoopMaxRounds = 1000000;
constexpr const char* kLoopShowProp = "loop.show";  // card 77J: the round the inside nodes show (absent, 0 or less: round 0)

bool isLoopStartKey(const std::string& kind);
bool isLoopEndKey(const std::string& kind);
// How many streams a loop.start / loop.end kind carries (1 ...; 0 when it is neither).
int loopStreams(const std::string& kind);
// The kind key for that many streams ("loop.end", "loop.end:3").
std::string loopKindKey(bool start, int streams);
// A stream's port name: "A", "B" ... and its Loop End's kept output ("Kept A").
std::string loopStreamName(int i);

// The Loop End's ports, by index (streams = s): inputs Loop, Rounds, Until, Max Seconds, Keep, Tolerance (card 77J),
// Streams, then the s streams; outputs the s streams, then Kept A ..., then Rounds and Stopped By.
enum LoopEndIn { kEndLoop = 0, kEndRounds, kEndUntil, kEndSeconds, kEndKeep, kEndTolerance, kEndStreams, kEndFirstStream };
// The Loop Start's: inputs Streams, then the streams; outputs Loop, Round Index, then the streams.
enum LoopStartOut { kStartLoop = 0, kStartRound, kStartFirstStream };

// The pair and the inside of the Loop End `end`; `error` says what is wrong (no Loop Start wired, streams that do not
// agree, a start feeding two ends, loops that overlap).
struct LoopRegion {
    NodeId start = 0, end = 0;
    std::vector<NodeId> inside;  // in the graph's order
    std::string error;
};
LoopRegion loopRegion(const Graph& g, NodeId end);
NodeId loopEndOf(const Graph& g, NodeId start);  // the Loop End its Loop output feeds (0: none)

// What a computed Loop End says, for MCP: "Loop End 12 (Loop Start 5, 3 nodes inside): 7 rounds, stopped by until
// after round 7." One line per Loop End in the graph (none when there is none).
std::vector<std::string> loopLines(const Graph& g);

// Card 77J: the round the inside of Loop End `end` shows (prop loop.show; 0 when none), and setting it: the prop, and
// the Loop End and the nodes inside marked to compute again. False when `end` is not a Loop End.
long long loopShow(const Graph& g, NodeId end);
bool setLoopShow(Graph& g, NodeId end, long long round);
// Card 77J: after Loop End `end` computed with a round to show: the inside nodes' results of that round copied from its
// NodeState::inner into `g` (each gets a note saying the round); the nodes copied (none when nothing is to show).
std::vector<NodeId> copyShownRound(Graph& g, NodeId end);

// The rounds a computed Loop End kept for stream `stream` (0 = A): one list of values per round, round 0 first.
// Empty, and `why`, when it has not computed or Keep was off.
std::vector<Data> keptRounds(const Graph& g, NodeId end, int stream, std::string* why = nullptr);

}  // namespace dn::nodes
