// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45C (docs/commands/procedural_architecture.md, 45C): a building by rule from a mass or a footprint with a height.
// Storeys (ground, typical and top storeys of their own heights), floor slabs, cores placed along the plan's middle
// line, facades divided into bays with windows of a type chosen per facade (punched, French with a balcony, curtain wall,
// ribbon, shopfront), balconies and canopies, a setback above a storey, parapets and a flat or pitched roof (45A). Every
// part comes back as its own solid per storey, its faces described (facade orientation, bay), ready for exploded axons,
// programme stacks and facade sunlight. Plain C++ and openNURBS, no Qt.

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "core/UrbanPlan.h"
#include "core/arch/ComponentType.h"
#include "opennurbs.h"

namespace dn::arch::building {

using Pt = ON_2dPoint;
using Ring = std::vector<Pt>;
using Region = dn::urban::Region;

struct Input;
struct Building;

// The rules. Lengths in metres (converted with `unit`, model units per metre); 0 for a length, ratio or count means
// "by the function" (see presets in the .cpp and the 45C section of the doc).
struct Rules {
    double unit = 1;                    // model units per metre
    std::string function = "auto";      // residential, office, retail, mixed (retail below, homes above), mixed-office
    int storeys = 0;                    // 0: from the mass (its storeys attribute, else its height)
    double groundHeight = 0, typicalHeight = 0, topHeight = 0;
    double slab = 0.3;
    double coreShare = 0;               // share of a typical floor taken by cores (0: by function and height)
    double coreSpacing = 36;            // most distance between cores along the plan's middle line
    double bayWidth = 0;                // 0: 3.6 homes, 8.4 offices
    double windowRatio = 0;             // window-to-wall ratio per bay (0: 0.35 homes, 0.6 offices)
    std::string window = "auto";        // auto, punched, french, curtain, ribbon, shopfront, none, or per side: "S=french N=punched"
                                        // card 74C4: open (no enclosure on that side: columns at the bays carry the floors and
                                        // the roof, a rail on the upper storeys), "N=open S=open" or all
    double sill = 0.9;
    double wall = 0.3;                  // wall thickness
    std::string balconies = "auto";     // auto (homes, facades turned south-east to south-west, every other bay), all, alternate, staggered, none
    double balconyDepth = 1.5;
    double canopyDepth = 2.0;           // over shopfronts and the entrance (0: none)
    int setbackAbove = 0;               // storeys from here up step back (0: none; -1: the top storey, -2 the top two)
    double setbackDepth = 3;
    std::string setbackSides = "all";   // all, or the sides: "S", "N E", "front" (the mass's facing)
    std::string roof = "flat";          // flat (with parapet), or a 45A roof type: hip, gable, shed, hip-and-gable, half-hip, flat-top, mansard
                                        // card 74G: or barrel (a vault) or butterfly over a plan near a rectangle
    double parapet = 1.1;
    double pitch = 30;
    std::string detail = "full";      // full (frames, mullions, U-shaped balustrades) or simple (glass only: whole districts)
    // Card 46E: homes split into units (inner walls, a corridor or a lobby, stairs in the cores).
    std::string units = "auto";       // auto (homes, in full detail), on, off
    double unitArea = 0;              // aimed for, square metres (0: 85)
    double corridor = 1.6;            // corridor width
    std::string access = "auto";      // auto (by the plan), point, double (corridor in the middle), single (along the north)

    // Card 49A (docs/commands/arch_styles.md): what a style adds. Everything off by default: a building without a style
    // is exactly as before. Lengths in metres, as above.
    struct Composition {
        int baseStoreys = 0;          // the base of a three-part facade (base, body, cornice): storeys
        double baseHeight = 0;        // or a height: the storeys whose top is at most this high (0: by storeys)
        std::string baseWindow;       // a window type for the base ("" as the rule)
        double baseProjection = 0;    // the base's wall stands out of the body's by this
        bool stringCourse = false;    // a band over the base
        double cornice = 0;           // a cornice at the roof standing out by this (0: none)
        double corniceHeight = 0.7;
        int atticStoreys = 0;         // storeys over the body with their own small windows
        std::string atticWindow;
        bool symmetry = false;        // odd bay counts: a middle bay on every facade, the entrance in it
        std::string ends = "none";    // none, solid (the end bays without windows), piers (pilasters at the facade's ends)
        bool verticalAlign = false;   // one window width per facade over all storeys: the windows stand above each other
        std::string corners = "auto"; // auto, window (the end windows run to the corner), solid (a wide pier at each corner)
        double windowShape = 0;       // punched windows' height over width (0: by the window ratio)
        // Card 74G: the head of punched windows, French windows and doors: none (square), round, segmental, pointed, ogee,
        // tudor or horseshoe;
        // the wall's hole, the frame and the glass follow the arch.
        std::string windowArch;
    } comp;
    struct MassOp {
        std::string op;               // pilotis, cantilever, carve, stagger, courtyard; 59A's forms below
        int storeys = 1;              // pilotis: open storeys; cantilever: storeys under the overhang
        double depth = 0;             // cantilever: overhang; carve: into the plan; courtyard: the ring's depth; pilotis: glass line set in
        double width = 0;             // carve: along the facade
        std::string sides = "all";    // cantilever: which sides overhang
        std::string corner = "SE";    // carve: which corner
        int from = 0, to = -1;        // carve: storeys from .. to (-1: the top)
        int every = 2;                // stagger: storeys per shifted block
        double shift = 0;             // stagger: how far alternate blocks slide along the plan's long side; pixel: alternate storeys
        // Card 59A (docs/commands/batch59_curved_architecture.md, core/arch/MassForm.h): the forms that are not boxes:
        // twist, lean, taper, pyramid, inverted, bend, round, ramp, pull, pixel, stack, path. True geometry (sloped
        // faces sloped, twist a twisted ruled surface); Building Rules cuts its storeys out of it. Angles in degrees.
        double angle = 0;             // twist (total, or per storey with per=storey), lean, bend (total), stack (turn per box)
        std::string per = "total";    // twist: total or storey
        std::string about = "centre"; // twist, taper: the axis at the centre, or at a corner or side (NE, S ...)
        std::string toward;           // lean, bend, ramp, pull, pixel (sun, view): a compass word or a bearing in degrees
        double scale = -1;            // taper, pyramid, inverted: the top's size against the foot (-1: the op's own)
        double radius = 0;            // round: corner radius; bend: radius (0: from the angle); path ring: centre-line radius
        std::string shape;            // round: corners, capsule, ellipse, curve; path: ring, snake, curve
        double slope = 0;             // ramp: rise over run (1:12 = 0.0833)
        double low = -1;              // ramp, pull: the low end's height (-1: from the slope; pull: a quarter of the height)
        double walkable = 1.0 / 12;   // ramp, pull: the steepest slope still called walkable
        double cell = 0, across = 0;  // pixel: cell size along the long side and across (0: 6 m; across 0: as cell)
        int seed = 1;                 // pixel: random choices
        double share = -1;            // pixel: share removed at random; stack: the least share resting on the box below
        std::string rule;             // pixel: random, sun, view, cells, push (several, space or / between)
        std::string cells;            // pixel: the cells removed by hand, i:j:k / i:j:k
        double push = 0;              // pixel: how far pushed cells stand out
        std::string colours;          // pixel: bright, pastel, mono, none, or #rrggbb/#rrggbb
        std::string by = "random";    // pixel: colours by random, storey or column
        int count = 0;                // stack: boxes
        double length = 0, amplitude = 0, waves = 0, gap = 0;  // path: snake length, sway, waves; ring's gap in degrees
        std::string along;            // bend: "path" bends along the Path curve
        std::string mode = "true";    // twist, lean, taper, bend: true geometry, or stepped (each storey upright)
        // Card 59D: pull's warped roof: the plan's corners' heights as shares of the top ("SW=0.1 NE=1 SE=0.45"; a
        // corner not named from the plane through the named ones' rule): a hyperbolic paraboloid, not a plane.
        std::string heights;
        double tilt = 0;              // card 59D: stack: each box above the first leans this many degrees (alternating)
        // Card 75C: from a style's massing (not asked for by hand): fitted to a mass too low for it (a twist eased to
        // 45° a storey, said) instead of refused.
        bool fromStyle = false;
    };
    std::vector<MassOp> massing;
    // Card 59D (docs/commands/batch59_curved_architecture.md "59D"): a style's massing.form, the mass made a curved
    // or broken form after the ops (core/arch/MassFlow.h): flow, blob, ribbon, shell, plate, crumple, ruled, shards, capsules;
    // empty or "none": none. Lengths in metres; the rest shares or counts (unset: -1 or 0, the kind's own default).
    struct FormSpec {
        std::string kind;          // flow, ruled, blob, ribbon, shell, plate, crumple, shards, capsules, none
        int sections = 0;          // flow, crumple: sections lofted (0: 5)
        double round = -1;         // flow, ribbon, shell, crumple, ruled: plan corner radius in metres (-1: by kind)
        double swell = 0;          // flow: the middle sections this share wider (less than 0: a waist)
        double sway = 0;           // flow: metres the sections drift sideways (toward), as a bow
        double waves = 0;          // flow: sway's half waves up the height (0: 1)
        double ends = -1;          // flow (card 59G): the long side's two ends this share of the crest's height (-1: 1)
        double top = -1;           // flow, ruled: the top section's size against the foot (-1: 1; ruled 0.7)
        double softness = -1;      // blob: 0 hard edges .. 1 round as a pebble (-1: 0.5)
        int blocks = 0;            // blob: blocks the plan is cut into (0: 3)
        double variation = -1;     // blob, shards, capsules: how much the parts differ (0..1)
        double amount = -1;        // crumple: how crumpled (0..1)
        double fold = -1;          // crumple: big faceted folds (0..1)
        double billow = -1;        // crumple: big soft billows over the whole (0..1)
        double panel = 0;          // crumple: panel size in metres (0: a fourteenth of the form)
        double rise = -1;          // shell: the crown over the mass's height (share); ribbon: the band's top (share)
        double edge = -1;          // shell: the edges' arches as a share of the rise
        int supports = 0;          // shell: supports round the plan (0: 4)
        double nudge = -1;         // shell: toward the compression-only form (0..1)
        double thickness = -1;     // ribbon, shell: metres
        double width = -1;         // ribbon: the band's width against the plan's depth
        double twist = 0;          // ribbon, ruled: degrees
        int count = 0;             // shards: blades; capsules: capsules round a core a storey
        double angle = -1;         // shards: the most a blade leans (degrees); capsules: their turn
        double overshoot = -1;     // shards: how far blades run past the plan (share of its length)
        double size = 0;           // capsules: a capsule's length in metres (0: 4)
        int cores = 0;             // capsules: cores (0: by the plan)
        int seed = 1;
        std::string toward;        // flow sway, ribbon start, shards' lean: a compass word or bearing
    } form;
    std::string grounding = "flush";  // flush, plinth (a raised base platform under the building)
    double plinthHeight = 0.6, plinthMargin = 1.5;
    // Card 73B: the facades (N E S W, by their outward bearing) whose walls are pieces of their own (kind "wall-W" ...),
    // so a style's materials.wall_by_side gives each its material; empty: one wall piece a storey, as before.
    std::set<std::string> wallSides;
    // Card 73C: short posts under the building (grounding pilotis with a post height under a storey's): it stands this
    // high (metres, 0.3 to 2.2) on posts at the bays, on a deck reaching `deck` past the walls (metres, or by facade
    // "W=2.2 S=1.0"; empty: 0.3), steps up at the entrance. 0: pilotis as before (open storeys).
    double postHeight = 0;
    std::string deck;
    // Card 73C: the roof reaching further on some sides than its overhang ("W=2.4 S=1.0", metres from the walls),
    // its slopes carried on down; the ridge moved off the middle by `ridgeOffset` metres (+ north, or east when the
    // ridge runs north-south), the eaves level, the shorter side steeper.
    std::string roofCover;
    double ridgeOffset = 0;
    // Card 74G: 举折, a pitched roof's slopes sagging between ridge and eaves (0: straight .. 1), as Chinese, Japanese and
    // Korean roofs.
    double roofCurve = 0;
    // Card 74G: the roof type came from a style (not set by hand): on a tall building (nine storeys or more) a style's
    // gable, half-hip or shed roof is made a hip (a house's roof on a tower reads wrong), said in the notes.
    bool roofByStyle = false;
    // Card 73C: the balconies' and decks' rails: solid (as before), bars (posts and a handrail) or lattice (diagonal
    // slats, cells `railCell` metres).
    std::string balconyRail = "solid";
    double railCell = 0.18;
    // Card 73D: hidden: the slabs stop inside the walls, which run the storeys' whole height (a rendered wall shows no
    // floor lines); shown: as before.
    std::string slabEdge = "shown";
    std::string colonnade = "none";   // none, entrance (a portico in front of the middle bays), front (the entrance facade), all (round the ground storey),
                                      // court (card 65C: a gallery round each court)
    double colonnadeDepth = 2.0;      // how far out the columns stand
    double columnSize = 0.5;          // their diameter
    int colonnadeStoreys = 1;         // how many storeys high
    bool colonnadeUnder = false;      // front: the storeys above run out over it to the columns (an arcade, 骑楼), the
                                      // colonnade's storeys set back by its depth; else the columns stand out in front
    double overhang = -1, fascia = -1;  // pitched roofs (-1: 0.5 and 0.2)
    // Card 49B (docs/commands/style_components.md): the style's components, as its elements.list names them (component
    // type ids or aliases: "ionic", "dougong", "quoins" ...). Building Rules puts the ones it knows into the portico,
    // the gallery, the facades, the cornice, the roof and the plinth (core/arch/StylePlace.h); empty: none, as before.
    std::vector<std::string> elements;
    bool elementsFull = true;  // card 49B: the components in full detail (flutes, leaves, tile rolls) when detail is full;
                               // false: their simple reading (Building Rules with Detail auto over more than two buildings)
    // Card 50A (docs/commands/components.md): where the window types' frames come from. Each window word (punched,
    // french, door, curtain, ribbon, shopfront, lattice) is the component type facade-<word> (door: facade-entrance),
    // found by this (null: the library). 50C gives it a document's own types.
    // Card 50C: it is also asked for the names the Window input (and a facade's window attribute) gives that are no
    // window word: a facade window type by its id ("facade-curtain", a document's duplicate "my-curtain") or a 49B
    // alias; such a type's layout rule (punched, french, curtain, ribbon, shopfront, lattice) places it and its own
    // frame is used. Null: the library's types and aliases.
    std::function<dn::component::TypePtr(const std::string& id)> types;
    // Card 50C: each window's frame and glass a piece of its own (Part::Frame, kind "component") that knows its type
    // and where it stands (Piece::component), so it can be baked as a component placed on its mass. Off: as before.
    bool windowComponents = false;
    // Card 59C (docs/commands/batch59_curved_architecture.md, 59C): on a mass that is no upright prism (Input::masses, or a
    // style's 59A forms) the walls are the mass's own surface cut per storey (true: sloped where it slopes, twisted,
    // curved) or each storey an upright prism of its mid-storey section (upright: as before 59C). Windows on curved and
    // sloped walls are flat panels on the chord of the surface (flat) or follow it (follow). Ramp: the slabs slope at
    // this rise over run toward `rampToward` (a compass word or a bearing; 0: level).
    std::string walls = "true";
    std::string panels = "flat";
    double ramp = 0;
    std::string rampToward = "N";
    // Card 59F (docs/commands/batch59_curved_architecture.md, "59F"): the facade. auto: a curtain wall when no window
    // type is asked for (the Window rule auto, the mass's own window attribute empty) and the building has 10 storeys or
    // more, is 30 m high or more, is offices or public, or its mass is not an upright box (sloped, twisted or curved
    // facades); windows on the rest, as before. curtainwall: a curtain wall on every facade (a facade's own window type
    // and party walls stay as they are). windows: as before 59F.
    std::string facade = "auto";
    struct Curtain {
        double module = 1.5;             // mullions this far apart along the true surface (metres)
        std::string system = "unitized"; // unitized (slim even frames) or stick (strong mullions, transoms nearly flush)
        double fins = 0;                 // vertical fins out from the mullions this far (metres; 0: none)
        double mullion = 0;              // the mullions' width (metres; 0: the system's own)
        bool doubleSkin = false;         // 49B's double skin: a second glass skin out by its gap, walkways at the slabs
        std::string grid = "auto";       // auto (along principal curvature lines where that gives more flat panels), storey (upright lines), curvature
        bool planarize = false;          // 59B: each storey's panels made flat by moving their corners along the surface's normal
        // Card 48D: where the mullions go. module: every `module` along the facade (the default); dynamic: the upright
        // lines of a dynamic symmetry armature (core/DynamicSymmetry.h) on the facade, stronger mullions, the spans
        // between them divided near the module; not symmetric unless the armature is.
        std::string division = "module";
        std::string root = "auto";       // the root rectangle (phi, root2 ... 3:2, a ratio); auto: the facade's own width over its height
        std::string armature = "basic";  // basic, mad, stacked, rebated, overlapping, overlapping_mad, theme, reciprocals, whirling, side_by_side
        std::string pick;                // 48D pick terms: the upright lines picked (empty: all of the armature's); a picked point (rest_L.eye_UR) places the entrance
    } curtain;
    // Card 65B (docs/commands/batch65_arch_style_quality.md, "65B"): a style's signature moves (core/arch/StyleMoves.h),
    // set by ArchStyle's toRules from the style's moves layer. When set, build() hands the making over to it: it runs
    // the moves on the rules first (mass and plan moves become massing ops), makes the building with `make`, then runs
    // the rest on the building's pieces (walls, skins, roofs), keeping their parts, storeys and kinds. Null: none.
    std::function<Building(const Input& in, const Rules& rules, double tol, const std::function<Building(const Input&, const Rules&)>& make)> moves;
    bool massMoves = true;  // false: the mass is given as it is (BuildingFromMass): the mass and plan moves are left out, said
    // Card 65F (docs/commands/batch65_arch_style_quality.md "65F", core/arch/BuildingShape.h): the building's own moves,
    // each a rule a style's data turns on (all off by default: a building without them is as before). Lengths in metres
    // (0: the move's own default).
    struct Entry {
        std::string kind = "none";  // none, or any of canopy (a deep slab over the door), recess (the door set into the
                                    // ground storey), double (a lobby two storeys high behind glass), with spaces between
        double width = 0;           // across the facade (0: about a third of it, 4.8 to 12 m)
        double depth = 0;           // the recess's depth (0: 2.4 m; with double alone, 0.6 m)
        double reach = 0;           // the canopy's reach out of the facade (0: 3 m)
    } entry;
    struct Ends {
        std::string ground = "none";  // none, recess (the ground storey set in under the upper ones), arcade (set in, columns on the line above)
        double groundDepth = 0;       // how far in (0: 2.4 m)
        std::string top = "none";     // none, setback (the top storeys step back), overhang (they reach out), crown (a frame over the roof)
        double topDepth = 0;          // setback or overhang depth (0: 2 m), or the crown's height (0: 4 m)
        int topStoreys = 1;           // how many storeys at the top
    } ends;
    struct Section {
        std::string kind = "none";  // none, split (the back half of the plan half a storey up), atrium (a void through the upper storeys, glass over it)
        int storeys = 0;            // atrium: storeys it runs through above the ground storey (0: to the roof)
        double share = 0;           // atrium: its share of the plan (0: 0.12)
    } section;
    struct Edge {
        std::string kind = "auto";  // auto (as before), coping (a cap over the parapet), eave (a flat roof carried out, no parapet),
                                    // gutter (a gutter along the eaves; on a flat roof a low upstand and a gutter), flush (no parapet or overhang, a thin trim)
        double depth = 0;           // eave: its reach (0: 1.2 m); coping: its overhang (0: 0.08 m)
    } edge;
    // Several masses as one building (the masses carry a group attribute, or the same 45B lot with by=lot, or all).
    struct Group {
        std::string by = "none";        // none (each mass a building), lot (masses on one 45B lot), all
        double secondary = 1;           // the masses other than the main (largest) one built this much lower (0.5 to 1)
        std::string links = "none";     // none, covered (a covered walk from each mass to its nearest), bridge (an upper-storey bridge)
        std::string enclosure = "none"; // none, wall (a wall round the group on its box, a gate where the front mass is)
        double wall = 0;                // the wall's height (0: 2.4 m)
        double screen = 0;              // card 73D: the wall's top share a lattice screen (0: solid to the top)
        double screenCell = 0.2;        // card 73D: the screen's square cells (metres)
    } group;
    bool shapeReady = false;  // card 65F: set once BuildingShape has laid its rules over these (not for users)
};

// What a facade asks for itself (from the mass's face attributes, or set by Element Code): empty / negative = the rule.
struct FacadeHint {
    std::string window;
    double windowRatio = -1;
    int balcony = -1;  // 1 balconies, 0 none
    int front = -1;    // 1 on a street, 0 not (a courtyard, a back), -1 unknown
    bool party = false;  // against a neighbour: no windows, no balconies
};

struct Input {
    Region footprint;            // model units, outer counterclockwise, holes clockwise
    double z0 = 0;               // ground level
    double height = 0;           // the mass's height (0: none given)
    int storeys = 0;             // the mass's storeys (0: none given)
    std::string function;        // the mass's function attribute (empty: none)
    std::string type;            // 45B's footprint type (slab, point, perimeter, l, full) when known
    std::string window, roof;    // the mass's own window / roof attributes (empty: none)
    // Card 74K: the programme's storey heights and window ratio said on the mass (attributes ground_height, storey_height,
    // window_ratio; metres and a share; 0: none). The heights win over the rules' (a chapel or a market is one tall
    // storey, whatever the style's proportions); the window ratio is used where the rules give none.
    double groundHeight = 0, storeyHeight = 0, windowRatio = 0;
    ON_2dVector facing{0, 0};    // the street side (45B lots), zero when unknown
    // Hints per facade of the mass, each on the plan line it stands on (a to b, model units); a storey's facade takes the
    // hint of the parallel line nearest it (so it follows setbacks).
    struct EdgeHint {
        Pt a, b;
        FacadeHint hint;
    };
    std::vector<EdgeHint> hints;
    int id = 0;
    // A mass that is not a straight extrusion: its plan at a height (model units); false when it has none there.
    std::function<bool(double z, Region& out)> planAt;
    // Card 59C: the mass itself (closed breps, extrusions, SubD, meshes; several pieces of one building together, as a
    // pixel block's cells): the walls are its surface per storey and the roof its own top (Rules::walls true).
    std::vector<std::shared_ptr<const ON_Geometry>> masses;
};

// Card 74C4: Site, the pieces on the ground round the building (a pool, a path, a name wall, posts, a sunken ring), each
// of its own kind (site_pool, site_water, site_path ...), on their own layer (Building::Site).
enum class Part { Slab, Wall, Glass, Frame, Balcony, Canopy, Roof, Core, Floor, Partition, Stair, Unit, Site };
// "slab", "wall", "glass", "frame", "balcony", "canopy", "roof", "core", "floor", "partition", "stair", "unit", "site"
const char* partName(Part p);
constexpr int kParts = 13;

// Per face of a piece's brep.
struct FaceInfo {
    double orientation = -1;  // degrees clockwise from north the face looks to (-1: level)
    int bay = -1;             // bay along its facade (-1: none)
    int facade = -1;          // which facade (edge of the storey's plan, round the outer ring then the holes)
};

struct Piece {
    Part part = Part::Slab;
    int storey = 0;                 // 0 the ground storey; the roof's pieces the storey count
    std::string function;           // residential, office, retail
    std::string kind;               // finer: "parapet", "roof", "overrun", "shopfront", "french" ...
    std::unique_ptr<ON_Brep> brep;
    std::vector<FaceInfo> faces;    // one per brep face
    double area = 0;                // floors: the floor area (model units squared); units: the unit's
    std::string unit;               // units: the unit's number ("501": storey 5, unit 1)
    // Card 50C (Rules::windowComponents): a window as a component: its type (facade-punched ...), where it stands
    // (origin its bottom middle on the plan line, x along the facade left to right seen from outside, y up, z out),
    // its outline w x h and the wall's thickness.
    struct Component {
        std::string type;
        ON_Plane frame = ON_Plane::World_xy;
        double w = 0, h = 0, wall = 0;
    };
    std::optional<Component> component;
    // Card 59F: a curtain wall's pieces carry its record in the component format's words (50A/50B: the type
    // "curtain-wall", lengths in millimetres, each facade placed by s along it and z): {"type", "module_mm", "system",
    // "grid", "fins_mm", "mullion_mm", "double_skin", "storey", "facades": [{"facade", "mode", "s_mm", "length_mm", "z_mm",
    // "height_mm", "columns"}]} (JSON); batch 53 makes the curtain wall an object of its own from it. Empty: none.
    std::string record;
};

// Card 46E: a home on a storey.
struct Unit {
    int storey = 0, index = 0;      // index from 0 on its storey
    std::string id;                 // "501"
    Region shape;                   // to the inner walls' centre lines and the outer walls' inside face
    double area = 0;
    std::string access;             // point, double, single
};

struct Storey {
    int index = 0;
    double z = 0, height = 0;       // model units
    std::string function;
    Region plan;
    double area = 0;
    // 46E, storeys split into units: inside the outer walls less the cores, the corridors and lobbies, the units.
    double netArea = 0, corridorArea = 0, unitArea = 0;
    std::string access;
    double lowArea = 0;             // card 59C, on a mass: the part with less than 2.2 m clear (51A's cut)
};

struct Building {
    bool ok = false;
    std::string why;
    std::vector<std::string> warnings;
    // Card 65F: what a style's building moves did or left out where they do not fit ("split levels: the back half 150 cm
    // up", "an atrium needs three storeys or more"): said, not warnings (a style asks for its moves where they fit).
    std::vector<std::string> notes;
    std::vector<Storey> storeys;
    std::vector<Piece> pieces;
    double height = 0;              // to the roof slab's top (model units)
    double gfa = 0;
    int cores = 0;
    int bays = 0;                   // windowed bays over all facades and storeys
    std::string function;           // as resolved
    std::vector<Unit> units;        // 46E
    // Card 59C: built on the mass itself (walls its surface, roof its top); how many facades were sloped, twisted or
    // curved, and the roof's walkable slopes (railings along them).
    bool onMass = false;
    int formFacades = 0;
    double roofSlope = -1;          // the gentlest sloping roof's rise over run (-1: none)
    bool walkable = false;          // it is at most 1:12
    // Card 59C2: Panels=flat panes that follow the surface instead (their sag over the pane is more than 5 cm).
    int followPanes = 0;
    // Card 59F: the facade as chosen ("curtainwall" or "windows") and why ("asked for", "24 storeys", "offices", "the mass
    // is curved"); the curtain wall's panels by 52D's flatness rule (flat, within cold-bent glass, curved or folded).
    std::string facade = "windows";
    std::string facadeWhy;
    struct CurtainInfo {
        int panels = 0, flat = 0, coldBent = 0, curved = 0;  // every panel, vision and spandrel
        int vision = 0, spandrels = 0, facades = 0;
        double glassArea = 0, spandrelArea = 0;              // model units squared
        double maxWarp = 0, maxWarpShare = 0;                // model units, and over the panel's diagonal
        double planarMove = 0;                               // Planarize: the most a corner moved (model units)
        double module = 0;                                   // model units
        std::string grid;                                    // storey or curvature, as used
        std::string division;                                // module or dynamic (card 48D: "dynamic phi rebated, 4 lines")
    } curtain;
    // Card 59F: parts inside the building that stand out of the mass (cores, stairs, inner walls, flats, the lift
    // overrun): "8F core by 0.42 m"; empty: none.
    std::vector<std::string> outside;
    // Card 65B: the style's moves as run, one line a step ("3. light_slits: done - ..."), and those not made
    // ("step 3 light_slits: ..."; also in warnings). Empty: no moves.
    std::vector<std::string> moves, moveGaps;
};

// The function words read ("homes", "住宅" ...); false when not one.
bool readFunction(const std::string& text, std::string& out);
// A window type word; false when not one.
bool readWindowType(const std::string& text, std::string& out);

Building build(const Input& in, const Rules& rules, double tol);
// Card 74G: an opening's outline (u along, v up), counterclockwise from its foot's left corner, with the head a style's
// window_arch asks (round, segmental, pointed, ogee, tudor, horseshoe; "" or none: a rectangle), lowered to fit.
Ring archedOpening(const std::string& arch, double u0, double u1, double v0, double v1, int segs = 6);

// Card 65B: the solid makers Building Rules uses (planar faces, line edges), for the style moves (StyleMoves.cpp).
// A polygon with holes in plane `pl` (2D in it) pushed along `dir`: the faces added (0: not a polygon).
int appendPrism(ON_Brep& b, const ON_Plane& pl, std::vector<Pt> outer, std::vector<Ring> holes, const ON_3dVector& dir);
// A box from a corner and three edge vectors.
void appendBox(ON_Brep& b, const ON_3dPoint& o, const ON_3dVector& u, const ON_3dVector& v, const ON_3dVector& w);
// A planar four-sided face p0 p1 p2 p3 (one face, open).
void appendQuad(ON_Brep& b, const ON_3dPoint& p0, const ON_3dPoint& p1, const ON_3dPoint& p2, const ON_3dPoint& p3);
// Faces of a brep described by their normals (level faces -1).
std::vector<FaceInfo> facesByNormals(const ON_Brep& b);

// Card 59F: the parts inside a building on a mass that stand out of it (its cores, stairs, inner walls and flats
// against the masses' sections at each storey's foot, middle and head, 2 cm of grace): "8F core by 0.42 m" per storey
// and part, the farthest. `m` model units in a metre. Building Rules puts them in Building::outside.
std::vector<std::string> standOut(const Building& B, const std::vector<const ON_Geometry*>& masses, double tol, double m);

// Card 65F: plain solids for BuildingShape.cpp's parts (model units): a level region from z up h; a box from a corner and
// three edges; the faces described by their normals.
ON_Brep* slabBrep(const Region& g, double z, double h);
ON_Brep* boxBrep(const ON_3dPoint& o, const ON_3dVector& u, const ON_3dVector& v, const ON_3dVector& w);
std::vector<FaceInfo> facesByNormals(const ON_Brep& b);

// Card 74C4: a site piece's material key (water, paving, stone, metal) by its kind, its plain colour (alpha is
// transparency, as ON_Color's) and the material's name for the drawings when the style names none.
const char* siteMaterial(const std::string& kind);
ON_Color siteColour(const std::string& kind);

// The way a level outward normal looks: degrees clockwise from north (+y).
double bearing(const ON_2dVector& outward);
// "N", "NE", "E" ... for a bearing.
const char* compass(double bearing);

}  // namespace dn::arch::building
