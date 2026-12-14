// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 61A (docs/commands/batch61_form_styles.md): MCP's `intent` tool, op=form_style. A solid made again in a form
// language (hard surface, organic hard surface, abstract sculpture: data/form_styles, or one written as JSON): the
// window runs the language's operations with the move executor (core/FormMoves.h), each operation its own undo step,
// and answers what each step did (done, skipped, a gap with what is missing, failed and why), the commands it ran and
// how the result meets the language's recognition criteria (check style_fit). dry_run=true runs them on a copy and
// changes nothing. On a result of an earlier run it makes it again from the hidden shape (params= and steps= changed).
//
// Kept apart from McpBridge.cpp with its own table, as McpIntentHard.cpp (34D).

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "McpIntentPlace.h"  // IntentHost

namespace dnmcp::formstyle {

QStringList opNames();
QJsonObject intentProperties();
QJsonArray opsDescribed();
QString argumentsError(const QJsonObject& args);
QJsonObject call(const IntentHost& host, const QJsonObject& args);
extern const char* const kInstructions;

}  // namespace dnmcp::formstyle
