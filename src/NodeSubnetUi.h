// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 23, node editor card G (docs/commands/nodes.md, 子网): the window's side of subnets and saved subnet nodes. The
// canvas's right-click menu gets Make Subnet, Open, Explode, Save as My Node and Unlock; the side panel gets a subnet's
// name and its ports to rename, a saved node's details, and inside a subnet the name and type of a Subnet Input or
// Output; Save as My Node asks for the name, category, description, colour and version.

#include <optional>

#include "NodeEditor.h"

class QMenu;
class QVBoxLayout;
class QWidget;

void addSubnetMenu(NodeEditorWindow* editor, QMenu* menu, dn::nodes::NodeId at);
void addSubnetInspectorRows(NodeEditorWindow* editor, dn::nodes::NodeId id, QVBoxLayout* layout, QWidget* body);
// The Save as My Node dialog for this node (filled from the subnet, or the saved node it was unlocked from); none when
// cancelled. `useHere` is the dialog's "use the saved node here" switch.
std::optional<NodeEditorWindow::AssetInfo> askAssetInfo(NodeEditorWindow* editor, dn::nodes::NodeId id, bool* useHere);
// Asks and saves (the menu's and the panel's Save as My Node...).
void saveSubnetAsAsset(NodeEditorWindow* editor, dn::nodes::NodeId id);

// ---- card 44F: a saved node's parameters
class QTableWidget;
// The dialog's table of the inputs inside that can be parameters (assetParamCandidates): one row each, Show ticked for the
// ones in `chosen` (those first, in their order), with its name, label, group, description, min, max and default to edit.
QTableWidget* assetParamTable(const dn::nodes::Graph& inner, const std::vector<dn::nodes::AssetParam>& chosen, QWidget* parent);
// The ticked rows as parameters, top to bottom.
std::vector<dn::nodes::AssetParam> assetParamsFromTable(const QTableWidget* table);
// Moves the current row up (-1) or down (+1).
void moveAssetParamRow(QTableWidget* table, int by);
// The side panel's parameter panel of a saved node (groups, labels, fields by type and range, descriptions, Reset).
void addAssetParamRows(NodeEditorWindow* editor, dn::nodes::NodeId id, const dn::nodes::SubnetAsset& a, QVBoxLayout* layout, QWidget* body);
