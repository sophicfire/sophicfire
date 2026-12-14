// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49A (docs/commands/arch_styles.md): MCP's describe_style and find_styles, answered in the bridge itself from the
// built-in style library (core/arch/ArchStyle.h): no window needed, Read Only. run_code reaches them through dn.tool
// and dn.style / dn.styles.
// Card 49F: the window's own styles (the document's and the user's saved ones) are asked for first and found as the
// library's are; find_styles reads how a style is said (core/arch/ArchStylePhrase.h) into styles, weights, a work and
// changes; write_style keeps a style (written, or said in words) in the document or the user's folder; compare_styles
// draws the same masses in several styles side by side (a PNG; the window shows it too).

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::styles {

QJsonArray tools();
// The tool's answer, or nothing when `name` is another tool. `ask` reaches the window (may be empty: the library only).
std::optional<QJsonObject> call(const QString& name, const QJsonObject& args, const std::function<QJsonObject(const QJsonObject&)>& ask = {});

}  // namespace dnmcp::styles
