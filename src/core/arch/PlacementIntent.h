// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 50D (docs/commands/batch50_components.md "50D", docs/commands/components.md section 9): what an AI client says
// about doors and windows, turned into placements (core/arch/Placement.h).
//
//   - MCP's intent op=openings: "third floor, south facade, 1.2 m from the left corner, full-height window A", "one every
//     3.6 m along this curved wall", "two skylights on the roof", or the same in Chinese ("三层南立面，离左角 1.2 米，
//     落地窗 A", "这面曲墙每 3.6 米一扇", "屋顶上两个天窗"), and / or the same said by arguments (storey=, side=,
//     from_corner=, spacing=, count=, component= ...). The words are read into a Phrase; the arguments win over them.
//     They come to placements on the facade (Level= / Z=, the corner the side starts at, S=), arrays along S, or in
//     plan (X= Y=), each placed with place::place (one undo step, the caller's). When the words leave a choice open
//     (several hosts, several runs looking that way, a type named that several types could be, a round section with no
//     corner to measure from) it is not guessed: the call fails with "ask: ..." and the candidates to say.
//   - read_building's components section: each door and window (placed components and 35A's) with its type and type
//     name, host and placement, and the window-to-wall ratio of each type (overall and side by side).
//   - describe_component in the window: a type as describe() gives it, with where it sits in the library (kind,
//     family, aliases, the types beside it, what it was duplicated from), whether it can be placed and how to say it.
//
// Everything here is DNURBS's own design. Plain C++, no Qt.

#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/ObjectInfo.h"
#include "core/nodes/Json.h"

namespace dn::arch::intent {
struct Answer;
}

namespace dn::place::say {

// What a sentence said. Lengths in the model's units (a length with no unit is in the model's units, except a small
// number in a millimetre model, which is read as metres and noted).
struct Phrase {
    std::optional<int> storey;  // 1: the ground floor
    bool top = false;           // "top floor", 顶层
    std::string side;           // N, S, E, W, NE, SE, SW, NW
    std::optional<double> fromCorner;
    bool fromRight = false;     // measured from the right corner (seen from outside)
    std::optional<double> spacing;
    std::optional<int> count;
    bool roof = false, fullHeight = false, door = false, window = false, curved = false;
    std::optional<double> width, height, sill;
    std::optional<double> storeyHeight;  // "storey height 3.6 m", 层高 3.6 米
    std::string typeWord;  // a library type the words name (facade-french for "full-height", facade-ribbon ...)
    std::string tag;       // "A" of "window A", "窗 A", "A 型窗"
    std::string named;     // a type id or alias written in the words
    std::vector<std::string> read;   // what was read, one phrase each ("storey 3", "side S" ...)
    std::vector<std::string> notes;  // how something was read (units ...)
};
Phrase parse(const Document* doc, const std::string& text, double perMm);

// intent op=openings (its arguments as the intent gives them, op and dry_run taken out).
void run(Document& doc, const json::Value& args, arch::intent::Answer& a);
// The arguments op=openings takes (for the intent's argument check).
const std::vector<std::string>& argumentNames();

// read_building's "components": {"rows": [...], "by_type": [...]} (null when the document has no doors or windows).
Info reading(const Document& doc, int limit = 60);
// Whether the document has placed components (not only 35A's doors and windows).
bool anyPlaced(const Document& doc);

// Every object using a type: 35A doors and windows (component::users) and placed components.
std::vector<ObjectId> usersOf(const Document& doc, const std::string& type);

// describe_component answered with the document: one type ("" lists them all; kind filters), as text.
std::string describe(const Document& doc, const std::string& name, const std::string& kind, bool asJson, bool& error);

}  // namespace dn::place::say
