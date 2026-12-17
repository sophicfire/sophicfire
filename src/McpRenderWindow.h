// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-RENDER (docs/commands/render_window.md): MCP's `render_window` tool, on the bridge's side: the render
// window (three.js in the system web view) opened, its scene code set or read, its picture looked at, pictures and videos
// written. The window does the work (cmd "render_window", MainWindowRenderWindow.cpp).

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::renderwindow {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
extern const char* const kSfHelp;  // what `sf` gives a scene (get_scene's answer, the guide)
// The tool's answer, or nothing when `name` is another tool.
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::renderwindow
