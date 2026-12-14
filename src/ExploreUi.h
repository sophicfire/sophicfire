// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72C (docs/commands/batch72_node_ecosystem.md, "72C 设计空间"): the Explore window of an Evolutionary Solver node
// (core/nodes/Explore.h). Three tabs:
//   - Pareto: a search with several objectives (NSGA-II); the front shown as an objective-space scatter (any two
//     objectives on the axes) and as parallel coordinates (an axis a column); clicking a point or a line switches the
//     graph to that solution (one undo step).
//   - Interactive: a generation of thumbnails drawn from one fixed view (no renderer); clicking one picks it, Breed makes
//     the next generation from the picks.
//   - Catalogue: every solution kept (parameters, objectives, metrics, thumbnail), filtered by conditions ("Area >
//     1000"), clustered (colours), restored, saved as design options (51C) or as an asset (71E).
// The control channel's `explore` (MCP's explore tool) does the same with op=run|list|pick|cluster|restore|to_options|
// to_asset|clear, and op=ui for tests and pictures.

#include <QImage>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>
#include <vector>

#include "core/nodes/Explore.h"
#include "core/nodes/NodeGraph.h"

class NodeEditorWindow;
class ON_Geometry;

// What the main window lends the Explore window: a solution saved as an asset of the user's library (the key, or empty
// and `why`). Null: the window offers no Save as Asset.
struct ExploreHooks {
    std::function<QString(const QString& name, const std::vector<std::shared_ptr<const ON_Geometry>>& geometry, const QStringList& tags,
                          const QString& description, QString* why)>
        saveAsset;
};
ExploreHooks& exploreHooks();

class ExploreWindow;
// The Explore window of a solver node (made once per editor and node; shown and raised when `show`).
ExploreWindow* showExploreWindow(NodeEditorWindow* editor, dn::nodes::NodeId solver, bool show = true);
// The same window as a plain widget (tests).
class QWidget;
QWidget* showExploreWidget(NodeEditorWindow* editor, dn::nodes::NodeId solver, bool show = true);

// The control channel's explore request (waits for a run to end). {"ok": false, "error": ...} when it cannot.
//   op=run mode=pareto|interactive [population generations seed count mutation show objectives=[{name, goal}] from_picks]
//   op=pick ids=[...] [add breed count mutation restore]
//   op=list [filter cluster round picked front limit image]
//   op=cluster [k filter seed]
//   op=restore id=
//   op=to_options ids=[...] [group]
//   op=to_asset id= [name]
//   op=clear
//   op=ui tab=pareto|interactive|catalogue [click=<entry id>] [pick=<entry id>]: shows the window (tests, pictures);
//         grab=true gives the window's picture.
QJsonObject exploreRequest(NodeEditorWindow* editor, const QJsonObject& req);

// The solver node an explore request means: id= (a number), else the only Evolutionary Solver of the graph shown.
dn::nodes::NodeId exploreSolver(NodeEditorWindow* editor, const QJsonObject& req, QString* why);

// A sheet of thumbnails (one cell an entry: its picture, "#id", its first metrics, a band in its cluster's colour).
QImage exploreSheet(const dn::nodes::explore::Catalogue& c, const std::vector<int>& ids, int columns = 0, const QString& title = {});
// The colour of cluster `i` (the same in every view).
QColor exploreClusterColour(int i);
