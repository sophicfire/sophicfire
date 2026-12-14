// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 57 (docs/commands/batch57_plan.md, "57A 建筑线图"): architectural line drawings made from the model: a plan cut
// at a floor, a section along a cut line, an elevation from one side. A drawing is kept as how it is made (the floor,
// the cut, the side, the scale, what is annotated), never as lines: it is drawn again from the model each time it is
// shown, placed or exported, so it follows the model (as card 51D's diagram views do).
//
// The look is the user's drawing grammar: white ground, black lines, weights by what a line is: cut (0.5 mm, the cut
// faces of walls, columns and slabs filled solid black), seen near (0.25), seen far (0.13), hidden or overhead (0.18
// dashed), ground (0.7); glass cut as thin lines, doors with their leaf and swing, windows as three thin lines. What
// an object is comes from its architecture kind (35A / batch 53), else its building part (45C's "building.part"), else
// it is a plain mass (cut filled light grey).
//
// Card 57B adds what is read off the model and written on the drawing (grids and their bubbles, dimension chains, level
// marks, room names and areas, section marks, the north arrow, the title).
//
// No Qt and no MCP here. Our own code and words; drawing programs only as ideas (drawing conventions are common knowledge).

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn {
class Document;
struct Object;
}

namespace dn::drawings {

// Kept in the document text (JSON; saved in the 3dm, undoable), with card 57C's sheets.
inline constexpr const char* kKey = "DNURBS.Drawings";
// The user text key of objects a drawing was placed as (DrawingView Place=, DrawingSheet Layout=): the drawing's name.
inline constexpr const char* kPlacedKey = "DNURBS.Drawing";

enum class Kind { Plan, Section, Elevation };
std::string kindName(Kind k);                              // plan, section, elevation
std::optional<Kind> kindFromName(const std::string& name);  // those, any case
std::string kindTitle(Kind k);                             // "PLAN  平面", "SECTION  剖面", "ELEVATION  立面"

// Card 57B: what is written on a drawing; each can be switched off.
struct Annotate {
    bool grids = true;   // grid lines (35A grids, else batch 53 columns' grid crossings) with their bubbles
    bool dims = true;    // dimension chains: plan below and left (grid spacing or the facade's openings, then overall);
                         // section and elevation on the right (storey heights, then overall)
    bool levels = true;  // section and elevation: a level mark per level; plan: the floor's level
    bool rooms = true;   // plan: each 35A room's name and area
    bool marks = true;   // plan: where the set's section views cut, with their arrows and numbers
    bool north = true;   // plan: a north arrow
    bool title = true;   // below the drawing: its number, title and scale
    bool operator==(const Annotate&) const = default;
};

struct View {
    std::string name;            // unique in the document, any case ("1F Plan", "Section A")
    Kind kind = Kind::Plan;
    // Plan: the floor ("1F", a level's name, or its number counted from 1 at the bottom; empty: the lowest), or its height
    // in model units; cut `cut` metres above it.
    std::string level;
    std::optional<double> z;
    double cut = 1.2;
    // Section: the cut line in plan; it looks to the left of a -> b. None: through the middle of the building along
    // `axis` ("x": along x, looking north; "y": along y, looking east), at `at` (model units across it; none: the middle).
    std::optional<std::array<ON_3dPoint, 2>> line;
    std::string axis = "x";
    std::optional<double> at;
    // Elevation: the side looked at: south, north, east, west, or degrees (0 = south, anticlockwise).
    std::string facing = "south";
    double depth = 0;            // section, elevation: how far behind the cut / the front to look (model units; 0: all)
    int scale = 100;             // 1:n
    std::vector<std::string> layers;  // full layer names, each with its sublayers; empty: every shown layer
    bool hidden = false;         // the lines hidden behind others, dashed
    bool overhead = false;       // plan: what is above the cut up to the next floor, dashed
    std::string poche = "black"; // the cut faces: black, grey or none (outline only)
    std::string title;           // the title under it (empty: its name and kind)
    int number = 0;              // its number in the title's circle (0: none, or its place on a sheet)
    Annotate annotate;
    bool operator==(const View&) const = default;
};

// ---- what a drawing is made of: lines, fills and words in the drawing's own 2d frame, model units
enum class Pen {
    Cut,       // 0.5: the outline of what the cut goes through
    Near,      // 0.25: seen, near
    Far,       // 0.13: seen, far (and door swings)
    Hidden,    // 0.18 dashed: hidden behind
    Overhead,  // 0.18 dashed: above a plan's cut
    Ground,    // 0.7: the ground line
    Outline,   // 0.35: an elevation's outer silhouette
    Glass,     // 0.18: glass cut, window lines
    Thin,      // 0.13: dimension, level and grid lines, the earth's hatching
    Grid,      // 0.13 dash-dot: grid lines
    Mark,      // 0.5: section marks, the title's rule
};
struct PenStyle {
    const char* name;            // cut, near, far, hidden, overhead, ground, outline, glass, thin, grid, mark
    double width;                // mm on paper
    std::vector<double> dash;    // on, off ... in mm on paper; empty: solid
    ON_Color color;
};
const PenStyle& penStyle(Pen p);

struct Line {
    std::vector<ON_2dPoint> pts;
    bool closed = false;
    Pen pen = Pen::Near;
};
struct Fill {
    std::vector<std::vector<ON_2dPoint>> rings;  // even-odd: a ring inside another is a hole
    ON_Color color = ON_Color::Black;
    std::string what;                            // poche, earth, arrow, mark ...
};
struct Label {
    std::string text;      // UTF-8, one line
    ON_2dPoint at;         // the baseline's anchor (left end, middle or right end by `align`)
    double height = 2.5;   // capital height, mm on paper
    int align = 0;         // 0 left, 1 centre, 2 right
    double angle = 0;      // radians, anticlockwise
    bool bold = false;
    std::string what;      // dim, level, room, grid, title, mark, north
};

struct Drawing {
    View view;
    std::vector<Line> lines;
    std::vector<Fill> fills;
    std::vector<Label> labels;
    ON_BoundingBox box;          // round everything drawn (z 0), model units
    double unitsPerMm = 100;     // model units per millimetre of paper (the scale)
    // The frame: a model point p lands at ((p - origin) . right, (p - origin) . up).
    ON_3dPoint origin = ON_3dPoint::Origin;
    ON_3dVector right = ON_3dVector::XAxis, up = ON_3dVector::YAxis, forward = -ON_3dVector::ZAxis;
    double floorZ = 0, cutZ = 0, groundZ = 0;  // plan: the floor and the cut; section, elevation: the ground
    std::string levelName;       // plan: the floor drawn
    std::vector<std::string> notes;    // what could not be drawn and why
    std::vector<std::string> numbers;  // the main numbers ("1F", "cut 12 objects", "area 812.4 m2")
    int cutObjects = 0, seenObjects = 0;
    double seconds = 0;
    bool ok = false;             // false: nothing could be drawn (`notes` says why)
    ON_2dPoint toDrawing(const ON_3dPoint& p) const;
    double paperWidth() const;   // mm, at its scale
    double paperHeight() const;
};

// The document's levels, bottom first: its 35A levels, else the schedule's floors (51A / 51B).
struct Level {
    std::string name;
    double z = 0;
};
std::vector<Level> levels(const Document& doc);

// A drawing made from the model now. `set`: the other views of its set (a plan marks where their sections cut).
Drawing draw(const Document& doc, const View& v, const std::vector<View>* set = nullptr);

// What an object is drawn as: wall, column, beam, slab, roof, core, glass, frame, door, window, stair, railing,
// curtain, site, room, level, grid, mass, other ("" for objects a drawing leaves out: curves, text ...).
std::string whatOf(const Object& o);

// ---- kept in the document
json::Value viewJson(const View& v);
// Reads the fields `v` has into `out` (the others left as they are). False with `why` for a field it cannot read.
bool parseView(const json::Value& v, View& out, std::string* why = nullptr);

// "1F Plan (plan, 1F, cut 1.2 m, 1:100)".
std::string describe(const View& v);

// Card 57C (core/DrawingSheets.h): what a sheet places and where.
struct SheetItem {
    std::string view;      // a drawing's name (57A), else a diagram view's or diagram sheet's name (51D)
    std::string image;     // or a picture file (PNG, JPG)
    std::optional<ON_2dPoint> at;  // its lower left corner, mm from the paper's lower left; none: laid out
    double width = 0;      // mm: a diagram's or a picture's width (0: a quarter of the paper); a drawing keeps its scale
    std::string caption;   // a picture's or diagram's title under it
    bool operator==(const SheetItem&) const = default;
};
struct SheetDef {
    std::string name;      // unique among the drawings and sheets, any case ("A-101")
    std::string paper = "A1";
    bool portrait = false;
    std::string title;     // the sheet's title in its title block (empty: its name)
    std::string number;    // "A-101" (empty: A-1nn by its place)
    std::string date, author;
    std::vector<SheetItem> items;
    bool operator==(const SheetDef&) const = default;
};
json::Value sheetJson(const SheetDef& s);
// Reads the fields `v` has into `out` (items, when given, replace them). False with `why` for a field it cannot read.
bool parseSheet(const json::Value& v, SheetDef& out, std::string* why = nullptr);
std::string describe(const SheetDef& s);

// The views and (card 57C) sheets of a document.
struct Set {
    std::vector<View> views;
    std::vector<SheetDef> sheets;
    std::string project;   // the title blocks' project
    int findView(const std::string& name) const;   // any case; -1 when none
    int findSheet(const std::string& name) const;
    bool operator==(const Set&) const = default;
};
Set read(const Document& doc);
json::Value setJson(const Set& s);
std::optional<Set> parseSet(const json::Value& v, std::string* why = nullptr);
// Part of the open undo step, else a step of its own named `step`. An empty set removes the text.
void store(Document& doc, const Set& s, const std::string& step = "Drawings");
// A name not used yet by a drawing or a sheet: `base`, else "base 2", "base 3" ...
std::string freeName(const Set& s, const std::string& base);

// Placed into the model (DrawingView Place=): the drawing laid flat in the world xy plane, moved by `offset`, on the
// layer "Drawings::<name>" (made when missing): its lines as curves with their print widths, its fills as solid hatches,
// its words as text. What was placed of this drawing before is taken away first (in the same undo step). The ids added.
std::vector<std::uint64_t> place(Document& doc, const Drawing& d, const ON_3dVector& offset);
// Where Place puts a drawing by default: to the right of everything shown, its bottom on the model's.
ON_3dVector defaultPlace(const Document& doc, const Drawing& d);

}  // namespace dn::drawings
