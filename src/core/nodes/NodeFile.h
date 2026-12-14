// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The node graph as DNURBS's own JSON (docs/commands/nodes.md, section 4 item 10):
//
//   {"format": "dnurbs-nodes", "version": 3,
//    "nodes":  [{"id": 1, "kind": "slider", "x": 0, "y": 0, "preview": true,
//                "values": {"Value": [{"n": 5}]}, "refs": ["{uuid}"],
//                "mods": {"in": {"X": ["graft"]}, "out": {"Point": ["flatten", "reverse"]}}, "w": 240, "h": 180}],
//    "links":  [{"from": 1, "out": "Value", "to": 2, "in": "Radius"}],
//    "groups": [{"name": "Base", "members": [1, 2]}]}
//
// A value is {"n": number} {"i": integer} {"b": bool} {"t": text} {"p": [x,y,z]} {"v": [x,y,z]} or
// {"pl": [ox,oy,oz, xx,xy,xz, yx,yy,yz]}; geometry is never written (it comes from links or Pick from Model's refs).
// Version 2 (batch 22, data trees) adds "mods" (port modifiers, DataTree.h) and a Panel's "w" / "h"; version 1 files
// read as before (no modifiers). Version 3 (N-B, docs/commands/node_editor_gh.md) gives each run of a node its own branch
// when it gives lists; nodes of older files are given the prop "runs": "join" so they compute what they did. Nothing computed is written. Stand-alone files end in .dnnodes; the 3dm keeps the same text in the document user
// string DNURBS.NodeGraph. Never Grasshopper's .gh / .ghx.

#include <string>

#include "core/nodes/NodeGraph.h"

namespace dn::nodes {

constexpr int kFileVersion = 3;
constexpr const char* kFileFormat = "dnurbs-nodes";
constexpr const char* kFileExtension = ".dnnodes";
constexpr const char* kDocumentKey = "DNURBS.NodeGraph";

std::string writeGraph(const Graph& graph, int indent = 1);
// Replaces `graph` with the one in `text`. False (graph unchanged) and `why` when it is not such a file, or is of a later
// version. Nodes of kinds this DNURBS does not know are kept (and fail when run), so nothing is lost on saving again.
bool readGraph(const std::string& text, Graph& graph, std::string* why = nullptr);

// The graph's own undo (section 4 item 8): snapshots of the graph's text taken before each edit.
class GraphUndo {
public:
    static constexpr size_t kLimit = 100;
    // Call before changing the graph; `name` says what the change is ("Add Slider").
    void record(const Graph& graph, const std::string& name);
    bool canUndo() const { return !m_undo.empty(); }
    bool canRedo() const { return !m_redo.empty(); }
    std::string undoName() const { return m_undo.empty() ? std::string() : m_undo.back().name; }
    std::string redoName() const { return m_redo.empty() ? std::string() : m_redo.back().name; }
    bool undo(Graph& graph);
    bool redo(Graph& graph);
    void clear();

private:
    struct Entry {
        std::string name, text;
    };
    std::vector<Entry> m_undo, m_redo;
};

}  // namespace dn::nodes
