// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 71E (docs/commands/batch71_blender_unreal.md, "71E 资产库"): MCP's `assets` tool, on the bridge's side. The asset
// library (built in, the user's own, the document's: objects and blocks, node groups, styles, components, materials;
// poses and pattern pieces later) listed, found by words in Chinese or English, placed at a point seated on the face
// below, and saved. The window does the work (cmd "assets", MainWindowAssets.cpp): list and find read; place and save
// need the Modeling permission.

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::assets {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::assets
