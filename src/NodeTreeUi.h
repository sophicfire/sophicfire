// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 22 card C, data trees (docs/commands/nodes.md, 数据): what the node editor shows of trees. Kept apart from
// NodeCanvas.cpp, which calls these in a few places: the marks of port modifiers and their right-click menu, the
// Panel's sheet under its node, the results as a tree in the side panel, and whether a link carries several branches
// (drawn as a double line).

#include <QPointF>
#include <QString>
#include <string>

#include "core/nodes/NodeGraph.h"

class NodeEditorWindow;
class NodeItem;
class QMenu;
class QPainter;

// Draws the marks of a port's modifiers (small letters in round badges: F flatten, G graft, S simplify, R reverse),
// starting at `anchor` (the row's middle beside the port) and going inwards (right of an input, left of an output).
// Returns the width they take (0 when there are none).
double paintPortMarks(QPainter* p, unsigned mods, const QPointF& anchor, bool input);

// The right-click menu of a port: Flatten, Graft, Simplify, Reverse (ticked when on) and Clear; each change is one
// undo step.
void addPortModifierActions(QMenu& menu, NodeEditorWindow* editor, dn::nodes::NodeId id, bool input, int port);

// A Panel node gets (or keeps) its sheet under it, which shows what comes in as a tree; other nodes lose any.
void syncTreePanel(NodeItem* item, NodeEditorWindow* editor);

// The side panel's results: each output, and when it has several branches, each branch's path and items.
// places >= 0: numbers shown with that many decimals (a Number node's Decimal places).
QString treeResultsHtml(const dn::nodes::NodeKind& kind, const dn::nodes::NodeState* state, int places = -1);

// Batch 28 card D: a tree of several branches in a few lines (the side panel's results, an output port's tip): "2
// branches, 22 in all", then one line per branch, "{0} (11): its first values", the first `branches` of them only.
QString branchesHtml(const dn::nodes::Tree& tree, size_t values, size_t branches);


// True when the link's source output last gave more than one branch.
bool linkCarriesTree(const dn::nodes::Graph& graph, const dn::nodes::Link& link);

// The node library's one line for the tree nodes and the Panel (empty for other kinds).
QString treeKindLine(const std::string& key);
