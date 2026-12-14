// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 27C (docs/commands/mcp_ai_modeling.md): the modeling guide AI clients read through MCP (get_guide, and the same
// topics as MCP resources). English, in data/mcp/modeling_guide.json, built into the core as text (CMake writes
// generated/core/ModelingGuideData.inc). Each topic has short steps and examples written as the MCP tool calls an AI
// client makes; tests/test_command_guides.cpp runs every example in a fresh document.

#include <optional>
#include <utility>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// One MCP call of an example.
struct GuideCall {
    enum class Kind { Run, Select, Click, Text, Key, Object, SelectParts, Part, Nodes, Tool, SetHistory } kind = Kind::Run;
    std::string text;                 // Run: the command line(s); Text: what is typed; Key: Enter, Escape ...
    std::vector<int> objects;         // Select: objects by the order this example made them, from 1 (#1 the first)
    std::string selectWord;           // Select: "all" or "none" instead of numbers
    std::optional<ON_3dPoint> click;  // Click: the model point clicked
    // Object (batch 28A, send_input object=): `objects` holds the one object (by the example's order, from 1) and
    // `text` the curve's end ("start", "end" or empty).
    // SelectParts (batch 29C, select_parts) and Part (send_input part=): `objects` holds the one object (by the example's
    // order, from 1), `text` the kind ("faces", "edges", "vertices" for SelectParts; "face", "edge", "vertex" for Part)
    // and `parts` the indices (one for Part).
    std::vector<int> parts;
    // Card 60A (core/PartNames.h): parts given by name ("top", "side.south|top") instead of indices, in order.
    std::vector<std::string> partNames;
    // Nodes (batch 30D, the MCP tool `nodes`): `text` is the op (add, set, connect, modifier, bake) and `args` its other
    // fields as typed (kind, port, value, out, in, side, mods). Nodes are named by the order this example added them,
    // from 1 (#1 the first): `nodeRefs` holds id, from and to that way, and `objects` the bake's ids.
    std::vector<std::pair<std::string, std::string>> args;
    std::vector<std::pair<std::string, int>> nodeRefs;
    // Tool (cards 35L-0 / 35L-A, {"tool": NAME, "arguments": {...}}): any other MCP tool (plan, view_proportions,
    // set_camera ...), `text` its name and `json` its arguments as written. Examples with these say needs "MCP": the
    // live MCP test runs them (tests/mcp/test_modeling_logic_live.py); the core test leaves them out.
    std::string json;
    // Card 35L-C (docs/commands/ai_modeling_logic.md): SelectParts by a condition instead of indices (`text` the kind,
    // `where` the condition as JSON text, as select_parts takes it); SetHistory (set_history_value): `objects` holds the
    // object (by the example's order), `text` the key and `value` the number.
    std::string where;
    double value = 0;
};

// Card 35L-C: a method's example ends with the often-changed (★) parameter changed once: what it is, the calls that
// change it, and the model afterwards (the test runs them and checks the model again).
struct GuideChange {
    std::string star;                 // what is changed, in words
    std::vector<GuideCall> calls;
    std::string makes;                // the model afterwards (empty: as before)
    std::optional<ON_3dVector> size;  // its size afterwards, when given
};

struct GuideExample {
    std::string what;                 // one line: what it makes
    std::vector<GuideCall> calls;
    std::string makes;                // the whole model at the end, in command_guides' words ("1 closed polysurface")
    std::optional<ON_3dVector> size;  // the model's size at the end (x, y, z), when given
    std::string needs;                // "OCCT": only where DNURBS is built with OCCT (the app is); "MCP": through MCP only;
                                      // "Full" (card 77G): only at the Full permission (it reads a file; the core runs it)
    std::optional<GuideChange> change;  // card 35L-C: the ★ parameter changed once
};

// Cards 35L-0 / 35L-A: a part of a topic with its own steps and examples (get_guide topic=logic/levels reads one).
struct GuideSection {
    std::string name;   // "levels"
    std::string title;  // "Four levels: relations, masses, details, commands"
    std::vector<std::string> steps;
    std::vector<GuideExample> examples;
};

struct GuideTopic {
    std::string name;     // what get_guide takes: "solids"
    std::string title;    // "Solids and Booleans"
    std::string summary;  // one line, in the topic list
    std::vector<std::string> steps;
    std::vector<GuideExample> examples;
    std::vector<std::string> commands;  // commands to read with describe_command
    std::vector<GuideSection> sections;  // cards 35L-0 / 35L-A
};

struct ModelingGuide {
    std::string intro;  // said above the topic list
    std::vector<GuideTopic> topics;
};

// The guide's JSON text: the file named by DNURBS_MODELING_GUIDE when set (for writing it), otherwise the built-in.
std::string modelingGuideText();
ModelingGuide parseModelingGuide(const std::string& text, std::string* why = nullptr);
// The built-in guide (read once).
const ModelingGuide& modelingGuide();
// A topic by name (case does not matter; '-' and ' ' read as '_'); nullptr when there is none.
const GuideTopic* findGuideTopic(const std::string& name);
// What get_guide answers: with no topic the intro and one line per topic; a topic as Markdown text.
std::string guideTopicList();
std::string guideTopicText(const GuideTopic& t);
// Cards 35L-0 / 35L-A: what get_guide answers for "topic" or "topic/section" (a section alone, with the topic's title
// above it); nothing when there is no such topic or section.
std::optional<std::string> guideText(const std::string& name);
// Every example of a topic: its own, then its sections' (in order).
std::vector<const GuideExample*> guideTopicExamples(const GuideTopic& t);
// The MCP resource address of a topic ("dnurbs://guide/solids"), and the topic named by one (nullptr if none).
std::string guideTopicUri(const GuideTopic& t);
const GuideTopic* guideTopicForUri(const std::string& uri);

}  // namespace dn
