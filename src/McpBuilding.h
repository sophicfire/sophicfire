// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35C (docs/commands/arch_objects_semantics.md): MCP's read_building tool and check's building requirements. The
// window reads the building (core/ArchRecognize.h, core/ArchSemantics.h) for the control channel's `building` request
// (MainWindowMcpBuilding.cpp); this file has the tool's definition, its instructions paragraph, its answer's text, and
// the reading of the arguments (shared by the window and check). Kept apart from McpBridge.cpp (a few hook lines there).

#include <functional>
#include <optional>

#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include "core/ArchSemantics.h"

namespace dnmcp::building {

// read_building's definition for tools/list.
QJsonObject tool();
// Its paragraph of the instructions said to the client when it connects.
extern const char* const kInstructions;
// describe_tool's example call and what it does.
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// read_building: asks the window (cmd "building") and answers its sections, rows one a line.
QJsonObject call(const std::function<QJsonObject(const QJsonObject&)>& ask, const QJsonObject& args);

// check's `building` argument: its schema, and reading it (why set when it cannot be read).
QJsonObject checkProperty();
std::optional<dn::arch::BuildingRequirements> requirementsOf(const QJsonValue& v, QString& why);

// The window's side: read_building's arguments (or the judge's request) as a query.
dn::arch::BuildingQuery queryOf(const QJsonObject& req, QString& why);

}  // namespace dnmcp::building
