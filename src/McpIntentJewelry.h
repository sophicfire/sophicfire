// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66G (docs/commands/batch66_jewelry_language.md, "66G"): intent op=jewelry, one sentence makes one piece. The
// sentence (say=, Chinese or English) is read by core/JewelryIntent.h for the type (card 66B's 26), the style (the 45
// entries of the jewelry style library), the centre stone (carats or millimetres, its cut), the metal and a ring size;
// the bridge runs the JewelryPiece line it comes to and check jewelry_ready on what it made, inside the window's plan
// (one undo step; dry_run=true does it on a copy), and answers what was built, what was heard, what was assumed and
// whether it can be made (cast, or a hand-fabricated style for hand work).

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "McpIntentPlace.h"  // IntentHost

namespace dnmcp::jewelry {

QStringList opNames();
QJsonObject intentProperties();
QJsonArray opsDescribed();
QString argumentsError(const QJsonObject& args);
QJsonObject call(const IntentHost& host, const QJsonObject& args);
extern const char* const kInstructions;

}  // namespace dnmcp::jewelry
