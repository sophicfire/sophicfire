// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 34D (docs/commands/ai_freeform.md, 硬表面): MCP's `intent` tool, the hard-surface ops: groove (a parting line cut
// along a curve over several faces, its lips filleted, chamfered or blended G2), recess (a flat face pressed in or a pad
// raised, drafted walls, the rim and floor finished), boolean (union or difference with the seams filleted in the same
// step), fillet_chain (the edges round a face, or a tangent chain, with a radius spread along it), mirror_feature (a
// rib or a boss with its hole put again across a plane) and round_corners (a curve's corners as arcs or
// curvature-continuous blends). Each runs the commands of core/commands/HardSurfaceCommands.h (Groove, Recess,
// FilletChain, MirrorFeature) or the Boolean and FilletCorners commands, inside the window's plan: ONE undo step, a
// failing step takes it all back, dry_run=true leaves the model as it was. The answers carry what the commands measured
// (the groove's width and depth, the recess's depth, the new faces' smallest radius and their seams' G0 / G1 / G2,
// core/SurfaceQuality.h) and, for mirror_feature, `check symmetry`.
//
// Kept apart from McpBridge.cpp with its own table, as McpIntentFreeform.cpp (34B) and McpIntentSubD.cpp (34C).

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "McpIntentPlace.h"  // IntentHost

namespace dnmcp::hard {

QStringList opNames();
QJsonObject intentProperties();
QJsonArray opsDescribed();
QString argumentsError(const QJsonObject& args);
QJsonObject call(const IntentHost& host, const QJsonObject& args);
extern const char* const kInstructions;

}  // namespace dnmcp::hard
