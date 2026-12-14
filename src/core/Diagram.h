// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 41B (docs/commands/diagram.md): the diagram engine. Architectural step diagrams drawn from the real model in a
// style (data/diagram_styles/*.json; the first built-in one is the user's own grammar, "Lineage"): axonometric, plan or
// section views; faces filled by which way they face (top white, two light greys) in the right front-to-back order;
// black outlines and grey dashed hidden edges (Make2D's visibility); surrounding blocks as faint frames; roles on objects
// (this step red, removed red dashed, the step before black dashed, sun, landscape, programme colours); arrows, drop
// lines, guides, lot lines, sun, people and trees at true size; laid out in tiles with a text band at the bottom.
// No Qt and no MCP here: the result is a list of flat drawing items (DiagramSheet) that diagramSvg() writes out and the
// app paints (PNG, PDF, the preview window); card 41C wraps the same calls for the storyboard and MCP.

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Make2D.h"
#include "opennurbs.h"

namespace dn {

class Document;
using ObjectId = std::uint64_t;

// ---------------------------------------------------------------- style

struct DiagramColor {
    unsigned char r = 0, g = 0, b = 0;
    std::string hex() const;  // "#rrggbb"
    static DiagramColor parse(const std::string& hex);  // black when not "#rrggbb"
    static DiagramColor parse(const std::string& hex, const DiagramColor& fallback);
    bool operator==(const DiagramColor&) const = default;
};

struct DiagramLine {
    DiagramColor color;
    double width = 1;
    std::vector<double> dash;  // on, off, ... in drawing units; empty: solid
    double opacity = 1;
    bool round = false;        // round caps and joins
};

struct DiagramTint {
    DiagramColor color;
    double side = 1, top = 1;  // opacity over the grey and white tones
    std::string label, labelZh;
    std::string line, hiddenLine;  // removed / previous: their line styles
};

struct DiagramText {
    double x = 18, yFromBottom = 44, size = 10, weight = 400, letterSpacing = 0;
    DiagramColor color;
};

// Card 65D (docs/commands/batch65_arch_style_quality.md "65D"): how a material is drawn on the faces it covers, light
// lines in each face's own plane (data/diagram_styles/*.json, "materials"). Sizes in metres.
struct DiagramPattern {
    std::string id;                  // its key under "patterns" (brick, stone, timber_battens ...)
    std::string draw;                // the drawing: brick, stone, battens, boards, concrete, tile, seam, glass
    std::vector<std::string> match;  // words in a material's name (any case) that make it this pattern; the first
                                     // pattern (in file order) with a word in the name wins
    std::vector<std::pair<std::string, std::vector<std::string>>> variants;  // a variant (a brick bond ...) and its words
    std::map<std::string, double> sizes;  // course, length, spacing ... (metres; each drawing its own, with defaults)
    int skip = 8;                    // lines too close are thinned to every n-th, at most this n (then none)
    double opacity = 1;              // times the line's
    double size(const std::string& key, double fallback) const
    {
        auto it = sizes.find(key);
        return it != sizes.end() && it->second > 0 ? it->second : fallback;
    }
};
struct DiagramMaterials {
    DiagramLine line;                // the hatch line (light: thinner and paler than every outline)
    double minGap = 3;               // two hatch lines at least this far apart (drawing units); closer ones are thinned
    double cover = 0.08;             // the most ink a hatch lays on a face (its line width x opacity / gap)
    double farFade = 0.45;           // the furthest faces' hatching this much paler than the nearest
    double minFace = 60;             // faces smaller than this (drawing units squared) are not hatched
    std::vector<DiagramPattern> patterns;
};
// A material's pattern in a style: its pattern (null: drawn plain, as render or grass) and the variant its name
// chooses. A name "pattern:<id>" or "pattern:<id>/<variant>" picks it directly.
struct DiagramMaterialMatch {
    const DiagramPattern* pattern = nullptr;
    std::string variant;
};

struct DiagramStyle {
    std::string id, name, nameZh;
    std::map<std::string, DiagramColor> colors;  // paper, ink, ink2, top, side_light, side_dark, op, sun, veg ...
    double topMinZ = 0.7;
    std::map<std::string, DiagramTint> roles;     // operated, sun, landscape, water, removed, previous
    std::map<std::string, DiagramTint> programs;  // res, off, pub, com, edu, trn, her
    std::map<std::string, DiagramLine> lines;     // outline, context, hidden, prev, prev_hidden, cut, cut_hidden ...
    double contextOpacity = 0.55;
    std::string contextFill = "top";
    bool contextBehind = true;
    double arrowWidth = 5, arrowHeadLength = 13, arrowHeadWidth = 2.3;
    DiagramColor arrowColor, arrowRedColor;
    double arrowOpacity = 1, arrowRedOpacity = 0.7, arrowRedWidth = 3;
    double sunRadius = 8, sunRayInner = 12, sunRayOuter = 17, sunRayWidth = 1.6, sunLightOpacity = 0.42;
    int sunRays = 8;
    double personHeight = 1.7, treeHeight = 7, figureScale = 1, figureMinPx = 3, treeFillOpacity = 0.9;
    std::string treeFill = "veg";
    // Card 41C: people and trees drawn this many times their true size (the grammar draws them larger than true so they
    // read in a tile); their feet stay where they stand. 1: true size. On top of figureScale.
    double personExaggerate = 1, treeExaggerate = 1;
    bool hiddenFiguresOnTop = false;  // a figure behind a mass drawn over it (the grammar's courtyard tree), else left out
    // Card 41C: which of the subject's hidden edges are drawn: "back" (only the edges between two faces turned away from
    // the eye: the corner behind a block, as the grammar draws them), "all" (every hidden edge), "none".
    std::string hiddenEdges = "all";
    // Card 41C: a step from the storyboard that took material away (carved, pressed, cut) shows the faces it laid open as
    // this step's (the cut face of an entrance, the new roof of a pressed wing).
    bool tintNewFaces = true;
    // Card 44G: a step that pressed a part down (material gone off its top, off the ground, at the mass's edge) shows the
    // part taken off as red dashes and a pale red, a fat black arrow down onto what is left, and what is left not red.
    bool pressArrow = true;
    // Card 44G: the site step (a lot and no mass yet): the lot pale red at this opacity inside red dashes, its front side
    // dimensioned in metres, a north arrow when the step has none.
    double siteLotFill = 0.38;
    bool siteDimension = true, siteNorth = true;
    double labelHalo = 0;  // a paper-coloured backing this far round a label's text, so no line crosses it (0: none)
    // Tiles.
    double tileWidth = 310, tileHeight = 300, band = 70, marginSide = 18, marginTop = 14, marginBottom = 10;
    double drawScale = 1;  // line weights, dashes, arrows and the sun inside the drawing are this much of their size
    int columns = 3;
    DiagramText number, title, caption;
    // Card 58A (batch46 L81, L86): a lone preview picture (a form language's, an architecture style's) has no number:
    // each was "01". The tile keeps its number for the checks; it is only not drawn.
    bool drawNumber = true;
    double legendSwatch = 10, legendSize = 10, legendGap = 10, legendRight = 16, legendYFromBottom = 25;
    std::string fontLatin = "IBM Plex Mono", fontCjk = "Noto Sans SC", fontFallback = "monospace";
    ON_3dVector viewFrom = ON_3dVector(1, -1, 1);
    // Rules (the checkable parts of the grammar).
    bool ruleRedOnlyOperated = true;
    double ruleTextGap = 4, ruleFiguresOnGround = 0.05;
    bool ruleGhosts = true, ruleHiddenEdges = true;  // card 41C: a step that changed a mass shows the step before; masses
                                                     // show their hidden edges (unless the style draws none)
    // Card 42B: the other kinds of diagram (DiagramKind).
    double explodedGap = 1.0;          // exploded axon: the gap between parts, times a typical part's height
    double explodedLabelSize = 10;     // the parts' names in a column on the left (drawing units)
    double stackGap = 0.3;             // programme stack: the gap between floors, times a floor's height
    double stackTableWidth = 250;      // the table of programmes beside the drawing (drawing units; the tile grows by it)
    double stackFloorHeight = 3.6;     // metres a floor, where an object stands several floors tall
    bool stackBars = true;             // a thin bar per programme, as long as its share of the area
    std::string sectionCutFill = "ink";  // section perspective: what the cut is filled with (a palette name or #rrggbb)
    double sectionFade = 0.78;         // how far the furthest lines fade towards the paper (0 none, 1 gone)
    double sectionNearWidth = 1.0, sectionFarWidth = 0.4;  // line weights at the cut and at the back
    int sectionBands = 6;              // steps of the fade (each its own SVG group)
    double sectionDistance = 1.1;      // the eye this far in front of the cut, times the larger of the cut's width and height
    double sectionEyeHeight = 0.42;    // the eye's height over the ground, times the building's height
    double sectionTileWidth = 2, sectionTileHeight = 1.45;  // the tile, times the style's tile
    double sectionFigureExaggerate = 1.0;  // people and trees in the section perspective (true size: 1)
    double sectionRoofShell = 0.3;     // card 46C: a pitched roof's cut drawn as a band this many metres thick (0: filled)
    // Card 46C: a step whose masses stand on nothing (no lot, no context, no ground sheet) gets a faint ground plate under
    // them, this much ink in its fill (0: none), reaching this far past them (times their larger plan side).
    double groundPlate = 0.05, groundPlateMargin = 0.16;
    // Card 46C: a step that cut an entrance at a mass's foot draws the part taken off as red dashes only (no pale red over
    // the opening), so the opening reads as cut in, and a small red arrow into it.
    bool entranceOpen = true;
    DiagramMaterials materials;        // card 65D
    std::string sourceText;            // card 42B: the JSON it was read from (Duplicate style copies it)
    std::string file;                  // a user style: the file it came from (empty: built in)

    DiagramColor color(const std::string& nameOrHex) const;  // a palette name or "#rrggbb"
    DiagramLine line(const std::string& name) const;         // a solid ink line when the style has none so named
};

// Card 65D: a material's pattern by its name (see DiagramMaterialMatch).
DiagramMaterialMatch diagramMaterialOf(const DiagramStyle& style, const std::string& materialName);

// The style read from JSON text; nothing (and `why`) when it is not one. Card 42B: a key the format does not know or a
// value of the wrong kind is refused too, `why` naming it ("tile.widht: no such key (did you mean width?)").
std::optional<DiagramStyle> parseDiagramStyle(const std::string& json, std::string* why = nullptr);
// Card 42B: every problem of a style's JSON text, each naming its key by its path ("colors.op: \"#E8472\" is not a
// colour (#rrggbb, or a name under colors)"); empty: a good style.
std::vector<std::string> validateDiagramStyle(const std::string& json);
// The built-in styles (data/diagram_styles/*.json, built in), first the default ("lineage").
const std::vector<DiagramStyle>& builtInDiagramStyles();
// A style by id or name (either language), built in or the user's (card 42B), else the default.
const DiagramStyle& diagramStyle(const std::string& idOrName = {});
// Card 42B: whether a style of that id or name exists (built in or the user's).
const DiagramStyle* findDiagramStyle(const std::string& idOrName);

// Card 42B: the user's own styles, *.json files in a folder (the app's settings folder, "diagram_styles"). Read again on
// each call (a style edited in a text editor shows at once); a style keeps its place in memory for as long as the program
// runs, so a sheet drawn with it stays good. A user style with a built-in style's id is renamed "<id>-user".
struct DiagramUserStyles {
    std::string folder;
    std::vector<const DiagramStyle*> styles;               // in file-name order
    std::vector<std::pair<std::string, std::string>> problems;  // file name, why it was not taken
};
DiagramUserStyles loadUserDiagramStyles(const std::string& folder);
const DiagramUserStyles& userDiagramStyles();  // as last loaded
// Built-in first, then the user's.
std::vector<const DiagramStyle*> allDiagramStyles();
// A copy of a style (its JSON text, new id and names) written into the folder as <id>.json; the file's path, or empty
// and `why`. The id is made from `name` (lower case, letters, digits and _), unique among the styles.
std::string duplicateDiagramStyle(const DiagramStyle& from, const std::string& folder, const std::string& name, std::string* why = nullptr);

// ---------------------------------------------------------------- what is drawn

// An object's diagram role, kept in its user text (key "Diagram.Role"): "" (a plain mass), "operated", "removed",
// "previous", "sun", "landscape", "water", "program:<res|off|pub|com|edu|trn|her>", "context"; diagram objects:
// "arrow", "arrow_red", "drop", "guide", "lot", "sun_icon", "sun_light", "person", "tree", "north" (a small arrow
// pointing to +y, with "N"), "label" (a point: its text, "Diagram.Text"), "hidden" (left out).
// "Diagram.Outline" = none / dashed / solid overrides whether a flat tinted surface gets an outline.
extern const char* const kDiagramRoleKey;
extern const char* const kDiagramOutlineKey;
extern const char* const kDiagramTextKey;
extern const char* const kDiagramMaterialKey;  // card 65D: "Material", the material's name
std::string diagramRoleOf(const std::vector<std::pair<std::string, std::string>>& userStrings);
std::vector<std::string> diagramRoleNames();  // every role a user can set (for the Properties panel, MCP, checks)

struct DiagramObject {
    std::shared_ptr<const ON_Geometry> geometry;
    std::string role;     // as above
    std::string outline;  // "", "none", "dashed", "solid"
    std::string text;     // a label's text ("Diagram.Text"); a sun icon's or north arrow's letter
    ObjectId id = 0;      // the document object it came from (0: none)
    std::string layer;    // card 42B: its layer's name (an exploded axon by layer; a programme from the layer's name)
    std::string floor;    // card 45G: the storey its name gives ("Building 3 / 7F / wall": "7F"; "RF", "B1"), else empty
    std::string material; // card 65D: its material's name ("dark red hand-made brick"; user text "Material"): its faces
                          // hatched by the style's pattern for it
};

// Card 45G: the storey an object's name gives, as Building Rules names what it bakes ("Building 3 / 7F / wall" -> "7F",
// "... / RF / ..." -> "RF", "B2"); empty when the name has no such part.
std::string diagramFloorFromName(const std::string& name);
enum class DiagramKind;
// Card 45G: a tile's title for its kind: the given one, or (empty or the generic "DIAGRAM  图解") the kind's own
// ("EXPLODED AXON  爆炸轴测", "PROGRAMME  功能叠层", "SECTION  剖透视"); steps keep theirs.
std::string diagramTitleFor(DiagramKind kind, const std::string& title);

// One tile: a step of the sequence.
struct DiagramStep {
    std::string title;    // "EXTRUDE 挤出": upper-case English, two spaces, the Chinese title
    std::string caption;  // one sentence
    int number = 0;       // card 42D: the tile's number (a storyboard frame's index + 1); 0: its place in the set
    std::vector<DiagramObject> objects;
    bool legend = true;   // list the programme colours used, when any
    bool changed = false; // card 41C: a mass changed or went away since the step before (the storyboard's comparison
                          // sets it; an object kept with its id and a new geometry counts too): the step before is shown
};

enum class DiagramViewKind { Axon, Plan, Section, Custom };

// Card 42B: what kind of diagram. Steps: a tile per step (cards 41B / 41C). Exploded: each step's building pulled apart
// up the z axis (by floor, layer or part) with thin alignment dashes between the parts and their names on the left.
// ProgramStack: the floors a little apart, each block in its programme's colour, a table beside it (programme, floor
// area in m2, floors). SectionPerspective: a perspective line drawing behind a cut, the cut filled dark, what lies
// further back fading; people and trees where they stand.
enum class DiagramKind { Steps, Exploded, ProgramStack, SectionPerspective };
std::string diagramKindName(DiagramKind k);                 // steps, exploded, program_stack, section_perspective
std::optional<DiagramKind> diagramKindFromName(const std::string& name);  // those, any case ("program" too)

struct DiagramView {
    DiagramViewKind kind = DiagramViewKind::Axon;
    ON_3dVector from = ON_3dVector::UnsetVector;  // Axon: where the eye is (unset: the style's)
    Make2DView custom;                             // Custom: a viewport's own (parallel; a perspective one is drawn
                                                   // as parallel along its direction)
    ON_Plane section = ON_Plane::World_zx;         // Section: the cutting plane; the view looks along its normal
                                                   // into what it keeps (the side its normal points away from)
};

struct DiagramRequest {
    std::vector<DiagramStep> steps;
    DiagramView view;
    const DiagramStyle* style = nullptr;  // null: the default
    int columns = 0;                      // 0: the style's
    double ground = 0;                    // where drop lines and figures stand when nothing is below them
    bool clipBelowGround = true;          // nothing below `ground` is drawn (a form sunk into the ground shows what
                                          // stands above it)
    double metersPerUnit = 1;             // the model's unit in metres (a millimetre model: 0.001): people and trees
                                          // are drawn at their true size in metres
    // Card 42B.
    DiagramKind kind = DiagramKind::Steps;
    std::string explodeBy = "floor";      // Exploded: floor (objects starting at one height), layer, or part (each object)
    double explodeGap = -1;               // Exploded / ProgramStack: the gap, times a typical part's height (<0: the style's)
    double floorHeight = 0;               // ProgramStack: metres a floor (0: the style's)
    bool partLabels = true;               // Exploded / ProgramStack: the parts' names in a column on the left
    // Card 42D: Exploded by floor, how much of each floor: "simple" (default: the slab, the outer walls and a few large
    // parts such as a core; mullions, stairs, columns and small pieces left out, so a detailed building reads like a
    // layers diagram) or "full" (every part).
    std::string explodeDetail = "simple";
    // Card 65D: the objects' materials drawn on their faces (DiagramObject::material, the style's "materials").
    bool materials = true;
};

// Card 42B: a programme's floor area (a programme stack's table): the plan area of its blocks, each counted once per floor
// it stands (its height over the floor height, at least one), in square metres.
struct DiagramProgramArea {
    std::string key;     // res, off, pub ... (the style's programmes)
    std::string label, labelZh;
    double area = 0;     // m2
    int floors = 0;      // the floors it is on
};
// The programme of an object: its role "program:<key>", else its layer's name naming one (the key, or the style's label
// in either language: "res", "Housing", "住宅", a layer "L3 住宅"); empty: none.
std::string diagramProgramOf(const DiagramObject& o, const DiagramStyle& style);
std::vector<DiagramProgramArea> diagramProgramAreas(const DiagramStep& step, const DiagramStyle& style, double metersPerUnit,
                                                    double floorHeight = 0);

// ---------------------------------------------------------------- the drawing

// A flat drawing item in sheet units (y down, as SVG). Paint is resolved; `layer` says what it is (for SVG groups and
// the checks): context, fill, overlay, line, hidden, previous, removed, mark, figure, text, legend.
struct DiagramItem {
    enum class Kind { Polygon, Polyline, Circle, Text };
    Kind kind = Kind::Polygon;
    std::string layer;
    std::string role;                              // the object's role (checks: red only on "operated")
    std::vector<std::vector<ON_2dPoint>> rings;    // Polygon: closed rings (even-odd); Polyline: one ring, open
    ON_2dPoint center{0, 0};                       // Circle; Text: its baseline start
    double radius = 0;
    bool fill = false, stroke = false;
    DiagramColor fillColor, strokeColor;
    double fillOpacity = 1, strokeOpacity = 1, width = 1;
    std::vector<double> dash;
    bool round = false;
    double opacity = 1;                            // the whole item (a context layer's 55 %)
    // Text.
    std::string text;
    double size = 10, weight = 400, letterSpacing = 0;
    bool anchorEnd = false;                        // right-aligned at `center`
    int source = -1;                               // card 44G: the index of the step's object it draws (-1: none, or
                                                   // several: the masses' shared outlines, the text band)
    ON_BoundingBox box() const;                    // in sheet units (text: an estimate of its extent)
};

struct DiagramTile {
    int index = 0;                 // 0-based
    double x = 0, y = 0, w = 0, h = 0;
    double drawingBottom = 0;      // sheet y where the drawing area ends (the band starts below)
    std::vector<DiagramItem> items;
    std::string number, title, caption;
    std::vector<std::string> legend;  // the programme keys listed
    ON_2dPoint viewTo;             // card 41D: where the drawing's centre lands (see DiagramSheet::project)
    bool plan = false;             // card 44G: an analysis tile drawn in plan though its sheet asked for an axonometric
};

struct DiagramSheet {
    double width = 0, height = 0;
    std::vector<DiagramTile> tiles;
    const DiagramStyle* style = nullptr;
    double scale = 1;              // drawing units per model unit
    std::vector<std::string> notes;  // what could not be drawn (unsupported objects ...)
    DiagramKind kind = DiagramKind::Steps;           // card 42B
    std::vector<DiagramProgramArea> programAreas;    // card 42B: a programme stack's table (its first tile's)
    std::vector<std::string> partNames;              // card 42B: an exploded axon's parts, bottom first (its first tile's)
    // Card 41D (core/DiagramAnalysis.h draws on top of a sheet): the view's axes and the centre of what was drawn, so a
    // model point lands on a tile as tile.viewTo + scale * (its view position - viewFrom). (An analysis sheet mixing views
    // keeps its first tile's here.)
    ON_3dVector viewRight = ON_3dVector::XAxis, viewUp = ON_3dVector::YAxis, viewForward = -ON_3dVector::ZAxis;
    ON_2dPoint viewFrom = ON_2dPoint::Origin;
    ON_2dPoint project(const DiagramTile& tile, const ON_3dPoint& p) const;  // sheet units, y down
    double depth(const ON_3dPoint& p) const;                                  // larger: further from the eye
};

// The diagram: every step projected with the same view and scale and laid out in tiles.
DiagramSheet buildDiagram(const DiagramRequest& request);

// SVG text (editable: one group per tile and layer, plain polygons and paths, text as text).
std::string diagramSvg(const DiagramSheet& sheet);

// The checks (the grammar's rules a program can test). Each problem as a sentence; empty: all good.
struct DiagramCheck {
    std::vector<std::string> problems;
    bool ghostsPresent = true;    // card 41C: every tile whose masses changed from the tile before shows the step before
                                  // (black dashes) or what was removed (red dashes)
    bool hiddenEdgesPresent = true;  // card 41C: every tile with a solid mass shows hidden edges (style "back" / "all")
    bool textBandClear = true;    // nothing of the drawing reaches into the text band (with the style's gap)
    bool redOnlyOperated = true;  // the red of "this step" appears only on operated objects (removed ones are red
                                  // dashes, arrows red only when distributed)
    bool figuresOnGround = true;
    // Card 44G: every object with a role that draws something is seen on the finished picture: something of it is drawn,
    // not covered by what is drawn later, and different enough from what lies under it (a red arrow on red faces is not).
    // Judged on the tile's paint, composited as the picture is. Each problem names the object and what to do.
    bool allSeen = true;
    std::vector<std::string> notes;  // card 44G: worth knowing, not a fault (a person behind a block, left out as the grammar says)
    bool ok() const { return problems.empty(); }
};
DiagramCheck checkDiagram(const DiagramSheet& sheet, const DiagramRequest* request = nullptr);

// ---------------------------------------------------------------- from a document

// The objects of a document for one tile: these ids (or every shown object when empty), with their roles.
DiagramStep diagramStepFromDocument(const Document& doc, const std::vector<ObjectId>& ids, const std::string& title,
                                    const std::string& caption);
// A sequence kept in the document: one tile per sublayer of a layer named "Diagram" (in table order), its name the
// title; objects on the "Diagram" layer itself appear in every tile; the caption is the document text
// "Diagram.Caption.<sublayer name>". Empty when the document has no such layer.
std::vector<DiagramStep> diagramStepsFromLayers(const Document& doc);
extern const char* const kDiagramLayer;

// ---------------------------------------------------------------- the grammar's own example

// The six steps of the grammar's example (site, extrude, carve the courtyard, press the south wing, cut the entrance,
// programme colours), built from real breps in metres: the grammar's lot 80 x 70 and mass 48 high (five floors) in its
// schematic units of 0.35 m, so 28 x 24.5 m and 16.8 m; surrounding blocks; north is +y.
std::vector<DiagramStep> diagramSixStepExample();
// A second set, not boxes: a long hall under a curved (lofted) roof, cut, lifted, planted: four steps.
std::vector<DiagramStep> diagramCurvedRoofExample();
// Card 42B: a six-storey building (24 x 16 m, metres): "spaces" (a block per programme and floor, on layers named for the
// programme, for the programme stack) or "structure" (slabs, walls with ribbon windows, core, columns, a stair, people and
// trees: for the exploded axon and the section perspective).
DiagramStep diagramTowerExample(const std::string& which = "spaces");

}  // namespace dn
