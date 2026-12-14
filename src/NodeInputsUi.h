// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 24 card N (docs/commands/model_inputs_nodes.md): the widgets of the special input nodes on the canvas (a sheet
// under the node, like the Panel's), their right-click actions, and the evolutionary solver's window. Kept apart from
// NodeCanvas.cpp, which calls these in two places.

#include <QJsonObject>
#include <QString>
#include <functional>

#include "core/nodes/NodeGraph.h"

class NodeEditorWindow;
class NodeItem;
class QMenu;

namespace dn {
class Document;
}

// A special input node gets (or keeps) its widget under it; other nodes lose any.
void syncInputWidget(NodeItem* item, NodeEditorWindow* editor);
// The right-click actions of a node's widget (edit values, graph type, preset, choose a file ...), when it has some.
void addInputWidgetMenu(NodeEditorWindow* editor, QMenu* menu, dn::nodes::NodeId id);
// Whether a kind's input `port` is a file's path, so its field has a button that opens a file dialog.
bool isFileInput(const dn::nodes::NodeKind& kind, const std::string& port);
// The file dialog for a node's File input (open, or save for a node that writes), listing the files it reads.
void chooseNodeFile(NodeEditorWindow* editor, dn::nodes::NodeId id);
// The dialog's filter for a kind.
QString nodeFileFilter(const std::string& kind);
// The model the solver's window computes with (the window's document); set by the main window.
void setNodeInputsModel(std::function<const dn::Document*()> model);
// Card 72C: that model (null when none was set: the tests).
const dn::Document* nodeInputsModel();
// The evolutionary solver's window for a Solver node (made once per editor and node; shown and raised).
class EvolveWindow;
// `show` false: made (or found) without showing it (the control channel, which answers early when a window opens).
EvolveWindow* showEvolveWindow(NodeEditorWindow* editor, dn::nodes::NodeId solver, bool show = true);
// The control channel (`nodes evolve`, `nodes live`, `nodes choose`): runs the solver and waits, presses a button,
// ticks a timer, releases a dam, sets a widget's file. {"ok": false, "error": ...} when it cannot.
QJsonObject nodeInputsRequest(NodeEditorWindow* editor, const QString& op, const QJsonObject& req);
