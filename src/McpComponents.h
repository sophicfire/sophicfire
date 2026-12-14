// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 50A (docs/commands/components.md): MCP's describe_component. Card 50D: answered by the window when one is there
// (control channel cmd "component", read only: the document's own types too, where a type sits in the library, whether
// it can be placed), else from the built-in library (core/arch/ComponentType.h). run_code reaches it through
// dn.tool('describe_component', {...}).
// Card 50D also: the intent op=openings arguments' descriptions (merged into the intent tool) and find_commands' paragraph
// on how to say where doors and windows go.

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dn {
class Document;
}

namespace dnmcp::components {

// Card 50D: the window's side (control channel cmd "component", read only): {name, kind, format} -> {ok, text, error}.
QJsonObject windowAnswer(const dn::Document& doc, const QJsonObject& req);

QJsonArray tools();
// The tool's answer, or nothing when `name` is another tool. `ask` asks the window (may be empty: the library only).
std::optional<QJsonObject> call(const QString& name, const QJsonObject& args,
                                const std::function<QJsonObject(const QJsonObject&)>& ask = {});
// Card 50D: intent op=openings's arguments (merged into the intent tool's schema).
QJsonObject intentProperties();
// Card 50D: find_commands' paragraph for words about doors, windows, skylights, components and placing them ("" none).
QString hintForQuery(const QString& query);
extern const char* const kInstructions;

}  // namespace dnmcp::components
