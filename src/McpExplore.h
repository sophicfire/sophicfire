// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72C (docs/commands/batch72_node_ecosystem.md, "72C 设计空间"): MCP's `explore` tool, on the bridge's side. The AI
// and the user search a design space together with an Evolutionary Solver node of the node editor (sliders or gene pools
// into Genome, the objectives into Fitness, optionally what to draw into Show and extra numbers into Metrics):
// op=run finds the Pareto front of several objectives (NSGA-II) or draws a generation of candidates; op=pick marks the
// user's picks (an interactive generation is bred from them; a Pareto round starts from them); op=list and op=cluster read
// the catalogue of solutions (filtered, clustered, a sheet of thumbnails); op=restore switches the graph to one;
// op=to_options and op=to_asset keep them as design options (51C) or an asset (71E). The window does the work (cmd
// "explore", MainWindowExplore.cpp and ExploreUi.cpp). list reads; the others need Modeling.

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::explore {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::explore
