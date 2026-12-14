// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 23 card B (docs/commands/physics_nodes.md): the NodeEditor's side of the Live Solver. Its side panel gets Play /
// Pause and Reset and a line on how far it has got; while one plays, the editor marks it to step again every frame
// (about 60 a second) until it is at rest; in the viewports a particle of a playing solver can be dragged (grab).

#include <QJsonObject>
#include <QString>

#include "core/nodes/NodeGraph.h"

class NodeEditorWindow;
class QVBoxLayout;
class QWidget;

// The Live Solver's rows in the side panel (nothing for other kinds).
void addPhysicsRows(NodeEditorWindow* editor, dn::nodes::NodeId id, QVBoxLayout* layout, QWidget* body);
// The Live Solver node's own Play / Pause and Reset on the canvas (2026-11-22, the user: the buttons on the node).
bool livePlayOn(NodeEditorWindow* editor, dn::nodes::NodeId id);   // its Play input is on
void liveTogglePlay(NodeEditorWindow* editor, dn::nodes::NodeId id);  // one undo step; says so when Play is linked
void liveReset(NodeEditorWindow* editor, dn::nodes::NodeId id);       // back to where the points start
QString liveProgress(dn::nodes::NodeId id);                           // "1648 particles, 9930 iterations ..."
// Called when the editor has computed everything: playing live solvers that are not at rest step again next frame.
void physicsAfterCompute(NodeEditorWindow* editor);
// Whether a Live Solver of this graph is playing and still moving (the control channel's state, tests).
bool physicsPlaying(const dn::nodes::Graph& graph);
// The control channel's `nodes op=physics id=N action=play|pause|reset|status|grab|release` (grab: particle=i x= y= z=).
// Card 72D: action=step steps=N [seconds=30] runs N iterations now; grab takes near=[x,y,z] (the nearest particle) and
// target=[x,y,z], keep=true adds a hand; release index=k lets one go; answers give residuals per goal kind and the hands.
// Returns what to answer, {"error": ...} when it cannot; empty to answer with the graph's state.
QJsonObject physicsControl(NodeEditorWindow* editor, const QJsonObject& req);
// Grab in the viewports (NodePhysicsGrab.cpp, the app only): a left drag on a particle of a playing live solver pulls
// it along. Installed once on the application.
void installPhysicsGrab(NodeEditorWindow* editor);
