// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 40E (docs/commands/batch40_plan.md, docs/commands/nodes.md "第 40 批卡 40E"): what the node editor gives AI clients
// to explain, annotate and extend a graph, and the node example library.
// - explain: a graph (or some of its nodes, or a subnet's inside) described for explaining it: its inputs, the data flow
//   as stages, its outputs, its comment frames, problems and slowest nodes; built from the states, problems and profile
//   the editor already has.
// - savekind: a script written by the client saved as a node kind of My Nodes (as the side panel's Save as Node Kind).
// - the examples: our own .dnnodes graphs built in (data/node_examples), listed and opened by the NodeExamples window,
//   by the editor's Templates menu and by MCP (nodes op=examples / op=example).

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <functional>
#include <vector>

class NodeEditorWindow;
class QWidget;

QJsonObject nodesExplain(NodeEditorWindow* ed, const QJsonObject& req);

// Python: a .dnnode kind file (the code runs whenever a node of it computes: the gate asks the user first). JavaScript:
// a saved node (a subnet whose inside is the script.js node with the subnet's ports), sandboxed as script.js is.
QJsonObject nodesSaveKind(NodeEditorWindow* ed, const QJsonObject& req);
// Whether a savekind request is Python (the gate asks); the code it would save, for the question.
bool saveKindIsPython(NodeEditorWindow* ed, const QJsonObject& req, QString* code);

struct NodeExample {
    QString key;       // "math_series"
    QString title, titleZh;
    QString category;  // the node library's category it shows ("Math", "Curve" ...)
    QString what, whatZh;
    QString file;      // ":/node_examples/math_series.dnnodes"
    QStringList tutorials;  // docs/tutorials files that use it
};
const std::vector<NodeExample>& nodeExamples();
const NodeExample* findNodeExample(const QString& key);
QJsonObject nodeExamplesJson();

// The Node Examples window: the examples by category, what each shows, Open (puts it in the editor through `open`).
void showNodeExamples(QWidget* parent, const std::function<void(const NodeExample&)>& open);
