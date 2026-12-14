// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 51B (docs/commands/batch51_light_bim.md, "51B 实时明细表"): the live area schedule. One table worked out from the
// model, read the same way by the Schedule panel (src/SchedulePanel.h), MCP's `schedule` tool and the exports:
//   - floors, bottom first: the mass floors 51A cut (core/arch/Floors.h, floorAreas: counted area, low headroom apart),
//     35A rooms on levels with no mass floor (their areas), and floor plates tagged with a programme role
//     (Diagram.Role "program:res" ...: the Floors 45C's arch.building gives, or any flat plate the user tags);
//   - gross floor area (GFA), low-headroom area, the footprint (the plan union of every floor), the site's area (a
//     closed curve or flat plate picked as the site, kept in the file; or the one object with the "lot" role, or named
//     Site), floor area ratio (FAR = GFA / site), coverage (footprint / site), each use's share (35A rooms' `use`, a
//     plate's programme), what is left unassigned;
//   - targets kept in the file (document text DNURBS.Schedule): FAR, coverage, GFA, any floor's area, a use's share;
//     each checked: passing, or by how much it is over or under ("FAR 2.80 over 2.50 by 0.30").
// Everything is in square metres whatever the model's units (46A's rule: a millimetre and a metre model give the same
// numbers). Cheap: it reads what the last cut and the last 35A update stored; nothing is cut again here.
//
// For card 51D (live diagram views) the entry point is card(): the schedule laid out as a diagram tile in the grammar
// (core/Diagram.h's items: function greys and magenta, red only for what is over), which a diagram sheet can take as one
// of its tiles; cardSheet() puts it on a sheet of its own (diagramSvg() writes it, src/DiagramPaint.h paints it).
//
// Our own code and words; no other program's schedules or formats were looked at.

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/Document.h"
#include "core/nodes/Json.h"

namespace dn::arch::schedule {

inline constexpr const char* kKey = "DNURBS.Schedule";  // the document text the site and targets are kept in

// ---- targets and the site (kept in the file)
struct Bound {
    std::optional<double> lo, hi;
    bool any() const { return lo || hi; }
    bool operator==(const Bound&) const = default;
};

struct Targets {
    Bound far;       // floor area ratio
    Bound coverage;  // percent of the site
    Bound gfa;       // m2
    Bound floor;     // m2, every floor (hi: "no floor over 2000 m2")
    std::vector<std::pair<std::string, Bound>> uses;  // a use's key ("res", "off" ... or the use as written) -> percent of GFA
    bool any() const;
    bool operator==(const Targets&) const = default;
};

struct Settings {
    std::string site;  // the site object's lasting id ("" none: the lot or the object named Site, when there is one)
    Targets targets;
    bool operator==(const Settings&) const = default;
};

Settings settingsOf(const Document& doc);
json::Value settingsJson(const Settings& s);
// Reads {"site": "...", "targets": {"far": {"max": 2.5}, "coverage": [null, 40], "floor": 2000, "uses": {"residential":
// [60, 70]}}}: a bound as {"min", "max"}, [min, max] (null for an open end) or a number (the most). Use names are taken
// as uses() keys them. False with `why` for what cannot be read.
bool parseSettings(const json::Value& v, Settings& out, std::string* why = nullptr);
bool parseBound(const json::Value& v, Bound& out, std::string* why = nullptr);
// Changes them as an undoable change (part of the open undo step, or a step of its own named `step`).
void setSettings(Document& doc, const Settings& s, const std::string& step = "Schedule");

// An object's area in plan as a site (m2): a closed curve's inside, a flat plate's up-facing faces; none when it is not
// one (an open curve, a solid with no flat top).
std::optional<double> siteArea(const Document& doc, ObjectId id);

// A use's key: "res" for residential, housing, apartment, 住宅 ...; "off" office; "com" retail, shop, commercial; "pub"
// public, lobby, culture; "edu" school; "trn" transport, parking; "her" heritage; anything else as written (lower case).
std::string useKey(const std::string& use);
// Its label in English or Chinese (the diagram style's programme labels; others as written).
std::string useLabel(const std::string& key, bool zh = false);

// ---- the table
struct UseArea {
    std::string key;
    double m2 = 0;
    double share = 0;  // percent of GFA (the whole table's; a floor's: of that floor)
};

struct FloorRow {
    std::string label;        // "3F", the level's name
    double z = 0;             // model units
    double m2 = 0;            // counted area (clear height enough)
    double lowM2 = 0;         // low headroom, apart
    int pieces = 1;
    std::string source;       // "mass" (51A), "rooms" (35A), "plates" (a programme role)
    std::vector<UseArea> uses;  // by use (rooms, plates); the rest of m2 is unassigned
    std::vector<ObjectId> objects;  // the slabs, rooms or plates it was read from
};

struct Check {
    std::string id;           // "far", "coverage", "gfa", "floor", "use:res"
    std::string label;        // "FAR", "Coverage", "GFA", "Floor area", "Housing share"
    Bound bound;
    std::optional<double> value;  // none: cannot be worked out (no site picked)
    bool ok = true;           // passes (or cannot be checked)
    double over = 0;          // past the most (> 0) or short of the least (< 0), in the check's unit
    std::string unit;         // "", "%", "m2"
    std::string where;        // floor: the floors over ("3F, 4F")
    std::string text;         // "FAR 2.80 over 2.50 by 0.30"
};

struct Table {
    std::string units;        // the model's ("mm")
    double metre = 1000;      // model units in a metre
    std::vector<FloorRow> floors;  // bottom first
    double gfa = 0, low = 0, footprint = 0;  // m2
    std::optional<double> site;              // m2
    std::string siteName;     // the site object's name, or "lot", "picked"
    ObjectId siteId = 0;
    bool siteAuto = false;    // found (the lot, the object named Site), not picked
    bool siteGone = false;    // picked, but no longer there (or not a closed plan shape)
    std::optional<double> far, coverage;     // coverage in percent
    std::vector<UseArea> uses;               // largest first
    double unassigned = 0;    // GFA no use was given (m2)
    std::vector<Check> checks;
    int failing = 0;
    Targets targets;
    std::vector<std::string> notes;
    // Card 52C: the structures StructureLayout drew (read from their summary objects' user text), one row a system.
    struct StructureRow {
        std::string system, name;
        double lengthM = 0;
        int nodes = 0, panels = 0, notFlat = 0, members = 0;
        double leaveMm = 0;   // card 52D: roughly how deep the structure is (0: not said)
        int outOfRange = -1;  // card 52D: checks out of their common range (-1: not worked out)
        std::string quick;    // card 52D: "leave about 450 mm; every check within the common range"
    };
    std::vector<StructureRow> structure;
    // Card 59F: the curtain walls BuildingFromMass made (their pieces' building.curtain totals, one a building): the
    // glass and spandrel areas and the panels by 52D's flatness rule.
    struct CurtainRow {
        int buildings = 0, panels = 0, flat = 0, coldBent = 0, curved = 0;
        double glassM2 = 0, spandrelM2 = 0, maxWarpMm = 0;
        int objects = 0;      // batch 53E: curtain wall objects counted with them (ArchCurtainWall, ArchFromBuilding)
    };
    std::optional<CurtainRow> curtain;
    // Batch 53E: the architecture objects' components (core/arch/ArchObject.h): how many of each, the beams' and
    // railings' length, the curtain walls' area (glass and spandrels). Lengths in m, areas in m2.
    struct ComponentsRow {
        int columns = 0, beams = 0, railings = 0, curtainWalls = 0, stairs = 0;
        double beamM = 0, railingM = 0, curtainM2 = 0;
    };
    std::optional<ComponentsRow> components;
    const FloorRow* largest() const;
};

// Card 51C: only the primary design options and the shared objects count (core/DesignOptions.h); the objects of the
// hidden options are left out.
Table compute(const Document& doc);
// Card 51C: only what `counts` takes (one design option's scheme: core/DesignOptions.h, optionFilter; the comparison
// table's columns).
Table compute(const Document& doc, const std::function<bool(const Object&)>& counts);

// Every number of the table under a lasting key ("gfa", "far", "coverage", "site", "low", "floors", "footprint",
// "use:res", "floor:3F" ...), for telling what changed from one table to the next.
std::map<std::string, double> numbers(const Table& t);
struct Change {
    std::string key;
    double before = 0, after = 0;
    std::string text;         // "+320 m2", "-0.12", "+2.1 %"
};
// What changed past rounding (areas by 0.05 m2, FAR by 0.005, shares by 0.05 points); keys that came or went too.
std::vector<Change> changes(const Table& before, const Table& after);

// Numbers as shown: "12,480" (areas), "2.31" (FAR), "38.4" (percent).
std::string areaText(double m2);
std::string farText(double v);
std::string percentText(double v);

// ---- for MCP and files
json::Value toJson(const Table& t);
// The table as CSV: a section of numbers (name, value, unit, target, status), then one row per floor with its uses.
std::string csv(const Table& t);

// ---- the card (51D's entry point)
struct Flash {
    double alpha = 0;         // 0..1: the row's red wash (a number this step changed)
    std::string delta;        // written beside it ("+320 m2"); empty: none
    double deltaAlpha = 1;
};
struct CardOptions {
    double width = 300;
    bool all = false;         // every number (otherwise the main six, the uses and the floor chart)
    bool panel = false;       // drawn in the window's panel: no title band, a "more" line to click
    bool zh = false;          // labels in Chinese
    std::string title;        // the band's title (card only)
    std::map<std::string, Flash> flash;  // by numbers() key
};
struct CardLayout {
    DiagramTile tile;         // at (0, 0), its items in sheet units
    double height = 0;
    // Places to click (panel): "more" (show all / fewer), "site" (pick one), "targets" (set them).
    std::vector<std::pair<std::string, ON_BoundingBox>> hot;
};
// `style` gives the paper, ink and programme colours (a dark panel passes a copy with its own paper and ink).
CardLayout card(const Table& t, const DiagramStyle& style, const CardOptions& o);
// The card on a sheet of its own (for SVG, PNG, PDF).
DiagramSheet cardSheet(const Table& t, const DiagramStyle& style, const CardOptions& o);

}  // namespace dn::arch::schedule
