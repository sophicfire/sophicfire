// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 23, plugins card (docs/commands/plugins.md): running a plugin's command.
//
// A plugin command is a Command like any other: it starts the plugin's script with python3 (the Script Editor's setting)
// and serves the script's calls while it runs. The script talks to DNURBS over a private channel of its own run: two
// pipes (the script writes one JSON request per line on file 3 and reads the answer on file 4; dnurbs_plugin.py does
// this). What it prints goes to the command line. The window polls the command (Command::poll) every 30 ms; a call
// that asks the user (a point, a number, objects, text) shows its prompt on the command line and is answered by the
// user's input. The whole run is one undo step ("Undo <command>"); Escape stops it, and a stopped run, or one that
// ended with an error, leaves nothing behind. Calls beyond the plugin's tier are refused (the script gets an error).

#include <functional>
#include <memory>
#include <string>

#include "core/Command.h"
#include "core/nodes/Json.h"

namespace dn::plugins {

// The command a plugin adds, by its name (its plugin looked up as it starts).
std::unique_ptr<Command> makePluginRun(const std::string& name);

// The folder holding dnurbs_plugin.py, put on the script's import path (the window writes the module out; tests use the
// source tree's src/scripting).
void setHelperFolder(const std::string& folder);
std::string helperFolder();
// The DNURBS version told to scripts (info) and checked against min_dnurbs.
void setDnurbsVersion(const std::string& version);
std::string dnurbsVersion();
// How DNURBS asks the user yes or no (a file a plugin of tier Full reads or writes, a file command it runs): the window
// shows a message box; without it the answer is no.
void setConfirm(std::function<bool(const std::string& title, const std::string& question)> ask);

// ---- geometry in the API's simple JSON forms (docs/commands/plugins.md, section 6)
// {"type": "point"|"points"|"line"|"polyline"|"circle"|"curve"|"surface"|"mesh"|"3dm", ...}. Nullptr and `why` when it
// cannot be made.
std::unique_ptr<ON_Geometry> geometryFromJson(const json::Value& v, std::string* why = nullptr);
// An object's geometry in the simplest form that keeps it (anything else as "3dm": openNURBS bytes in base64).
json::Value geometryToJson(const ON_Geometry& g);
// "point", "points", "curve", "surface", "polysurface", "mesh", "subd", "annotation" or "other".
std::string kindWord(const ON_Geometry& g);

}  // namespace dn::plugins
