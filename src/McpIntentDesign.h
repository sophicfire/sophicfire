// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74D (docs/commands/batch74_design_moves_library.md, "74D"): intent op=design, a vague brief made into a building
// with design intent in one call, the design flow's steps 1-4 (core/arch/DesignFlow.h): the brief read (type, scale,
// site, climate; what was assumed said), a base style, two or three signature moves chosen (find_moves: no conflict, one
// a slot, why each), a mass made for the programme (or host=), and each move run on it with apply_move (values drawn for
// the seed and sized to the mass), all one undo step. The answer: what was read and assumed, the style, each move with
// why and its values, every move's checks on the final building, and the other move sets to build as design options.
// get_guide topic=design_moves gives the whole flow (checks, screenshot, design_options).

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "McpIntentPlace.h"  // IntentHost

namespace dnmcp::design {

QStringList opNames();
QJsonObject intentProperties();
QJsonArray opsDescribed();
QString argumentsError(const QJsonObject& args);
QJsonObject call(const IntentHost& host, const QJsonObject& args);
extern const char* const kInstructions;

}  // namespace dnmcp::design
