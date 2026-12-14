// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Named selections, named positions, snapshots, notes, document text and the linetype table's own work
// (docs/commands/panels_named.md). Kept in the document and in the 3dm file: the notes in the file's notes (Rhino's
// Notes panel shows them), the document text as the file's document user strings (Rhino's DocumentText), the rest as
// document user strings of DNURBS's own ("DNURBS.*"), because openNURBS has no table for them.
// Saving one is not an undo step; restoring a named position or a snapshot is one step.

#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
using ObjectId = std::uint64_t;

// Where an object stands: its frame (Object::frame), which moves and turns with it.
struct ObjectPlace {
    ON_UUID object = ON_nil_uuid;
    ON_Plane frame = ON_Plane::World_xy;
};

struct NamedSelection {
    std::string name;
    std::vector<ON_UUID> objects;
};

struct NamedPosition {
    std::string name;
    std::vector<ObjectPlace> places;
};

// What a snapshot keeps (section 4, item 3: layers, views, object positions and display modes by default).
struct SnapshotParts {
    bool layers = true;
    bool views = true;
    bool positions = true;
    bool display = true;
    bool selection = false;
};

struct SnapshotLayer {
    std::string layer;  // full name ("Parent::Child")
    bool visible = true;
    bool locked = false;
};

struct Snapshot {
    std::string name;
    SnapshotParts parts;
    std::vector<SnapshotLayer> layers;
    std::vector<ON_3dmView> views;          // one per viewport, in the window's order (filled by the window)
    std::vector<std::string> displayModes;  // the same, each viewport's display mode by name (filled by the window)
    std::vector<ObjectPlace> places;        // every object's
    std::vector<ON_UUID> selection;
};

struct DocumentNotes {
    std::string text;
    bool showOnOpen = false;  // the notes window opens with the file (the file's "notes visible")
    bool html = false;        // kept as read
};

struct NamedItems {
    std::vector<NamedSelection> selections;
    std::vector<NamedPosition> positions;
    std::vector<Snapshot> snapshots;
    DocumentNotes notes;
    std::vector<std::pair<std::string, std::string>> documentText;  // key, value; in order
    double linetypeScale = 1.0;                                       // the linetypes' dashes on the screen, times this
};

// ---- names (any case; '_' for a space too)
int namedSelectionIndex(const Document& doc, const std::string& name);
int namedPositionIndex(const Document& doc, const std::string& name);
int snapshotIndex(const Document& doc, const std::string& name);
// "Selection 01", "Position 01", "Snapshot 01" ...: the first free.
std::string nextFreeName(const std::vector<std::string>& used, const std::string& stem);

// ---- named selections
// Saves `ids` under the name (replacing one of that name). False with `why` for an empty name or no objects.
bool saveNamedSelection(Document& doc, const std::string& name, const std::vector<ObjectId>& ids, std::string* why = nullptr);
// The objects it names that are still there and can be picked; `missing` how many were deleted, `unavailable` how many
// are there but hidden, locked or on a layer that is off.
std::vector<ObjectId> namedSelectionObjects(const Document& doc, int index, int* missing = nullptr, int* unavailable = nullptr);
// Selects them (add: to the selection, else in its place). Returns how many are selected; `missing` as above.
int selectNamedSelection(Document& doc, int index, bool add, int* missing = nullptr);

// ---- named positions
bool saveNamedPosition(Document& doc, const std::string& name, const std::vector<ObjectId>& ids, std::string* why = nullptr);
// Each object it knows put back where it stood (a move and turn from its frame now to the saved one), as one undo step
// "NamedPosition" (or within the step being recorded). Returns how many moved; `missing` how many are gone.
int restoreNamedPosition(Document& doc, int index, int* missing = nullptr);

// ---- snapshots
// The model's part of a snapshot now (layers, every object's place, the selection); views and display modes are the
// window's to fill.
Snapshot captureSnapshot(const Document& doc, const std::string& name, const SnapshotParts& parts);
// Puts the model's parts back (layers' on and lock, the objects' places, the selection) as one undo step "Snapshot".
// `missing`: objects it knows that are gone. Returns whether anything was put back.
bool restoreSnapshotModel(Document& doc, const Snapshot& s, int* missing = nullptr);

// ---- renaming and deleting (kind: 0 selections, 1 positions, 2 snapshots)
bool renameNamedItem(Document& doc, int kind, int index, const std::string& name, std::string* why = nullptr);
bool deleteNamedItem(Document& doc, int kind, int index);

// ---- document text: %<DocumentText("key")>% in a text replaced by its value ("####" for a key not set).
std::string documentTextValue(const Document& doc, const std::string& key, bool* found = nullptr);
void setDocumentText(Document& doc, const std::string& key, const std::string& value);  // empty value: removed
std::string expandDocumentText(const Document& doc, const std::string& text);

// ---- linetypes (the Linetypes panel)
// Dash and gap lengths from text: "5 2", "5,2", "5 -2" (alternately a dash and a gap; signs ignored). False for none or
// a length that is not a positive number.
bool parseLinetypeSegments(const std::string& text, std::vector<double>& out);
std::string linetypeSegmentsText(const ON_Linetype& lt);
// A new linetype added to the table (an undo step of its own when none is recorded); its index, or -1 with `why`.
int addLinetype(Document& doc, const std::string& name, const std::vector<double>& segments, std::string* why = nullptr);
bool renameLinetype(Document& doc, int index, const std::string& name, std::string* why = nullptr);
bool setLinetypeSegments(Document& doc, int index, const std::vector<double>& segments, std::string* why = nullptr);
// How many layers, objects and block members use it.
int linetypeUses(const Document& doc, int index);
// Card PERF-DWG: every linetype's uses at once (one pass over the model), by index.
std::vector<int> linetypeUseCounts(const Document& doc);
// Removed when nothing uses it (the others keep their places; those after it move up one).
bool deleteLinetype(Document& doc, int index, std::string* why = nullptr);

// ---- the file
// The document user strings DNURBS keeps for itself (not document text).
bool isOwnDocumentKey(const std::string& key);
inline constexpr const char* kNamedSelectionsKey = "DNURBS.NamedSelections";
inline constexpr const char* kNamedPositionsKey = "DNURBS.NamedPositions";
inline constexpr const char* kSnapshotsKey = "DNURBS.Snapshots";
inline constexpr const char* kLinetypeScaleKey = "DNURBS.LinetypeScale";
// Writes them into / reads them from the model (notes, document text and the DNURBS keys).
void writeNamedItems(const Document& doc, ONX_Model& model);
void readNamedItems(Document& doc, const ONX_Model& model);
// The encodings (also for tests).
std::string encodeNamedSelections(const std::vector<NamedSelection>& list);
std::vector<NamedSelection> decodeNamedSelections(const std::string& text);
std::string encodeNamedPositions(const std::vector<NamedPosition>& list);
std::vector<NamedPosition> decodeNamedPositions(const std::string& text);
std::string encodeSnapshots(const std::vector<Snapshot>& list);
std::vector<Snapshot> decodeSnapshots(const std::string& text);

}  // namespace dn
