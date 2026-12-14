// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 67E (docs/commands/batch67_vehicles.md, "67E"): intent op=vehicle, one sentence makes one vehicle. The sentence
// (say=, Chinese or English) is read by core/VehicleIntent.h for the category (24), the form language (16) and the
// package's values said with numbers ("a wedge two-door sports car, wheelbase 2.5 m"); the bridge runs the Vehicle line it
// comes to (in the model's units) and check vehicle_package, vehicle_surface and style_fit (the category's criteria and
// the language's) on what it made, inside the window's plan (one undo step; dry_run=true does it on a copy), and
// answers what was built, heard and assumed and how the checks came out.

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "McpIntentPlace.h"  // IntentHost

namespace dnmcp::vehicle {

QStringList opNames();
QJsonObject intentProperties();
QJsonArray opsDescribed();
QString argumentsError(const QJsonObject& args);
QJsonObject call(const IntentHost& host, const QJsonObject& args);
extern const char* const kInstructions;

}  // namespace dnmcp::vehicle
