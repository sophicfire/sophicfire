// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 22, node player card (docs/commands/nodes.md, 第二步): the window's side of the script node, node help and node
// packs. The NodeEditor's side panel gets a script node's ports and code box and NodePlayer's switches
// (NodeScriptPanel.cpp); F1 or right-click > Help on a node shows its kind's help (NodeHelp.cpp); NodePluginList lists
// the node kinds by source and turns the node packs in the user nodes folder on and off.

#include <QString>
#include <functional>
#include <string>

#include "core/nodes/NodeGraph.h"

class NodeEditorWindow;
class QPlainTextEdit;
class QVBoxLayout;
namespace dn {
struct CommandSchema;
}
class QWidget;

// The user nodes folder: node packs, one .dnnode file per kind (<settings>/nodes; made when needed).
QString userNodesFolder();
// Reads the node packs again (the ones turned off in the setting nodes/disabledPacks stay out).
void reloadNodePacks();
// Batch 23, plugins card: how the node packs window opens the Plugin Manager (its "Plugin Manager..." button).
void setPluginManagerOpener(std::function<void()> open);
// How these pieces run a command in the model window ("NodeEditorHelp", "CommandHelp Circle"); set by the window.
void setNodeCommandRunner(std::function<void(const QString&)> run);
void runNodeWindowCommand(const QString& text);

// The side panel's extra rows for a node: a script node's ports, code and Save as Node Kind; NodePlayer's Ask / Name /
// Bake switches; a Help button.
void addNodeInspectorExtras(NodeEditorWindow* editor, dn::nodes::NodeId id, QVBoxLayout* layout, QWidget* body);

// The user, 2026-12-07: a command node's Options and Steps explained. How the panel finds a command's structure (the
// one built into the app, describe_command's); set by the window. Unset or not found: no helper.
void setNodeCommandSchemas(std::function<const dn::CommandSchema*(const std::string&)> find);
// Under a command node's Options box its options as fields (writing Name=Value lines into `edit` and the input); under
// Steps its prompts in order and Fill In Example. Null when there is nothing to show.
QWidget* commandInputHelper(NodeEditorWindow* editor, dn::nodes::NodeId id, const std::string& command, const std::string& port,
                            QPlainTextEdit* edit, QWidget* parent);

// A script node's code in a window of its own (a proper code editor; one window per node). Double-click on the node,
// or the side panel's Edit in Window.
void openScriptWindow(NodeEditorWindow* editor, dn::nodes::NodeId id);

// A node kind's help: what it does, its inputs and outputs with their types (HTML), shown in a window of its own.
QString nodeKindHelpHtml(const NodeEditorWindow* editor, const std::string& kind);
void showNodeKindHelp(NodeEditorWindow* editor, const std::string& kind);
// What a kind does in a line (our own words; a saved kind's description).
QString nodeKindLine(const std::string& kind);

// NodePluginList: the node kinds by source and the node packs, shown over `parent`.
void showNodePluginList(QWidget* parent, NodeEditorWindow* editor);
// The list's text (tests and the control channel): one line per source with its count, packs with on/off.
QStringList nodeSourcesSummary();
