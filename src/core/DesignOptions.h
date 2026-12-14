// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 51C (docs/commands/batch51_light_bim.md, "51C 设计选项"): design options, several schemes kept in one file.
//
// An option group ("Tower mass") has options (A, B, C), each a set of objects; one option of a group is the primary one
// and takes part in the model (shown, counted by the schedule and the floor areas, drawn by diagrams); the others are
// hidden but kept. Objects in no group are shared by every scheme (the site, the context, a podium).
//
// Where it is kept: the groups, their options in order and which one is primary are DNURBS's own data, the document
// text DNURBS.DesignOptions (JSON, undoable with changeDocumentText). An option's objects are the objects on its layer,
// "Design Options::<group>::<group> <option>" (or a sublayer of it; layer names are unique in a document, so an option's
// layer carries its group's name), so Rhino opening the file sees the schemes as sublayers, the primary one on and the
// others off. An object put into an option remembers the layer it came from (its user text
// DNURBS.OptionHome) and goes back there when it is taken out or its option is accepted; its colour stays as it was (an
// object drawn by its layer's colour is given that colour while it sits on the option's layer).
//
// One level of groups for now: no options inside options (noted for later in the plan).
//
// Every edit here is part of the caller's undo step (begin one around it); accept() asks nothing: the window and the
// command confirm before calling it.
//
// Our own design and code; BIM software only as an idea.

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/Document.h"
#include "core/nodes/Json.h"

namespace dn::options {

constexpr const char* kTextKey = "DNURBS.DesignOptions";
constexpr const char* kRootLayer = "Design Options";
constexpr const char* kHomeKey = "DNURBS.OptionHome";

struct Option {
    std::string name;
    std::string layer; // its layer's own name ("Tower mass A")
    std::string home;  // the layer (full name) its objects mostly came from: where an object with no home of its own goes
    std::string note;  // a line about it (a Wedge variant's values, the AI's description)
    bool operator==(const Option&) const = default;
};

struct Group {
    std::string name;
    std::string layer;  // its layer's own name under the root layer
    std::vector<Option> options;
    std::string primary;  // the primary option's name
    bool operator==(const Group&) const = default;
    int primaryIndex() const;
    int find(const std::string& option) const;  // any case; -1 when none
};

struct Set {
    std::vector<Group> groups;
    int find(const std::string& group) const;  // any case; -1 when none
    bool operator==(const Set&) const = default;
};

// ---- reading and writing
Set read(const Document& doc);
std::string write(const Set& s);
// Kept in the document (part of the open undo step, else a step of its own named `step`).
void store(Document& doc, const Set& s, const std::string& step = "Design Options");

std::string groupLayerPath(const Group& g);
std::string optionLayerPath(const Group& g, const Option& o);
// A name fit for a layer: no "::", trimmed, not empty.
std::string cleanName(const std::string& name);

// ---- which option an object is in
struct Where {
    int group = -1, option = -1;
    bool shared() const { return group < 0; }
};
// By its layer: the option's layer or a sublayer of it.
Where whereIs(const Document& doc, const Set& s, const Object& o);
// The option layers (with their sublayers) of one option, by index.
std::set<int> optionLayers(const Document& doc, const std::string& group, const std::string& option);
// Shared, or in its group's primary option: what the schedule, floor areas and analyses count.
bool inModel(const Document& doc, const Object& o);
bool inModel(const Document& doc, const Set& s, const Object& o);
// The same as a test made once (the layers worked out up front): shared or primary. Null when the document has no
// options (everything counts). The schedule (core/arch/Schedule.h) and the floor areas count through it.
std::function<bool(const Object&)> modelFilter(const Document& doc);
// One option's scheme: its own objects, the shared ones and the other groups' primary options (a column of the
// comparison; the same numbers the Schedule panel shows once that option is primary).
std::function<bool(const Object&)> optionFilter(const Document& doc, const std::string& group, const std::string& option);
// Card OPT-AREA: where every object is, the layers worked out once (for many objects). Null when the document has no
// options (everything shared).
std::function<Where(const Object&)> whereFn(const Document& doc);
// The objects of one option, in document order.
std::vector<ObjectId> members(const Document& doc, const std::string& group, const std::string& option);

// ---- edits (inside the caller's undo step)
// A group with these options (made when missing; options it lacks added at the end). The first option is primary when
// the group is new. False with `why` for an empty or clashing name.
bool createGroup(Document& doc, const std::string& group, const std::vector<std::string>& options, std::string* why = nullptr);
// A new option at the end of a group (named after the next free letter when `name` is empty); its name, or empty and `why`.
std::string addOption(Document& doc, const std::string& group, const std::string& name = {}, std::string* why = nullptr);
// Puts objects into an option (group and option made when missing; the first option of a new group is primary). Each
// remembers the layer it came from. Objects already in another option of any group move. How many moved.
int put(Document& doc, const std::string& group, const std::string& option, const std::vector<ObjectId>& ids, std::string* why = nullptr);
// Takes objects out of their options: back to the layer they came from (else their option's home, else the current
// layer), shared again. How many.
int takeOut(Document& doc, const std::vector<ObjectId>& ids);
// Makes an option primary: its layer shown, the group's others hidden. When the current layer was one of the group's
// option layers, the new primary's becomes current. False with `why` when there is no such group or option.
bool setPrimary(Document& doc, const std::string& group, const std::string& option, std::string* why = nullptr);
// Works in an option: primary, and its layer current (what is made next goes into it).
bool workIn(Document& doc, const std::string& group, const std::string& option, std::string* why = nullptr);
// Renames an option (and its layer).
bool renameOption(Document& doc, const std::string& group, const std::string& option, const std::string& to, std::string* why = nullptr);

// What accepting would delete: the other options' objects (the window and the command say so before asking).
struct AcceptPlan {
    bool ok = false;
    std::string why;
    std::string group, option;
    int keep = 0;                                    // objects of the accepted option
    std::vector<std::pair<std::string, int>> drop;   // the other options and their object counts
    int dropCount() const;
};
AcceptPlan planAccept(const Document& doc, const std::string& group, const std::string& option);
// Accepts an option: its objects become ordinary (back on the layers they came from), the other options' objects are
// deleted, the group, its layers (and the root layer when it is left empty) go.
AcceptPlan accept(Document& doc, const std::string& group, const std::string& option);
// Deletes one option and its objects (the group keeps the rest; a group left with no option goes).
AcceptPlan planDeleteOption(const Document& doc, const std::string& group, const std::string& option);
bool deleteOption(Document& doc, const std::string& group, const std::string& option, std::string* why = nullptr);

// Geometry baked into an option (a Wedge variant, the AI's scheme): each added on the option's layer. The ids.
std::vector<ObjectId> bake(Document& doc, const std::string& group, const std::string& option,
                           const std::vector<std::shared_ptr<const ON_Geometry>>& geometry, const std::string& note = {});

// At the end of every undo step (a step-end hook): a mass floor (51A) whose masses sit in one option (shared masses, a
// podium, aside) goes into that option too (with its low-headroom part). Nothing is done when the document has no options.
void follow(Document& doc);

// ---- comparing
struct Column {
    std::string option;
    bool primary = false;
    int objects = 0;
    double volume = 0;      // m3, the closed masses
    // From the schedule (core/arch/Schedule.h, compute with optionFilter): the scheme with this option primary, the
    // shared objects in too, so the numbers are the ones the Schedule panel shows when it is primary.
    double floorArea = 0;   // m2, GFA (the low part left out)
    double lowArea = 0;     // m2
    int floors = 0;         // floor rows
    double footprint = 0;   // m2, the plan union of every floor
    std::optional<double> far;  // with a site
    bool hasFloors = false;
    double height = 0;      // m, the option's masses' top over their bottom
    // Card 52C: the structure layouts in the scheme (schedule's structure rows, summed) and the 52B deviation of the
    // option's own layout (its summary dot), -1 when none.
    bool hasStructure = false;
    double memberLength = 0;  // m
    int nodes = 0, panels = 0, panelsNotFlat = 0, members = 0;
    double deviation = -1;    // percent
};
struct Table {
    std::string group;
    std::vector<Column> columns;
    // Rows (label, unit, a value per column as text, the change from the primary as text: "" for the primary or none).
    struct Row {
        std::string key, label, unit;
        std::vector<double> values;
        bool integer = false;
    };
    std::vector<Row> rows;
};
Table compare(const Document& doc, const std::string& group);
json::Value tableJson(const Table& t);
std::string tableText(const Table& t);  // one line a row, for the command line and MCP
std::string tableCsv(const Table& t);
std::string numberText(double v, bool integer = false);  // "12 480", "3.5"
std::string deltaText(double v, double primary, bool integer = false);  // "+1 200", "-3.5", "" when equal

// The comparison sheet: one tile an option, the same view and style, the shared objects drawn as context and the
// option's own as the masses, its key numbers in the text band (the primary marked).
struct SheetOptions {
    const DiagramStyle* style = nullptr;
    DiagramView view;
    int columns = 0;  // 0: one row up to four, then about square
};
DiagramRequest comparisonRequest(const Document& doc, const std::string& group, const SheetOptions& o = {});

// For the side-by-side window: the layers to show and hide while drawing one option of a group alone.
Document::LayerOverride drawingOverride(const Document& doc, const std::string& group, const std::string& option);

// A line about every group ("Tower mass: A (primary, 12 objects), B (9), C (11)"), for the command line and MCP.
std::string summary(const Document& doc);
json::Value setJson(const Document& doc);

}  // namespace dn::options
