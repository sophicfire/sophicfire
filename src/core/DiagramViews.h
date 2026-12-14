// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 51D (docs/commands/batch51_light_bim.md, "51D 活的图解视图"): live diagram views. A diagram view is a saved
// object: what kind of drawing (a plan cut at a level, a section along a cut line, an axonometric, an elevation, the
// storyboard's step massing (41C), the node graph's analysis sheets (41D), the schedule's number card (51B), the
// structure's quick-number card (52D), a design option comparison (51C)), how it is drawn (a diagram style,
// data/diagram_styles, any of them), what is drawn (layers, which design option) and its title and caption. Several are
// kept by name ("南立面虚实", "三层平面功能"). A sheet puts several views in a grid under a title band. Diagrams, not
// construction drawings: no dimension chains, no title blocks.
//
// Views and sheets are kept in the document text DNURBS.DiagramViews (JSON; saved in the 3dm, undoable). Drawing one
// gives a DiagramSheet (core/Diagram.h) made again from the model each time, which is what makes it live: the window
// (src/DiagramViewsWindow.h) draws again a second after the model stops changing; MCP's diagram op=view exports them.
//
// The default for hidden edges in a view is none: the grammar's black dashes mean "the step before", and a mass's
// hidden edges drawn the same way read as a ghost. A view can ask for them very light grey (hidden=light) or as its
// style draws them (hidden=style).
//
// No Qt and no MCP here. Our own code and words; BIM programs only as ideas.

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/nodes/Json.h"

namespace dn {
class Document;
struct Object;
}

namespace dn::dviews {

inline constexpr const char* kKey = "DNURBS.DiagramViews";

enum class Kind { Plan, Section, Axon, Elevation, Steps, Analysis, Schedule, Structure, Options };
std::string kindName(Kind k);  // plan, section, axon, elevation, steps, analysis, schedule, structure, options
std::optional<Kind> kindFromName(const std::string& name);  // those, any case
const std::vector<std::string>& kindNames();
// "PLAN  平面", "SECTION  剖面" ...: the kind's own title (upper-case English, two spaces, the Chinese).
std::string kindTitle(Kind k);
// Whether the kind draws the model's geometry (plan, section, axon, elevation): layers and design options apply.
bool drawsModel(Kind k);

struct View {
    std::string name;            // unique in the document, any case ("三层平面功能")
    Kind kind = Kind::Axon;
    std::string style;           // a diagram style's id or name (empty: the default)
    std::string title, caption;  // the tile's band; empty: made from the kind, the name and the numbers
    // What is drawn (plan, section, axon, elevation; the schedule card's option too):
    std::vector<std::string> layers;  // full layer names ("Massing", "Site::Trees"), each with its sublayers; empty: all shown
    std::string group, option;   // a design option drawn as if primary (empty: the model as it is, primary options)
    // Plan: the floor ("3F", a level's name, or its number counted from 1 at the bottom); or a height in model units.
    std::string level;
    std::optional<double> z;
    double cut = 1.2;            // plan: the cut, metres above the floor
    // Section: the cut line in plan (it looks to the left of a -> b); none: through the middle, looking north.
    std::optional<std::array<ON_3dPoint, 2>> line;
    ON_3dVector from = ON_3dVector::UnsetVector;  // axon, steps, options: where the eye is (unset: the style's)
    std::string facing = "south";  // elevation: south, north, east, west (the side looked at), or degrees (0 = south, anticlockwise)
    std::string hidden = "none";   // none (default), light (very light grey), style (as the style draws them)
    std::string look;              // steps, options, analysis: axon (default) or plan
    std::vector<int> frames;       // steps: the storyboard frames, from 0 (empty: every built one)
    std::string system;            // structure: one system's cards (empty: every layout)
    bool all = false;              // schedule card: every number
    bool zh = false;               // cards: labels in Chinese
    int columns = 0;               // steps, options, analysis: tiles in a row (0: the style's)
    bool operator==(const View&) const = default;
};

struct Sheet {
    std::string name;
    std::string title, caption;      // the sheet's band (empty title: the name)
    std::vector<std::string> views;  // view names, in order
    int columns = 3;                 // a row is this many style tiles wide
    bool operator==(const Sheet&) const = default;
};

struct Set {
    std::vector<View> views;
    std::vector<Sheet> sheets;
    int findView(const std::string& name) const;   // any case; -1 when none
    int findSheet(const std::string& name) const;
    bool operator==(const Set&) const = default;
};

// ---- kept in the document
Set read(const Document& doc);
json::Value setJson(const Set& s);
std::optional<Set> parseSet(const json::Value& v, std::string* why = nullptr);
// Part of the open undo step, else a step of its own named `step`. An empty set removes the text.
void store(Document& doc, const Set& s, const std::string& step = "Diagram views");

json::Value viewJson(const View& v);
// Reads the fields `v` has into `out` (the others left as they are: a change names only what changes). False with `why`
// for a field that cannot be read (an unknown key, a kind, a facing, a hidden mode).
bool parseView(const json::Value& v, View& out, std::string* why = nullptr);
json::Value sheetJson(const Sheet& s);
bool parseSheet(const json::Value& v, Sheet& out, std::string* why = nullptr);

// A name not used yet: `base`, else "base 2", "base 3" ...
std::string freeName(const Set& s, const std::string& base);

// ---- drawing
// What the core cannot do itself: the node graph's analysis sheets (the window's, MainWindowDiagramAnalysis.cpp).
struct Sources {
    std::function<DiagramSheet(const View&, std::string* why)> analysis;
};

struct Drawn {
    DiagramSheet sheet;
    std::vector<std::string> notes;   // what could not be drawn, and why
    std::vector<std::string> problems;  // the grammar's checks (core/Diagram.h checkDiagram), "<view>: ..."
    std::vector<std::string> numbers;   // a line of the main numbers when the view has some ("3F 1,280 m2")
};

// One view, made again from the model. `number` is the tile's number for a one-tile view (0: 1).
Drawn draw(const Document& doc, const View& v, const Sources& src = {}, int number = 0);
// A sheet: its views drawn and put in a grid (each cell as wide as a whole number of the style's tiles) under the
// sheet's title band. Views it names that are gone are noted and left out.
Drawn drawSheet(const Document& doc, const Set& s, const Sheet& sh, const Sources& src = {});

// The drawings put together (also used by drawSheet): each cell scaled to span a whole number of `unit`-wide columns,
// rows filled left to right, a cell with several tiles labelled with `labels[i]` above it. The band: title, caption, a rule.
DiagramSheet compose(const std::vector<DiagramSheet>& cells, const std::vector<std::string>& labels, const std::string& title,
                     const std::string& caption, const DiagramStyle& style, int columns);

// The style a view draws with: its own (or the default), with the hidden edges as the view asks. Kept for the program's
// run (sheets point at it).
const DiagramStyle& viewStyle(const View& v);

// Card 58A (batch46 L06): `base` with its hidden edges as asked: "none" (not drawn), "light" (very light grey, thin and
// solid, not the black dashes of the step before) or "style" (as the style draws them: `base` itself). Kept for the
// program's run. Also what MCP's diagram op=draw draws with (hidden=; none by default, light for storyboard steps).
const DiagramStyle& styleWithHidden(const DiagramStyle& base, const std::string& hidden);

// A print of what the views draw from (objects, their geometry, layers and their switches, roles, the design options,
// the schedule, the storyboard, the views themselves): the window draws again only when it changed.
unsigned long long signature(const Document& doc);

// The floors a plan can be cut at (labels bottom first, with their heights in model units), from the schedule.
std::vector<std::pair<std::string, double>> floors(const Document& doc);

// For lists: "三层平面功能 (plan, 3F, cut 1.2 m)".
std::string describe(const View& v);
std::string describe(const Sheet& s);

}  // namespace dn::dviews
