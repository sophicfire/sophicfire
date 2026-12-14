// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Command nodes (docs/commands/nodes.md, section 4 items 1-4): every DNURBS command that can run without a window is a
// node, keyed "cmd:" + its registry id. A node runs its command in a scratch document through the same
// Command / CommandRunner state machine the core tests drive, typing the steps of its template.
//
// A template is lines, each one input to the command:
//   {Port}          the port's value typed (numbers, "x,y,z", Yes/No); a geometry port's objects are picked when the
//                   prompt asks for a curve, or selected and Enter pressed when it asks for objects
//   Name={Port}     sets the option Name to the port's value (Name=Literal: to that text), whatever it was: the option's
//                   value in the prompt is read and its name typed (a switch flips) and, if still different, the value
//                   typed, until they agree
//   anything else   typed as it is ({Port} inside it replaced by the value); an empty line is Enter
// When the lines are used up and the command still asks, Enter is pressed (three times at most); if it still asks, it
// is cancelled and the node fails with the prompt.

#include <string>
#include <vector>

#include "core/nodes/NodeKinds.h"

namespace dn::nodes {

// One command of the registry (registry/commands.json).
struct RegistryEntry {
    std::string id, name, status;
};

// Reads registry/commands.json's text.
std::vector<RegistryEntry> readRegistry(const std::string& json);

// Whether a command becomes a node, and if not why (English; the editor and the card show it).
struct CatalogEntry {
    std::string id, name;
    bool included = false;
    std::string reason;
};
std::vector<CatalogEntry> commandCatalog(const std::vector<RegistryEntry>& registry);

// A command's named inputs and its template (section 4 item 3). Ports listed in `preselect` (geometry, whole list) are
// added to the scratch document and selected before the command starts.
struct CommandRecipe {
    std::string command;
    std::vector<Port> inputs;
    std::vector<std::string> preselect;
    std::vector<std::string> steps;
};
const std::vector<CommandRecipe>& commandRecipes();
const CommandRecipe* recipeFor(const std::string& command);

// The node kind of a command: its recipe's ports, or the generic Geometry / Options / Steps / A-D; outputs Result and
// Message.
NodeKind commandKind(const RegistryEntry& entry);
// Registers a node kind for every command the catalog includes; returns how many.
int registerCommandNodes(const std::vector<RegistryEntry>& registry);

// The user, 2026-12-07: what to write in Options was a guess. The side panel lists the command's options as fields and
// writes them here. The Name=Value lines of an Options text, in order (other lines left out).
std::vector<std::pair<std::string, std::string>> optionLines(const std::string& text);
// The text with option `name` set to `value`: its line replaced (names match ignoring case), else added at the end;
// `value` empty takes its line out (the command's own default). Other lines are kept as they are.
std::string withOptionLine(const std::string& text, const std::string& name, const std::string& value);

// One run of a command in a scratch document.
struct CommandRunResult {
    bool ok = false;
    std::string error;
    std::vector<std::shared_ptr<const ON_Geometry>> made;  // objects it made or changed, in document order
    std::vector<std::string> messages;                     // what it said (its first "Command: ..." line left out)
    std::vector<std::string> warnings;
};
// `ports` gives each named input's value (one value, or the whole list for preselected ports); `steps` is the template.
CommandRunResult runCommand(const std::string& command, const std::vector<Port>& portSpecs, const std::vector<Data>& ports,
                            const std::vector<std::string>& preselect, const std::vector<std::string>& steps, EvalContext& ctx);

}  // namespace dn::nodes
