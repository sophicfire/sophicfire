// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 71A (docs/commands/batch71_blender_unreal.md, "71A 送出去"): MCP's `export` tool, on the bridge's side: the chosen
// objects written as glTF (.glb, .gltf) or USD (.usda, .usdz) for Blender, Unreal and other renderers, read back and
// compared at once. The window does the work (cmd "export", MainWindowExport.cpp); Full permission, the user asked once.

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::exporting {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::exporting
