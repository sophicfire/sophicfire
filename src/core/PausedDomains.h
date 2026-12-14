// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card PAUSEAI: domains paused for AI clients. data/mcp/paused_domains.json, built into
// the core as text (CMake writes generated/core/PausedDomainsData.inc), lists each paused domain (vehicles, clothing,
// shoes) with its commands, MCP tools, check items, style kinds, intent and reference_image ops, guide topics, node
// kinds and asset kinds, and what to do instead. The MCP bridge and the window ask here: what is listed is hidden from
// an AI client's discovery and refused on every MCP path with message(); the user's own use in the app is untouched.
// One place decides: un-pausing a domain is editing that file. Tests of the paused paths themselves set
// DNURBS_PAUSED_DOMAINS_FILE to a file read instead (e.g. {"domains": []}).

#include <string>
#include <vector>

namespace dn::paused {

struct Item {
    std::string name;  // as written in the file (a command's name, a tool's, "vehicle.*" ...)
    std::string id;    // commands: the registry id (its command node is "cmd:" + id)
    std::string why;   // a short reason
};

struct Domain {
    std::string id, title, why, instead;
    std::vector<Item> commands, tools, checkItems, styleKinds, intentOps, referenceImageOps, guideTopics, nodeKinds, assetKinds;
    std::vector<Item> formStyles;  // card FORMUSE: form languages (by id) that belong to the domain (a vehicle-only one)
    // Card 58E: the user dropped the domain (2026-12-11): hidden from the user's interface too (menu items, buttons, tabs,
    // the Form Language window's entries). Typed commands still run, saying the domain is dropped.
    bool hiddenInUi = false;
};

// Every paused domain, read once from the built-in file (or set by setForTest).
const std::vector<Domain>& domains();
// Tests: the domains read from this JSON text instead (empty text: the built-in file again).
void setForTest(const std::string& json);

// The domain a command is in, by its name as typed (any case; leading - _ ! ' dropped) or its registry id; nullptr: not
// paused.
const Domain* commandDomain(const std::string& nameOrId);
bool commandPaused(const std::string& nameOrId);
// The command's name as the file writes it ("Vehicle" for "_-vehicle"); empty when not paused.
std::string commandName(const std::string& nameOrId);

// The other lists, by name (any case).
const Domain* toolDomain(const std::string& tool);
const Domain* checkItemDomain(const std::string& item);
const Domain* styleKindDomain(const std::string& kind);
const Domain* intentOpDomain(const std::string& op);
const Domain* referenceImageOpDomain(const std::string& op);
const Domain* guideTopicDomain(const std::string& topic);
const Domain* assetKindDomain(const std::string& kind);
// Card FORMUSE: a paused form language by its id (any case); nullptr: not paused.
const Domain* formStyleDomain(const std::string& id);
// The first paused form language a text names (its id, or its English or Chinese name as the library has them, any
// case): `name` set to its id. For refusing an AI client's call whatever argument names it (FormStyle Style=, intent
// style=, describe_style name=, a mix, a language's parent ...).
const Domain* formStyleNamedIn(const std::string& text, std::string* name = nullptr);
// A node kind by its key: listed ("vehicle.package"), under a listed prefix ("vehicle.*"), or a paused command's
// command node ("cmd:tools.vehicle").
const Domain* nodeKindDomain(const std::string& key);

// Card 58E: a command or form language of a domain hidden from the interface (hidden_in_ui); nullptr: shown.
const Domain* commandHiddenInUi(const std::string& nameOrId);
const Domain* formStyleHiddenInUi(const std::string& id);
const Domain* nodeKindHiddenInUi(const std::string& key);  // the node editor's library leaves it out
// The line said when the user types a command of a dropped domain: "{name}: {title} is dropped and hidden from the
// interface; the command still runs."; empty when the command is shown.
std::string droppedNotice(const std::string& nameOrId);

// The refusal said to an AI client: "{name} is paused for AI clients ({why}); {instead}".
std::string message(const std::string& name, const Domain& d);
// For a command (its name as the file writes it); empty when not paused.
std::string commandMessage(const std::string& nameOrId);

// The first paused command among lines of commands (run_command's text, a batch, a command file; one command a line,
// its first word the name; lines starting with ; or # are comments); empty: none.
std::string firstPausedCommandIn(const std::string& lines);
// Every paused name of a list, for filtering schemas and listings.
std::vector<std::string> pausedCommandNames();

}  // namespace dn::paused
