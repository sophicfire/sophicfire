// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 23, plugins card (docs/commands/plugins.md): plugins people install themselves.
//
// A plugin is a folder in the user plugins folder (`plugins/` in the settings folder) holding `plugin.json` and Python
// files. Its manifest names it (id, name, version, author, description), the oldest DNURBS it runs in, its permission
// tier (read, modeling or full) and what it adds: commands (a Python script each, with an optional icon of its own,
// shown on the Plugins toolbar tab and in the Plugins menu) and node kinds (.dnnode files, the script-kind format of the
// node editor). Only Python, run out of process with the computer's own python3; no compiled plugins.
//
// The tier says which calls of the plugin API a run may make (callAllowed): read sees the model and asks the user;
// modeling also adds, changes and deletes objects and runs commands; full also runs the commands that read or write
// files and reads and writes files itself, each time after asking the user.

#include <optional>
#include <set>
#include <string>
#include <vector>

namespace dn::plugins {

constexpr const char* kManifestFile = "plugin.json";
constexpr const char* kManifestFormat = "dnurbs-plugin";

enum class Tier { Read = 0, Modeling = 1, Full = 2 };
// "read", "modeling", "full"
const char* tierKey(Tier t);
std::optional<Tier> tierFromKey(const std::string& key);
// The tier in the interface's words (translated): "Read", "Modeling", "Full".
std::string tierTitle(Tier t);
// What a tier lets a plugin do, one line (translated).
std::string tierSummary(Tier t);

// A command a plugin adds.
struct PluginCommand {
    std::string name;     // typed on the command line (letters, digits, _; starting with a letter)
    std::string label;    // the button's tooltip and the menu item ("Random Points in Box"); the name when not given
    std::string script;   // the Python file run, relative to the plugin's folder
    std::string icon;     // an SVG or PNG in the plugin's folder (empty: a lettered placeholder)
    std::string tooltip;  // a longer line for the button (the label when not given)
    bool toolbar = true;  // a button on the Plugins toolbar tab
    bool menu = true;     // an item in the Plugins menu
};

struct Manifest {
    std::string id;           // "random-points" (lowercase letters, digits, . _ -)
    std::string name;         // "Random Points"
    std::string version;      // "1.0.0"
    std::string author;
    std::string description;
    std::string minDnurbs;    // the oldest DNURBS version it runs in ("0.0.1"; empty: any)
    Tier tier = Tier::Modeling;
    std::vector<PluginCommand> commands;
    std::string nodes;        // a folder in the plugin's folder holding .dnnode files ("nodes"; empty: none)
};

// Reads a manifest's text. Problems that keep it from loading make it false (`problems` says why); smaller ones (a
// field of the wrong kind that has a default) are added to `problems` too, and it is still true.
bool parseManifest(const std::string& text, Manifest& m, std::vector<std::string>& problems);
// Compares dotted versions number by number ("0.10" > "0.9"); missing parts count as 0.
int compareVersions(const std::string& a, const std::string& b);

// A plugin as found in the plugins folder.
struct Plugin {
    Manifest manifest;
    std::string folder;
    bool enabled = true;   // turned on in the Plugin Manager
    bool loaded = false;   // its manifest was read and it runs in this DNURBS (false: only listed, with problems)
    std::vector<std::string> problems;  // shown in red
    std::vector<std::string> commands;  // the names of its commands that are usable (taken by nothing else)
    std::string nodePack;  // the node pack its node kinds are in ("Plugin: <name>"; empty: none)
};

// Reads every folder in `folder` that holds a plugin.json (sorted by name). `disabled`: the ids turned off. A command
// whose name DNURBS or an earlier plugin already has is left out with a problem. Remembers the result (plugins()).
std::vector<Plugin> scanPlugins(const std::string& folder, const std::set<std::string>& disabled,
                                const std::string& dnurbsVersion);
const std::vector<Plugin>& plugins();
// The plugin that adds a command (by its name, any case), and the command; nullptr when none does.
const Plugin* pluginOfCommand(const std::string& name, const PluginCommand** command = nullptr);
const Plugin* findPlugin(const std::string& id);
// Turns a plugin on or off in the remembered list (the window keeps the setting).
void setEnabled(const std::string& id, bool on);

// Copies a plugin's folder (one holding plugin.json, or holding one such folder) into `pluginsFolder/<id>`. Its id, or
// empty and `why`. An installed plugin of the same id is replaced only when `replace` is set.
std::string installPlugin(const std::string& from, const std::string& pluginsFolder, bool replace, std::string* why = nullptr);
// The folder in `from` (itself or a folder directly in it) that holds a plugin.json; empty when none does.
std::string pluginRoot(const std::string& from);
// Reads the manifest at a plugin folder (for showing it before installing).
bool readManifestAt(const std::string& folder, Manifest& m, std::vector<std::string>& problems);

// ---- tiers
// The tier a call of the plugin API needs ("scene", "add", "command", "read_file" ...). Unknown calls need Full.
Tier tierOfCall(const std::string& call);
// Whether a plugin of `tier` may make the call; when not, `why` says so in the user's words.
bool callAllowed(Tier tier, const std::string& call, std::string* why = nullptr);
// Whether a command reads or writes files (Open, Save, Export, Import ...): a plugin runs it only in tier Full and
// after asking. The window can add its own (its registry's file commands).
bool commandTouchesFiles(const std::string& name);
void addFileCommands(const std::vector<std::string>& names);

}  // namespace dn::plugins
