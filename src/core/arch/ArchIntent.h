// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 35B (docs/commands/arch_objects_semantics.md): what MCP's intent ops for architecture do, in the core (no Qt):
// levels, walls, room, door, window, windows, slab, stair, roof, set, name_many and layout. Each takes the intent's
// arguments (JSON, sizes in the model's units, areas in square metres), makes or changes card 35A's objects through
// core/arch/ArchObject.h and answers what it made and what it measured, with the building's numbers before and after
// (card 35C's semantics: room areas and depth, facade window-to-wall ratios, rooms reached, stairs).
//
// The caller (the window's control channel cmd "arch", src/MainWindowMcpArch.cpp) wraps a call in one undo step, inside
// MCP's plan, so a failure or dry_run takes everything back. A call that fails says why in Answer::error; what it did
// before failing is left for the caller to take back.
//
// Everything here is DNURBS's own design (no other program's tools were looked at).

#include <map>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/nodes/Json.h"

namespace dn::arch::intent {

struct Answer {
    std::string error;                 // empty: done
    std::vector<std::string> lines;    // what was made or changed, and measured
    std::vector<std::string> changes;  // "Office 1 area m2: 12.5 -> 14.1" (the objects' own and the building's)
    std::vector<std::string> notes;    // what the client should know (a requirement not met, a window left out ...)
    std::vector<ObjectId> made;
    bool ok() const { return error.empty(); }
};

// The op names, in the order describe_tool lists them.
const std::vector<std::string>& opNames();
// Runs one op (args: the intent's arguments without "op" and "dry_run").
Answer run(Document& doc, const std::string& op, const json::Value& args);

// ---- pieces (for the ops, layout and tests) ------------------------------------------------------------------------
// The building's numbers an answer compares: "Room Office 1 area m2", "Room Office 1 depth", "S facade wwr",
// "rooms reached", "exits", "Stair 1 risers" ... (as text, rounded as shown).
std::map<std::string, std::string> buildingNumbers(const Document& doc);
// "key: before -> after" for each number that changed, came or went.
std::vector<std::string> numberChanges(const std::map<std::string, std::string>& before, const std::map<std::string, std::string>& after);

// Room volumes: plain closed solids named "Room <name>" standing for a room object (from its floor up to its clear
// height, over its outline) for programs and checks that read rooms as solids. Made by room / layout volumes=true; they
// follow their room at the end of every undo step (ArchObjectUpdate.cpp) and go when it goes.
ObjectId addRoomVolume(Document& doc, ObjectId room, std::string* why = nullptr);
// A room's volume as a solid, without adding it to the model (card IFC writes a room as an IfcSpace with it); null when
// `room` is not a room or its outline does not close.
std::unique_ptr<ON_Brep> roomVolume(const Document& doc, ObjectId room);
void refreshRoomVolumes(Document& doc);
// The user string a volume carries: its room's lasting id.
extern const char* const kVolumeKey;

// Card 37E (core/arch/ArchClash.cpp): what clashes in the building now, one line each: a wall ending inside another
// wall's door or window, a stair running into a wall. Every op's answer gives the ones it brought (notes "clash: ..."),
// check building fails on any.
std::vector<std::string> clashes(const Document& doc);

// Card 59E-2 (core/arch/MassIntent.cpp): op=mass, a curved or non-orthogonal mass as said (say=, or ops= / form=) on
// footprints, and the building on it (building=true, BuildingFromMass).
void massOp(Document& doc, const json::Value& args, Answer& a);
}  // namespace dn::arch::intent
namespace dn::arch::mass::say {
struct Reading;
}
namespace dn::arch::intent {
// Card 61D (core/arch/MassSculpture.cpp): op=mass with a form language (a sculptor's manner said, "塞拉的板做成一个展亭",
// or form_style=ID): made on a plain mass of the size said or the use's. True when it handled the call (made, or asked).
bool sculptureMass(Document& doc, const json::Value& args, const dn::arch::mass::say::Reading& R, Answer& a);

// An object by id (number) or name (any case; a room also by "Room <name>"); 0 with `why`.
ObjectId resolve(const Document& doc, const json::Value& ref, std::string* why);

}  // namespace dn::arch::intent
