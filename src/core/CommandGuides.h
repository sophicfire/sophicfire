// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 26B (docs/commands/mcp_knowledge.md): the command guides AI clients read through MCP (describe_command,
// find_commands). One English entry per command in data/mcp/command_guides.json, built into the core as text (CMake
// writes generated/core/CommandGuidesData.inc). tests/test_command_guides.cpp runs every entry's example.

#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct CommandGuideOption {
    std::string name;
    std::vector<std::string> values;  // the words it takes, or a kind ("number") for a number
    std::string def;                  // its default
};

// One input given after the example's line: a click at a model point (on an edge, a face or a curve when the prompt
// asks for one: MCP send_input click), objects selected while the command waits ("select": object numbers in the order
// made, or "all": MCP select), a part by index (batch 29C: MCP send_input part=), or text typed ("Enter" presses Enter).
struct CommandGuideStep {
    std::optional<ON_3dPoint> click;
    std::string select;
    std::string text;
    // Batch 29C (docs/commands/mcp_ai_round3.md): a part by index given to the waiting command (MCP send_input part=):
    // {"part": {"object": 0, "edge": 3}}, the object by its number in the order made (as "select"), the kind "face",
    // "edge" or "vertex" and the index list_faces / list_edges / list_vertices give. partObject -1: no part.
    int partObject = -1;
    std::string partKind;
    int partIndex = -1;
};

struct CommandGuide {
    std::string name;
    std::string what;                 // one line
    bool selectFirst = false;         // works on the objects selected before it starts
    std::vector<std::string> inputs;  // what it asks for, in order
    std::vector<CommandGuideOption> options;
    std::vector<std::string> setup;   // command lines that make what the example works on
    std::string select;               // after the setup: "all", "" (nothing), or object numbers "0 2" (in the order made)
    std::string example;              // one line, as typed (run_command)
    std::vector<CommandGuideStep> then;  // inputs after the line, when it needs clicks
    std::string makes;                // what it makes or changes (see the card: the test reads it)
    std::string notes;
    std::string needs;                // "OCCT": works only where DNURBS is built with OCCT (the app is; the core test skips it)
};

// The guides' JSON text: the file named by DNURBS_COMMAND_GUIDES when set (for writing them), otherwise the built-in.
std::string commandGuidesText();
// The guides read from that text (in the file's order); `why` set when the text is not valid.
std::vector<CommandGuide> parseCommandGuides(const std::string& text, std::string* why = nullptr);
// The built-in guides (read once).
const std::vector<CommandGuide>& commandGuides();
// The guide for a command name (case does not matter); nullptr when it has none.
const CommandGuide* findCommandGuide(const std::string& name);
// The whole guide as JSON text (what describe_command answers).
std::string commandGuideJson(const CommandGuide& g);

// What `makes` says, read for checking: the objects added by kind ("closed polysurface" -> 1), how many inputs are
// replaced, or that it only changes things / makes nothing.
struct CommandGuideMakes {
    enum class Kind { Adds, Changes, Nothing, Unreadable } kind = Kind::Unreadable;
    std::vector<std::pair<std::string, int>> added;  // kind (singular), count
    int replaced = 0;                                // inputs deleted (", replacing the input" / "the 2 inputs", "removes 2 objects")
};
CommandGuideMakes readGuideMakes(const std::string& makes);
// An object's kind in the guides' words: point, point cloud, curve, closed curve, surface, closed surface, polysurface,
// closed polysurface, mesh, closed mesh, SubD, closed SubD, text, dot, dimension, hatch, block instance, or the class name.
std::string guideKindOf(const ON_Geometry& g);

}  // namespace dn
