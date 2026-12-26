// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SCULPT-AI-A: the MCP tool sculpt (see McpSculpt.h).
#include "McpSculpt.h"

#include <cmath>

#include <QBuffer>
#include <QImage>
#include <QJsonDocument>
#include <QStringList>

#include "core/Document.h"
#include "core/MeshSkeleton.h"
#include "core/SculptEvaluate.h"
#include "core/SculptLevels.h"
#include "core/SculptMaskRules.h"
#include "core/SculptProbe.h"
#include "core/SculptStroke.h"

namespace dnmcp::sculpt {

namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}

QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

QString g(double v) { return QString::number(v, 'g', 12); }

// [x, y, z] -> "x,y,z"; empty when not three numbers.
QString pointText(const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (a.size() != 3) return {};
    QStringList parts;
    for (const auto& x : a) {
        if (!x.isDouble() || !std::isfinite(x.toDouble())) return {};
        parts << g(x.toDouble());
    }
    return parts.join(QLatin1Char(','));
}

// Numbers in the answer: six significant digits (a report, not a file).
double rounded(double v)
{
    if (!std::isfinite(v) || v == 0) return 0;
    const double scale = std::pow(10.0, 5 - std::floor(std::log10(std::abs(v))));
    return std::round(v * scale) / scale;
}
QJsonArray xyz(const ON_3dVector& v) { return {rounded(v.x), rounded(v.y), rounded(v.z)}; }

}  // namespace

QJsonObject tool()
{
    const QJsonObject point{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}};
    const QJsonObject props{
        {"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"stroke", "mark", "evaluate", "marks", "probe", "levels", "layers", "mask"}},
                           {"description", QStringLiteral("stroke (the default): one brush stroke. mark: keep the object as it is now under name=. evaluate: what "
                                                          "changed since=a mark (or against=another object). marks: the marks there are. probe: read the "
                                                          "form in numbers (what=). levels / layers: the mesh's subdivision levels and sculpt layers (a read). mask: "
                                                          "the mask by a rule (rule=), or what is masked now (no rule, or read=true).")}}},
        {"rule", QJsonObject{{"type", "string"},
                             {"enum", QJsonArray{"curvature", "normal", "range", "group", "box", "sphere", "grow", "shrink", "feather", "sharpen", "invert", "clear", "cavity", "extract"}},
                             {"description", QStringLiteral("mask: curvature (kind=, radius=), normal (direction=, angle=), range (axis= or point= / curve= / plane=, "
                                                            "range=[from, to]), group (group=), box (box=), sphere (centre=, radius=); then the mask itself: grow / "
                                                            "shrink (distance=), feather (width=), sharpen, invert, clear, cavity (amount=), extract (thickness=: the "
                                                            "masked part of a mesh as a new object).")}}},
        {"read", prop("boolean", QStringLiteral("mask: true only reads what is masked (points, share of the area, the masked part's box); nothing is changed."))},
        {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"Replace", "Add", "Subtract", "Intersect"}},
                             {"description", QStringLiteral("mask rules: what the rule's part does to the mask there is. Replace (default), Add, Subtract, Intersect.")}}},
        {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"Convex", "Concave", "Flat"}},
                             {"description", QStringLiteral("mask rule=curvature: Convex (bulges out more tightly than radius=), Concave (hollow more tightly than "
                                                            "radius=), Flat (bends less than radius= every way).")}}},
        {"direction", QJsonObject{{"description", QStringLiteral("mask rule=normal: the way the surface faces, [dx, dy, dz] or X, -X, Y, -Y, Z, -Z.")}}},
        {"angle", prop("number", QStringLiteral("mask rule=normal: within this many degrees of direction= (default 45). stroke brush=Polish: a point belongs to the face being "
                                                "polished when its normal is within this many degrees of the face's (default 35)."))},
        {"axis", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"X", "Y", "Z"}}, {"description", QStringLiteral("mask rule=range: the range is along this world axis.")}}},
        {"range", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", QJsonArray{"number", "null"}}}}, {"minItems", 2}, {"maxItems", 2},
                              {"description", QStringLiteral("mask rule=range: [from, to] in model units; null leaves an end open ([10, null]: from 10 up).")}}},
        {"point", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("mask rule=range: the range is the distance from this point [x, y, z].")}}},
        {"curve", prop("integer", QStringLiteral("mask rule=range: the range is the distance from this curve (its id)."))},
        {"box", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}}},
                            {"description", QStringLiteral("mask rule=box: two opposite corners [[x, y, z], [x, y, z]] in model coordinates.")}}},
        {"group", QJsonObject{{"type", QJsonArray{"integer", "array"}}, {"items", QJsonObject{{"type", "integer"}}},
                              {"description", QStringLiteral("mask rule=group: a Polygroups group's number, or a list of them.")}}},
        {"distance", prop("number", QStringLiteral("mask rule=grow / shrink: how far the mask's border moves, in model units."))},
        {"width", prop("number", QStringLiteral("mask rule=feather: the width of the soft border, in model units. stroke brush=Line: the groove's width in model units "
                                                "(instead of radius, which is half of it)."))},
        {"thickness", prop("number", QStringLiteral("mask rule=extract: the new object's thickness in model units (negative: inwards)."))},
        {"amount", prop("number", QStringLiteral("mask rule=cavity: how strong (0 to 4, default 1)."))},
        {"what", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"curvature", "section", "depth", "normals"}},
                             {"description", QStringLiteral("probe: what to read. curvature (at=, or centre= radius= for a region), section (x=, y=, z= or plane=), "
                                                            "depth or normals (from=, resolution=; centre= radius= for a part).")}}},
        {"at", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}}},
                           {"description", QStringLiteral("probe curvature: places [[x, y, z], ...] (at most 64); each is brought to the surface's nearest point.")}}},
        {"centre", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("probe: the middle [x, y, z] of a region (with radius=). mask rule=sphere: the ball's centre.")}}},
        {"x", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("probe section: cut at these x.")}}},
        {"y", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("probe section: cut at these y.")}}},
        {"z", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("probe section: cut at these heights.")}}},
        {"plane", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("probe section: a plane [ox, oy, oz, nx, ny, nz] (a point and its normal). mask rule=range: the range is the signed distance from this plane. stroke brush=Trim / Planar: the plane the stroke works against (without it: the plane of the surface under the first point, moved by depth=).")}}},
        {"normal", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3},
                               {"description", QStringLiteral("stroke brush=Polish: [nx, ny, nz], the direction the polished face must have (without it: the plane that fits the face as it is).")}}},
        {"outline", prop("integer", QStringLiteral("probe section: also this many points of each loop, evenly along it (at most 200)."))},
        {"from", QJsonObject{{"description", QStringLiteral("probe depth / normals: the side looked from: Top, Bottom, Front, Back, Right, Left, or the way of looking [dx, dy, dz] (default Front).")}}},
        {"resolution", prop("integer", QStringLiteral("probe depth / normals: cells along the longer side (default 24, at most 96)."))},
        {"name", prop("string", QStringLiteral("mark: the mark's name (no spaces; default mark1, mark2 ...). With drop=true: the mark to drop."))},
        {"drop", prop("boolean", QStringLiteral("mark: drop the mark name= of the object (no name: all its marks) instead of making one."))},
        {"since", prop("string", QStringLiteral("evaluate: the mark to compare with (default: the object's newest mark)."))},
        {"against", prop("integer", QStringLiteral("evaluate: another object's id, taken as the earlier form (instead of a mark)."))},
        {"picture", prop("boolean", QStringLiteral("evaluate: also a picture, Top / Front / Right, red where the surface went out, blue where it went in (default true). "
                                                   "probe depth / normals: the grid as a picture too (default true)."))},
        {"id", QJsonObject{{"type", QJsonArray{"integer", "array"}},
                           {"items", QJsonObject{{"type", "integer"}}},
                           {"description", QStringLiteral("The object to sculpt (a mesh, SubD, surface or polysurface), or a list of them; without it, the selected ones.")}}},
        {"points", QJsonObject{{"type", "array"}, {"items", point}, {"minItems", 1},
                               {"description", QStringLiteral("The stroke's places in model coordinates, [[x, y, z], ...]: one is a single dab, several are joined into a "
                                                              "stroke. Move and SnakeHook: the first is where the brush takes hold.")}}},
        {"on", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"surface", "space"}},
                           {"description", QStringLiteral("surface (the default): each point is brought to the nearest place on the object and the stroke follows the "
                                                          "surface between them. space: the dabs are exactly where the points and the straight lines between them are; "
                                                          "where nothing is within the radius nothing moves (the report says so).")}}},
        {"brush", QJsonObject{{"type", "string"},
                              {"enum", QJsonArray{"Clay", "Standard", "Inflate", "Crease", "Flatten", "Move", "Smooth", "Pinch", "SnakeHook", "Twist", "Mask", "Trim", "Polish", "Line", "Planar"}},
                              {"description", QStringLiteral("Sculpt's brushes (default Clay). Which one, how big and how much is yours to judge at each stroke. The hard-surface "
                                                             "ones: Trim cuts off what stands above a plane and leaves what lies below; Planar presses everything under the "
                                                             "brush onto a plane; Polish presses a face flat onto the plane that fits it (two polished faces meet in a hard "
                                                             "edge); Line cuts a narrow V groove of depth= and width=.")}}},
        {"radius", prop("number", QStringLiteral("The brush's radius in model units (without it: the radius Sculpt remembers, or a tenth of the object's size). mask rule=sphere: "
                                                  "the ball's radius; rule=curvature: the radius of curvature."))},
        {"depth", prop("number", QStringLiteral("Clay, Standard, Inflate, Crease: how far out along the surface's normals the stroke's middle line ends up, in model "
                                                "units (negative: in). The strength for it is found by trying on a copy (at most 4 tries, within 5%); when it cannot "
                                                "be reached the stroke does what it can and the notes say why. Line: the groove's depth (negative: in; positive: a "
                                                "ridge). Trim, Planar without plane=: how far the plane lies from the surface under the first point (negative: under "
                                                "it; Trim's default: a fifth of the radius under it)."))},
        {"by", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3},
                           {"description", QStringLiteral("Move, SnakeHook: [dx, dy, dz] in model units: the place under the brush's middle goes exactly this far "
                                                          "(SnakeHook: within 5%).")}}},
        {"strength", prop("number", QStringLiteral("1 to 500, as in Sculpt (default 50): for Smooth, Flatten, Pinch, Twist and Mask; also instead of depth or by (then "
                                                   "nothing is found by trying; the report still says how far it went)."))},
        {"falloff", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"Brush", "Smooth", "Linear", "Sharp", "Flat"}},
                                {"description", QStringLiteral("How the brush fades from its middle to its rim (default Brush: each brush's own curve).")}}},
        {"invert", prop("boolean", QStringLiteral("The brush works the other way (with strength; depth has its own sign)."))},
        {"symmetry", prop("string", QStringLiteral("Off (the default), or the axes mirrored across: X, Y, Z, XY ... (X: across the YZ plane)."))},
        {"symmetry_frame", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"World", "CPlane", "Object"}},
                                       {"description", QStringLiteral("Whose mirror planes (default World: through the origin; Object: through the object's centre).")}}},
        {"spacing", prop("number", QStringLiteral("Dabs along the stroke, as a part of the radius (default 0.15)."))},
        {"dynamic_topology", prop("boolean", QStringLiteral("SnakeHook on a mesh adds and merges faces as it pulls (default true). Given as true with Clay, Standard, Inflate, "
                                                             "Crease or Trim: the stroke first cuts the faces under the brush down to detail=, so a coarse mesh takes a small brush "
                                                             "(it changes the mesh's faces; the report says points_added and the edge length before and now). Line adds "
                                                             "the points its groove needs unless this is false."))},
        {"detail", prop("number", QStringLiteral("Dynamic topology's edge length in model units (default: the mesh's own mean edge length, at most half the radius; "
                                                 "Clay / Standard / Inflate / Crease / Trim: at most a fifth of the radius; Line: what its groove needs)."))},
        {"dry", prop("boolean", QStringLiteral("true: nothing is changed; the answer is what the stroke would do (the same report). Look first, then stroke."))}};
    return {{"name", "sculpt"},
            {"description",
             QStringLiteral(
                 "Sculpts by numbers. op=stroke: one brush stroke on a mesh, SubD or surface at points you give in model coordinates (no camera, no "
                 "screen position), its amount in model units: depth= for Clay / Standard / Inflate / Crease (how far out the stroke's middle ends up; "
                 "negative: in), by=[dx, dy, dz] for Move / SnakeHook (how far the place under the brush goes), strength= (1-500) otherwise. One undo step. "
                 "The answer measures the stroke: along the surface's normals as they were before it, signed (+ out, - in): at the stroke's middle (against "
                 "what you asked), max out, max in, mean; the furthest sideways slide; the volume before and after (closed objects); how the box changed; "
                 "where the change is (centre, size); notes (nothing within the radius at a point, the mesh too coarse for the radius with the "
                 "SculptSubdividePatch line that adds points there, a depth not reached and why, masked points under the brush). The same as JSON after "
                 "\"report:\" (normal.middle, normal.max_out, normal.max_in, normal.mean, volume.before/after/change, box_change, where, notes). "
                 "dry=true changes nothing and gives the same report: try a stroke before making it. Nothing is remembered between calls: give brush, "
                 "radius and the amount each time. It measures; which brush, how big and how much is yours to judge - masses first with big brushes, "
                 "details after. Runs SculptStroke (as run_command; Modeling permission). "
                 "Hard surfaces (card SCULPT-AI-H): brush=Trim plane=[ox, oy, oz, nx, ny, nz] cuts off what stands above the plane under the brush and "
                 "leaves the rest; brush=Planar presses both sides onto it; brush=Polish (normal= for a given direction) makes the face under the brush "
                 "flat, and two polished faces meet in a hard edge; brush=Line depth=-0.3 width=0.2 cuts a groove that deep and that wide along the "
                 "points. Their report adds plane (where the surface now lies against it: highest, lowest), line (depth and width as made) and "
                 "sharpest_turn (the angle between the faces at the sharpest place under the stroke, where, and the largest radius it can be rounded "
                 "by). dynamic_topology=true with Clay / Standard / Inflate / Crease / Trim lets the stroke add points where the mesh is too coarse "
                 "(detail= the edge length). The whole object cut through, the cut closed: run_command \"SculptCut Id=3 Plane=0,0,9;0,0,1\" (a plane; "
                 "Keep=Below | Above) or \"SculptCut Id=3 Curve=7 Keep=Inside\" (a curve drawn out along Direction=; Inside | Outside, Left | Right, or "
                 "Keep=x,y,z a point on the side to keep); its answer has the faces before and after, the cut line and the volume cut off. "
                 "Between two moments (card SCULPT-AI-B): op=mark id=3 name=blockin keeps the object as it is now (in memory, at most 8, the model is not "
                 "changed); after any changes (strokes, commands, a remesh) op=evaluate id=3 since=blockin says what changed since: signed distances along "
                 "the normals the surface had (max out and where, max in and where, mean, median, 90%), volume added and volume taken apart (and the two "
                 "measured volumes when closed), the places that changed most (out or in, peak and where, centre, size, volume), each orthogonal view's "
                 "outline before and after (width, height, area), and a picture (red out, blue in). against=4 compares with another object instead. "
                 "The same as JSON after \"report:\". op=marks lists the marks. Runs SculptMark / SculptEvaluate; neither changes the model. "
                 "Reading the form in numbers (card SCULPT-AI-C; a read, no command runs, works on a mesh, a SubD's smooth surface, a surface or a "
                 "polysurface): op=probe id=3 what=curvature at=[[x, y, z], ...] gives at each place k1 and k2 (1 / model unit; positive bulges out, "
                 "negative is hollow), mean, gauss and a word (convex, concave, saddle, ridge, valley, flat); with centre= radius= the region's range, its "
                 "parts convex / concave / saddle / flat, its sharpest and flattest place. what=section z=[30, 60] (x=, y=, plane=): each closed loop's "
                 "centre, width x thickness, area, perimeter (how wide is the neck at this height). what=depth from=Front resolution=24: a grid, each "
                 "cell the surface's depth behind the plane touching the object on the viewer's side (model units, null where nothing is), rows top to "
                 "bottom, with the grid's corner, cell size and axes so a cell is a model point; what=normals the same grid of normals in the view's "
                 "axes [right, up, to the viewer]. "
                 "Levels and layers (card SCULPT-AI-F; meshes): op=levels id=3 (op=layers gives the same answer) reads them: each level's points and "
                 "faces and which is shown, each layer's name, level, strength, on / off, points moved and largest move, and what was sculpted since "
                 "the last levels or layers command with where it will be kept. They are changed by commands (run_command): SculptLevels Add | "
                 "Level=n | DeleteHigher | DeleteLower | Reset, SculptLayer New Name= | Strength=x Name= | On | Off | Merge | Delete | Current, each "
                 "one undo step that answers how far the form moved. Masses on a low level, details on a high one: a low level's change carries the "
                 "higher levels' detail along; a layer's strength turns what was sculpted in it up or down without sculpting again. "
                 "Masks by rule (card SCULPT-AI-G; a masked point is held: brushes leave it alone): op=mask id=3 rule=normal direction=[0, 0, 1] angle=30 "
                 "masks what faces up; rule=curvature kind=Concave radius=5 the hollows tighter than a radius of 5; rule=range axis=Z range=[10, 20] a "
                 "band of heights (point= / curve= / plane=: by the distance from it); rule=group, box, sphere likewise; mode=Add / Subtract / "
                 "Intersect joins the rule's part with the mask there is (Replace by default). rule=grow / shrink distance=, feather width=, sharpen, "
                 "invert, clear, cavity change the mask itself; rule=extract thickness= makes the masked part of a mesh a new object. Every one "
                 "answers what is masked now (points, percent of the area, the masked part's box), as JSON after \"report:\"; op=mask with no rule "
                 "(or read=true) only reads that. Each runs the command named after \"ran:\" (MaskByNormal ...), one undo step.")},
            {"inputSchema", QJsonObject{{"type", "object"}, {"properties", props}}}};
}

const std::vector<Example>& examples()
{
    static const std::vector<Example> e = {
        {"sculpt", "{\"id\": 3, \"brush\": \"Clay\", \"radius\": 3, \"depth\": 0.5, \"points\": [[10, 0, 5], [12, 0, 5], [14, 1, 5]], \"symmetry\": \"X\"}",
         "A Clay stroke along the surface through three places and its mirror image, its middle raised 0.5; the answer says how far it really went."},
        {"sculpt", "{\"op\": \"probe\", \"id\": 3, \"what\": \"curvature\", \"at\": [[10, 0, 5], [0, 0, 12]]}", "The curvature at two places: round or hollow, and how tight."},
        {"sculpt", "{\"op\": \"probe\", \"id\": 3, \"what\": \"depth\", \"from\": \"Front\", \"resolution\": 24}", "The relief seen from the front as a 24-cell grid of depths."},
        {"sculpt", "{\"op\": \"levels\", \"id\": 3}", "The mesh's subdivision levels and sculpt layers, and where the strokes made since will be kept."},
        {"sculpt", "{\"op\": \"mask\", \"id\": 3, \"rule\": \"normal\", \"direction\": [0, 0, 1], \"angle\": 30}",
         "Masks (holds) what faces up within 30 degrees; the answer says how many points and how much of the area, and the masked part's box."},
        {"sculpt", "{\"op\": \"mask\", \"id\": 3, \"rule\": \"range\", \"axis\": \"Z\", \"range\": [null, 5], \"mode\": \"Add\"}", "Adds everything below the height 5 to the mask."},
        {"sculpt", "{\"op\": \"mark\", \"id\": 3, \"name\": \"blockin\"}", "Keeps object 3 as it is now, to measure later changes against."},
        {"sculpt", "{\"op\": \"evaluate\", \"id\": 3, \"since\": \"blockin\"}",
         "What changed on object 3 since the mark: signed distances, volume added and taken, the places that changed most, the outlines, a picture."},
        {"sculpt", "{\"id\": 3, \"brush\": \"Move\", \"radius\": 8, \"by\": [0, 0, 2], \"points\": [[0, 0, 10]], \"dry\": true}",
         "What pulling the place at (0, 0, 10) up by 2 would do (volume, box, where), without doing it."},
    };
    return e;
}

// The ids of id= (one or a list) as "3" or "3,5"; empty with `why` when id is there and is neither.
QString idList(const QJsonObject& a, const char* who, QString& why)
{
    if (!a.contains(QStringLiteral("id"))) return {};
    QStringList ids;
    const QJsonValue v = a.value(QStringLiteral("id"));
    if (v.isDouble()) ids << QString::number(qint64(v.toDouble()));
    else
        for (const auto& x : v.toArray())
            if (x.isDouble()) ids << QString::number(qint64(x.toDouble()));
    if (ids.isEmpty()) why = QStringLiteral("%1: id is an object's id, or a list of ids. Nothing was done.").arg(QLatin1String(who));
    return ids.join(QLatin1Char(','));
}

// Card SCULPT-AI-G: op=mask rule=... as the mask command's line (core/commands/SculptMaskCommands.cpp).
QString maskLine(const QJsonObject& a, QString& why)
{
    const QString rule = a.value(QStringLiteral("rule")).toString().toLower();
    static const struct {
        const char* rule;
        const char* command;
        bool makesPart;  // a rule that makes a part (takes mode=), not a change to the mask there is
    } names[] = {{"curvature", "MaskByCurvature", true}, {"normal", "MaskByNormal", true}, {"range", "MaskByRange", true},   {"group", "MaskByGroup", true},
                 {"box", "MaskByBox", true},             {"sphere", "MaskBySphere", true}, {"grow", "MaskGrow", false},      {"shrink", "MaskShrink", false},
                 {"feather", "MaskFeather", false},      {"sharpen", "MaskSharpen", false}, {"invert", "MaskInvert", false}, {"clear", "MaskClear", false},
                 {"cavity", "MaskByCavity", false},      {"extract", "MaskExtract", false}};
    const char* command = nullptr;
    bool makesPart = false;
    for (const auto& n : names)
        if (rule == QLatin1String(n.rule)) command = n.command, makesPart = n.makesPart;
    auto no = [&](const QString& text) { return why = QStringLiteral("sculpt op=mask: ") + text + QStringLiteral(" Nothing was done."), QString(); };
    if (!command)
        return no(QStringLiteral("rule is curvature, normal, range, group, box, sphere, grow, shrink, feather, sharpen, invert, clear, cavity or extract (no rule: "
                                 "what is masked now is read)."));
    QStringList line{QString::fromLatin1(command)};
    auto number = [&](const char* key, const char* option, bool needed) {
        const QJsonValue v = a.value(QLatin1String(key));
        if (v.isDouble()) return line << QLatin1String(option) + QLatin1Char('=') + g(v.toDouble()), true;
        if (needed) no(QStringLiteral("rule=%1 takes %2= (a number, in model units).").arg(rule, QLatin1String(key)));
        return !needed;
    };
    auto pointOf = [&](const char* key, const char* option) {
        const QString p = pointText(a.value(QLatin1String(key)));
        if (p.isEmpty()) return no(QStringLiteral("rule=%1 takes %2=[x, y, z] in model coordinates.").arg(rule, QLatin1String(key))), false;
        return line << QLatin1String(option) + QLatin1Char('=') + p, true;
    };
    if (rule == u"curvature") {
        const QString kind = a.value(QStringLiteral("kind")).toString(QStringLiteral("Convex"));
        if (kind.contains(QLatin1Char(' ')) || kind.isEmpty()) return no(QStringLiteral("kind is Convex, Concave or Flat."));
        line << QStringLiteral("Kind=") + kind;
        if (!number("radius", "Radius", true)) return {};
    } else if (rule == u"normal") {
        const QJsonValue d = a.value(QStringLiteral("direction"));
        const QString text = d.isString() ? d.toString().trimmed() : pointText(d);
        if (text.isEmpty() || text.contains(QLatin1Char(' '))) return no(QStringLiteral("rule=normal takes direction=[dx, dy, dz], or X, -X, Y, -Y, Z, -Z."));
        line << QStringLiteral("Direction=") + text;
        number("angle", "Angle", false);
    } else if (rule == u"range") {
        int given = 0;
        if (a.contains(QStringLiteral("axis"))) {
            const QString axis = a.value(QStringLiteral("axis")).toString().trimmed();
            if (axis.isEmpty() || axis.contains(QLatin1Char(' '))) return no(QStringLiteral("axis is X, Y or Z."));
            line << QStringLiteral("Axis=") + axis, ++given;
        }
        if (a.contains(QStringLiteral("point"))) {
            if (!pointOf("point", "Point")) return {};
            ++given;
        }
        if (a.contains(QStringLiteral("curve"))) {
            if (!a.value(QStringLiteral("curve")).isDouble()) return no(QStringLiteral("curve is a curve's id."));
            line << QStringLiteral("Curve=%1").arg(qint64(a.value(QStringLiteral("curve")).toDouble())), ++given;
        }
        if (a.contains(QStringLiteral("plane"))) {
            const QJsonArray p = a.value(QStringLiteral("plane")).toArray();
            QStringList six;
            for (const auto& x : p)
                if (x.isDouble()) six << g(x.toDouble());
            if (p.size() != 6 || six.size() != 6) return no(QStringLiteral("plane is [ox, oy, oz, nx, ny, nz]: a point and its normal."));
            line << QStringLiteral("Plane=") + six.join(QLatin1Char(',')), ++given;
        }
        if (given != 1) return no(QStringLiteral("rule=range takes one of axis= (X, Y, Z), point=[x, y, z], curve=<id>, plane=[ox, oy, oz, nx, ny, nz]: what the range is along or from."));
        const QJsonArray r = a.value(QStringLiteral("range")).toArray();
        if (r.size() != 2 || !(r.at(0).isDouble() || r.at(0).isNull()) || !(r.at(1).isDouble() || r.at(1).isNull()) || (r.at(0).isNull() && r.at(1).isNull()))
            return no(QStringLiteral("rule=range takes range=[from, to] in model units; null leaves one end open ([10, null])."));
        if (r.at(0).isDouble()) line << QStringLiteral("From=") + g(r.at(0).toDouble());
        if (r.at(1).isDouble()) line << QStringLiteral("To=") + g(r.at(1).toDouble());
    } else if (rule == u"group") {
        QStringList groups;
        const QJsonValue v = a.value(QStringLiteral("group"));
        if (v.isDouble()) groups << QString::number(qint64(v.toDouble()));
        else
            for (const auto& x : v.toArray())
                if (x.isDouble()) groups << QString::number(qint64(x.toDouble()));
        if (groups.isEmpty()) return no(QStringLiteral("rule=group takes group= (a Polygroups group's number, or a list)."));
        line << QStringLiteral("Group=") + groups.join(QLatin1Char(','));
    } else if (rule == u"box") {
        const QJsonArray b = a.value(QStringLiteral("box")).toArray();
        const QString lo = b.size() == 2 ? pointText(b.at(0)) : QString(), hi = b.size() == 2 ? pointText(b.at(1)) : QString();
        if (lo.isEmpty() || hi.isEmpty()) return no(QStringLiteral("rule=box takes box=[[x, y, z], [x, y, z]]: two opposite corners."));
        line << QStringLiteral("Min=") + lo << QStringLiteral("Max=") + hi;
    } else if (rule == u"sphere") {
        if (!pointOf("centre", "Centre") || !number("radius", "Radius", true)) return {};
    } else if (rule == u"grow" || rule == u"shrink") {
        if (!number("distance", "Distance", true)) return {};
    } else if (rule == u"feather") {
        if (!number("width", "Width", true)) return {};
    } else if (rule == u"extract") {
        if (!number("thickness", "Thickness", true)) return {};
    } else if (rule == u"cavity") {
        number("amount", "Amount", false);
    }
    if (a.contains(QStringLiteral("mode"))) {
        const QString mode = a.value(QStringLiteral("mode")).toString().trimmed();
        if (!makesPart) return no(QStringLiteral("mode goes with a rule that makes a part (curvature, normal, range, group, box, sphere), not with %1.").arg(rule));
        if (mode.isEmpty() || mode.contains(QLatin1Char(' '))) return no(QStringLiteral("mode is Replace, Add, Subtract or Intersect."));
        line << QStringLiteral("Mode=") + mode;
    }
    const QString ids = idList(a, "sculpt op=mask", why);
    if (!why.isEmpty()) return {};
    if (!ids.isEmpty()) line << QStringLiteral("Id=") + ids;
    return line.join(QLatin1Char(' '));
}

QString commandLine(const QJsonObject& a, QString& why)
{
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("stroke")).toLower();
    if (op == u"mark" || op == u"evaluate" || op == u"marks") {  // card SCULPT-AI-B
        QStringList line{op == u"evaluate" ? QStringLiteral("SculptEvaluate") : QStringLiteral("SculptMark")};
        if (op == u"marks") return line << QStringLiteral("List=Yes"), line.join(QLatin1Char(' '));
        const QJsonValue id = a.value(QStringLiteral("id"));
        if (a.contains(QStringLiteral("id"))) {
            if (!id.isDouble()) return why = QStringLiteral("sculpt op=%1: id is one object's id.").arg(op), QString();
            line << QStringLiteral("Id=%1").arg(qint64(id.toDouble()));
        }
        auto named = [&](const char* key, const char* option) {
            QString v = a.value(QLatin1String(key)).toString().trimmed();
            if (v.isEmpty()) return;
            v.replace(QLatin1Char(' '), QLatin1Char('_'));
            line << QLatin1String(option) + QLatin1Char('=') + v;
        };
        if (op == u"mark") {
            named("name", "Name");
            if (a.value(QStringLiteral("drop")).toBool()) line << QStringLiteral("Drop=Yes");
        } else {
            named("since", "Since");
            if (a.contains(QStringLiteral("against"))) {
                if (!a.value(QStringLiteral("against")).isDouble()) return why = QStringLiteral("sculpt op=evaluate: against is another object's id."), QString();
                line << QStringLiteral("Against=%1").arg(qint64(a.value(QStringLiteral("against")).toDouble()));
            }
        }
        return line.join(QLatin1Char(' '));
    }
    if (op == u"mask") return maskLine(a, why);  // card SCULPT-AI-G
    if (op != u"stroke") return why = QStringLiteral("sculpt: op is stroke, mark, evaluate, marks, probe, levels, layers or mask. Nothing was done."), QString();
    QStringList parts{QStringLiteral("SculptStroke")};
    if (a.contains(QStringLiteral("id"))) {
        QStringList ids;
        const QJsonValue v = a.value(QStringLiteral("id"));
        if (v.isDouble()) ids << QString::number(qint64(v.toDouble()));
        else
            for (const auto& x : v.toArray())
                if (x.isDouble()) ids << QString::number(qint64(x.toDouble()));
        if (ids.isEmpty()) return why = QStringLiteral("sculpt: id is an object's id, or a list of ids. Nothing was done."), QString();
        parts << QStringLiteral("Id=") + ids.join(QLatin1Char(','));
    }
    auto word = [&](const char* key, const char* option) {
        const QString v = a.value(QLatin1String(key)).toString().trimmed();
        if (!v.isEmpty() && !v.contains(QLatin1Char(' '))) parts << QLatin1String(option) + QLatin1Char('=') + v;
    };
    auto number = [&](const char* key, const char* option) {
        if (a.value(QLatin1String(key)).isDouble()) parts << QLatin1String(option) + QLatin1Char('=') + g(a.value(QLatin1String(key)).toDouble());
    };
    auto flag = [&](const char* key, const char* option) {
        if (a.value(QLatin1String(key)).isBool()) parts << QLatin1String(option) + (a.value(QLatin1String(key)).toBool() ? QStringLiteral("=Yes") : QStringLiteral("=No"));
    };
    word("brush", "Brush");
    number("radius", "Radius");
    number("depth", "Depth");
    // Card SCULPT-AI-H: the hard-surface brushes' own arguments.
    number("width", "Width");
    number("angle", "Angle");
    if (a.contains(QStringLiteral("plane"))) {
        const QJsonArray p = a.value(QStringLiteral("plane")).toArray();
        bool numbers = p.size() == 6;
        for (const auto& v : p) numbers = numbers && v.isDouble();
        if (!numbers) return why = QStringLiteral("sculpt: plane is [ox, oy, oz, nx, ny, nz], a point of the plane and its normal. Nothing was done."), QString();
        parts << QStringLiteral("Plane=%1,%2,%3;%4,%5,%6").arg(g(p[0].toDouble()), g(p[1].toDouble()), g(p[2].toDouble()), g(p[3].toDouble()), g(p[4].toDouble()), g(p[5].toDouble()));
    }
    if (a.contains(QStringLiteral("normal"))) {
        const QString p = pointText(a.value(QStringLiteral("normal")));
        if (p.isEmpty()) return why = QStringLiteral("sculpt: normal is [nx, ny, nz]. Nothing was done."), QString();
        parts << QStringLiteral("Normal=") + p;
    }
    if (a.contains(QStringLiteral("by"))) {
        const QString p = pointText(a.value(QStringLiteral("by")));
        if (p.isEmpty()) return why = QStringLiteral("sculpt: by is [dx, dy, dz]. Nothing was done."), QString();
        parts << QStringLiteral("By=") + p;
    }
    number("strength", "Strength");
    if (a.contains(QStringLiteral("on"))) {
        const QString on = a.value(QStringLiteral("on")).toString().toLower();
        if (on != u"surface" && on != u"space") return why = QStringLiteral("sculpt: on is surface or space. Nothing was done."), QString();
        parts << (on == u"space" ? QStringLiteral("On=Space") : QStringLiteral("On=Surface"));
    }
    word("falloff", "Falloff");
    flag("invert", "Invert");
    word("symmetry", "Symmetry");
    word("symmetry_frame", "SymmetryFrame");
    number("spacing", "Spacing");
    flag("dynamic_topology", "DynamicTopology");
    number("detail", "Detail");
    QStringList points;
    for (const auto& v : a.value(QStringLiteral("points")).toArray()) {
        const QString p = pointText(v);
        if (p.isEmpty()) return why = QStringLiteral("sculpt: points is a list of points, [[x, y, z], ...], in model coordinates. Nothing was done."), QString();
        points << p;
    }
    if (points.isEmpty()) return why = QStringLiteral("sculpt: give points, [[x, y, z], ...] in model coordinates: where the stroke goes. Nothing was done."), QString();
    parts << QStringLiteral("Points=") + points.join(QLatin1Char(';'));
    if (a.value(QStringLiteral("dry")).toBool()) parts << QStringLiteral("Dry=Yes");
    return parts.join(QLatin1Char(' '));
}

QJsonObject reportJson(const dn::SculptStrokeReport& r)
{
    QJsonObject o{{"brush", dn::sculptBrushName(r.brush)},
                  {"radius", rounded(r.radius)},
                  {"strength", rounded(r.strength)},
                  {"strength_found", r.strengthFound},
                  {"dabs", r.dabs},
                  {"symmetry_copies", r.copies},
                  {"points_moved", r.pointsMoved},
                  {"changed", r.changed}};
    if (r.strengthFound) o["tries"] = r.tries;
    if (r.dabsEmpty) o["dabs_empty"] = r.dabsEmpty;
    if (r.maskChanged) o["mask_changed"] = r.maskChanged;
    if (r.pointsAdded) o["points_added"] = r.pointsAdded;
    if (r.normal.measured) {
        QJsonObject n{{"middle", rounded(r.normal.middle)},
                      {"max_out", rounded(r.normal.maxOut)},
                      {"max_in", rounded(r.normal.maxIn)},
                      {"mean", rounded(r.normal.mean)},
                      {"out_share", rounded(r.normal.outShare)},
                      {"in_share", rounded(r.normal.inShare)}};
        if (r.normal.asked) n["asked"] = rounded(*r.normal.asked);
        o["normal"] = n;
        o["sideways_max"] = rounded(r.sideways);
    }
    if (r.byAsked && r.byMoved) o["by"] = QJsonObject{{"asked", xyz(*r.byAsked)}, {"moved", xyz(*r.byMoved)}};
    // Card SCULPT-AI-H.
    if (r.detail > 0) o["dynamic_topology"] = QJsonObject{{"detail", rounded(r.detail)}, {"edge_before", rounded(r.edgeBefore)}, {"edge_now", rounded(r.edgeNow)}};
    if (r.plane.has)
        o["plane"] = QJsonObject{{"at", xyz(ON_3dVector(r.plane.at))}, {"normal", xyz(r.plane.normal)}, {"highest", r.plane.highest}, {"lowest", r.plane.lowest}};
    if (r.line.has)
        o["line"] = QJsonObject{{"depth", rounded(r.line.depth)}, {"width", rounded(r.line.width)}, {"points_on_line", r.line.onLine}, {"points_on_rims", r.line.onRims}};
    if (r.edge.has)
        // (No turn at all: only that is said; a fillet radius of 0 would read as a perfectly sharp edge.)
        o["sharpest_turn"] = r.edge.turn < 1e-6 ? QJsonObject{{"degrees", 0}, {"edge_angle", 180}, {"flat", true}}
                                                : QJsonObject{{"degrees", rounded(r.edge.turn)}, {"edge_angle", rounded(180 - r.edge.turn)}, {"convex", r.edge.convex},
                                                              {"at", xyz(ON_3dVector(r.edge.at))}, {"within", rounded(r.edge.within)}, {"fillet_radius_at_most", rounded(r.edge.radius)}};
    if (r.volume.measured) {
        QJsonObject v{{"before", rounded(r.volume.before)}, {"after", rounded(r.volume.after)}, {"change", rounded(r.volume.after - r.volume.before)}};
        if (r.volume.approximate) v["of"] = QStringLiteral("the net of the SubD's limit points");
        o["volume"] = v;
    } else o["volume"] = QJsonObject{{"not_given", QString::fromStdString(r.volume.why)}};
    o["box_change"] = QJsonObject{{"min", xyz(r.boxMin)}, {"max", xyz(r.boxMax)}, {"size", xyz(r.boxMax - r.boxMin)}};
    if (r.hasWhere) o["where"] = QJsonObject{{"centre", xyz(ON_3dVector(r.whereCentre))}, {"size", xyz(r.whereSize)}};
    QJsonArray notes;
    for (const auto& n : r.notes) notes.append(QString::fromStdString(n));
    o["notes"] = notes;
    if (!r.suggest.empty()) o["suggest"] = QString::fromStdString(r.suggest);
    return o;
}

QJsonObject windowAnswer()
{
    const dn::SculptStrokeRun& last = dn::lastSculptStroke();
    QJsonArray reports;
    for (const auto& [id, report] : last.reports) {
        QJsonObject o = reportJson(report);
        o["id"] = qint64(id);
        reports.append(o);
    }
    return {{"ok", true}, {"serial", qint64(last.serial)}, {"dry", last.dry}, {"reports", reports}};
}

// ---- card SCULPT-AI-B: what changed since a mark

QJsonObject evaluationJson(const dn::SculptEvaluation& e)
{
    auto pt = [](const ON_3dPoint& p) { return xyz(ON_3dVector(p)); };
    QJsonObject o{{"points", e.points}, {"moved", e.moved}, {"same_points", e.samePoints}, {"threshold", rounded(e.threshold)}};
    QJsonObject n{{"max_out", rounded(e.maxOut)}, {"max_in", rounded(e.maxIn)}, {"mean", rounded(e.mean)}, {"median_distance", rounded(e.median)},
                  {"p90_distance", rounded(e.p90)}, {"out_share", rounded(e.outShare)}, {"in_share", rounded(e.inShare)}};
    if (e.maxOut > 0) n["max_out_at"] = pt(e.maxOutAt);
    if (e.maxIn < 0) n["max_in_at"] = pt(e.maxInAt);
    o["normal"] = n;
    if (e.samePoints) o["sideways_max"] = rounded(e.sideways);
    QJsonObject v{{"added", rounded(e.added)}, {"taken", rounded(e.taken)}, {"net", rounded(e.added - e.taken)}};
    if (e.volumes) v["before"] = rounded(e.volumeBefore), v["after"] = rounded(e.volumeAfter), v["change"] = rounded(e.volumeAfter - e.volumeBefore);
    else v["not_measured"] = QString::fromStdString(e.volumeWhy);
    o["volume"] = v;
    o["box_change"] = QJsonObject{{"min", xyz(e.boxMin)}, {"max", xyz(e.boxMax)}, {"size", xyz(e.boxMax - e.boxMin)}};
    QJsonArray places;
    for (const auto& r : e.regions)
        places.append(QJsonObject{{"direction", r.out ? "out" : "in"}, {"peak", rounded(r.peak)}, {"peak_at", pt(r.peakAt)}, {"centre", pt(r.centre)},
                                  {"size", xyz(r.size)}, {"volume", rounded(r.volume)}, {"points", r.points}});
    o["places"] = places;
    o["places_in_all"] = e.regionCount;
    QJsonObject outlines;
    for (const auto& k : e.outlines)
        outlines[QString::fromLatin1(k.view).toLower()] =
            QJsonObject{{"before", QJsonObject{{"width", rounded(k.widthBefore)}, {"height", rounded(k.heightBefore)}, {"area", rounded(k.areaBefore)}}},
                        {"after", QJsonObject{{"width", rounded(k.widthAfter)}, {"height", rounded(k.heightAfter)}, {"area", rounded(k.areaAfter)}}},
                        {"area_change", rounded(k.areaAfter - k.areaBefore)}};
    o["outlines"] = outlines;
    QJsonArray notes;
    for (const auto& t : e.notes) notes.append(QString::fromStdString(t));
    o["notes"] = notes;
    return o;
}

// The object as it is now, three views side by side (Top, Front, Right), each point coloured by how far it went: red out,
// blue in, the strongest colour at the furthest; grey where nothing moved, lit by which way each face turns.
QImage evaluationPicture(const dn::SculptEvaluation& e, int cell)
{
    QImage img(cell * 3, cell, QImage::Format_RGB32);
    img.fill(qRgb(255, 255, 255));
    if (e.at.empty()) return img;
    ON_BoundingBox box;
    for (const ON_3dPoint& p : e.at) box.Set(p, box.IsValid());
    const double far = std::max({e.maxOut, -e.maxIn, 1e-300});
    // Each view: across, up, and the axis towards the viewer with its sign.
    const struct {
        int u, v, w;
        double towards;
    } views[3] = {{0, 1, 2, 1.0}, {0, 2, 1, -1.0}, {1, 2, 0, 1.0}};
    const double span = std::max({box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y, box.m_max.z - box.m_min.z, 1e-12});
    const double scale = (cell - 16) / span;
    std::vector<double> depth(size_t(cell) * cell);
    for (int k = 0; k < 3; ++k) {
        std::fill(depth.begin(), depth.end(), -1e300);
        const auto& V = views[k];
        const double cu = 0.5 * (box.m_min[V.u] + box.m_max[V.u]), cv = 0.5 * (box.m_min[V.v] + box.m_max[V.v]);
        auto px = [&](const ON_3dPoint& p, double& x, double& y) {
            x = cell * 0.5 + (p[V.u] - cu) * scale;
            y = cell * 0.5 - (p[V.v] - cv) * scale;
        };
        auto tri = [&](int a, int b, int c) {
            const ON_3dPoint &A = e.at[size_t(a)], &B = e.at[size_t(b)], &C = e.at[size_t(c)];
            double ax, ay, bx, by, cx, cy;
            px(A, ax, ay), px(B, bx, by), px(C, cx, cy);
            const double det = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
            if (std::abs(det) < 1e-12) return;
            ON_3dVector nrm = ON_CrossProduct(B - A, C - A);
            nrm.Unitize();
            const double lit = 0.55 + 0.45 * std::abs(nrm[V.w]);
            const int x0 = std::max(0, int(std::floor(std::min({ax, bx, cx})))), x1 = std::min(cell - 1, int(std::ceil(std::max({ax, bx, cx}))));
            const int y0 = std::max(0, int(std::floor(std::min({ay, by, cy})))), y1 = std::min(cell - 1, int(std::ceil(std::max({ay, by, cy}))));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const double qx = x + 0.5, qy = y + 0.5;
                    const double w0 = ((bx - qx) * (cy - qy) - (cx - qx) * (by - qy)) / det, w1 = ((cx - qx) * (ay - qy) - (ax - qx) * (cy - qy)) / det, w2 = 1 - w0 - w1;
                    if (w0 < -1e-6 || w1 < -1e-6 || w2 < -1e-6) continue;
                    const double z = V.towards * (w0 * A[V.w] + w1 * B[V.w] + w2 * C[V.w]);
                    double& held = depth[size_t(y) * cell + x];
                    if (z <= held) continue;
                    held = z;
                    const double d = w0 * e.distance[size_t(a)] + w1 * e.distance[size_t(b)] + w2 * e.distance[size_t(c)];
                    const double t = std::abs(d) <= e.threshold ? 0 : std::min(1.0, 0.25 + 0.75 * std::abs(d) / far);
                    const double grey = 205 * lit;
                    const double r = d > 0 ? 225 : 40, g = d > 0 ? 45 : 90, b = d > 0 ? 40 : 225;
                    img.setPixel(k * cell + x, y, qRgb(int(grey + (r * lit - grey) * t), int(grey + (g * lit - grey) * t), int(grey + (b * lit - grey) * t)));
                }
        };
        for (const auto& F : e.faces) {
            if (F[0] < 0) continue;
            tri(F[0], F[1], F[2]);
            if (F[3] >= 0 && F[3] != F[2]) tri(F[0], F[2], F[3]);
        }
    }
    return img;
}

QJsonObject evaluationAnswer(bool picture)
{
    const dn::SculptEvaluateRun& last = dn::lastSculptEvaluate();
    QJsonObject out{{"ok", true}, {"serial", qint64(last.serial)}};
    if (!last.serial || !last.evaluation.ok) return out;
    QJsonObject report = evaluationJson(last.evaluation);
    report["id"] = qint64(last.id);
    report["since"] = QString::fromStdString(last.against);
    out["report"] = report;
    if (picture && last.evaluation.moved > 0) {
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        if (evaluationPicture(last.evaluation, 360).save(&buffer, "PNG")) out["png"] = QString::fromLatin1(png.toBase64());
    }
    return out;
}

// ---- card SCULPT-AI-C: the form read in numbers

namespace {

bool point3(const QJsonValue& v, ON_3dPoint& p)
{
    const QJsonArray a = v.toArray();
    if (a.size() != 3 || !a[0].isDouble() || !a[1].isDouble() || !a[2].isDouble()) return false;
    p = ON_3dPoint(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
    return true;
}

QJsonObject curvatureJson(const dn::ProbeCurvature& c)
{
    if (!c.ok) return {{"measured", false}, {"why", "too few points of the surface there to fit a curvature"}};
    auto k = [](double v) { return QJsonValue(std::abs(v) < 1e-12 ? 0.0 : QString::number(v, 'g', 4).toDouble()); };
    QJsonObject o{{"at", xyz(ON_3dVector(c.at))}, {"normal", QJsonArray{QString::number(c.normal.x, 'f', 3).toDouble(), QString::number(c.normal.y, 'f', 3).toDouble(),
                                                                      QString::number(c.normal.z, 'f', 3).toDouble()}},
                  {"k1", k(c.k1)}, {"k2", k(c.k2)}, {"mean", k(c.mean)}, {"gauss", k(c.gauss)}, {"shape", c.shape}};
    // The radius of the tighter bend, when there is one: what a hand would call "how round".
    const double tight = std::max(std::abs(c.k1), std::abs(c.k2));
    if (tight > 1e-12 && std::string(c.shape) != "flat") o["tightest_radius"] = rounded(1.0 / tight);
    return o;
}

}  // namespace

QJsonObject probeAnswer(const dn::Document& doc, const QJsonObject& req)
{
    auto no = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };
    dn::ObjectId id = 0;
    if (req.value(QStringLiteral("id")).isDouble()) id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
    else {
        const auto sel = doc.selected();
        if (sel.size() != 1) return no(QStringLiteral("sculpt op=probe: id is the object to read (or have exactly one selected)."));
        id = sel.front();
    }
    const dn::Object* object = doc.find(id);
    if (!object || !object->geometry) return no(QStringLiteral("sculpt op=probe: no object with id %1.").arg(qint64(id)));
    std::string why;
    const ON_Mesh mesh = dn::probeMesh(*object->geometry, why);
    if (!why.empty()) return no(QStringLiteral("sculpt op=probe: object %1 cannot be read: %2.").arg(qint64(id)).arg(QString::fromStdString(why)));
    QString what = req.value(QStringLiteral("what")).toString().toLower();
    if (what.isEmpty())
        what = req.contains(QStringLiteral("at")) ? QStringLiteral("curvature")
               : req.contains(QStringLiteral("x")) || req.contains(QStringLiteral("y")) || req.contains(QStringLiteral("z")) || req.contains(QStringLiteral("plane")) ? QStringLiteral("section")
               : req.contains(QStringLiteral("from")) ? QStringLiteral("depth")
               : req.contains(QStringLiteral("centre")) ? QStringLiteral("curvature") : QString();
    QJsonObject out{{"ok", true}, {"id", qint64(id)}, {"what", what}};
    {  // What was given for another reading is said, not dropped in silence.
        QStringList other;
        const bool section = what == u"section", curvature = what == u"curvature", view = what == u"depth" || what == u"normals";
        for (const char* k : {"x", "y", "z", "plane", "outline"})
            if (!section && req.contains(QLatin1String(k))) other << QLatin1String(k);
        if (!curvature && req.contains(QStringLiteral("at"))) other << QStringLiteral("at");
        for (const char* k : {"from", "resolution"})
            if (!view && req.contains(QLatin1String(k))) other << QLatin1String(k);
        if (section && req.contains(QStringLiteral("centre"))) other << QStringLiteral("centre");
        if (!other.isEmpty() && !what.isEmpty())
            out["not_used"] = QStringLiteral("%1: not part of what=%2 (one reading a call: curvature takes at / centre radius, section x / y / z / plane / outline, "
                                             "depth and normals from / resolution / centre radius).").arg(other.join(QStringLiteral(", ")), what);
    }
    out["read_on"] = ON_Mesh::Cast(object->geometry.get()) ? QStringLiteral("the mesh, %1 points").arg(mesh.VertexCount())
                     : ON_SubD::Cast(object->geometry.get()) ? QStringLiteral("the SubD's smooth surface as a mesh, %1 points").arg(mesh.VertexCount())
                     : QStringLiteral("a fine mesh of the surface, %1 points").arg(mesh.VertexCount());
    ON_3dPoint centre;
    const bool hasCentre = point3(req.value(QStringLiteral("centre")), centre);
    const double radius = req.value(QStringLiteral("radius")).toDouble(0);
    if (req.contains(QStringLiteral("centre")) && !hasCentre) return no(QStringLiteral("sculpt op=probe: centre is [x, y, z]."));
    if (hasCentre && !(radius > 0)) return no(QStringLiteral("sculpt op=probe: centre= needs radius= (model units, over 0)."));

    if (what == u"curvature") {
        const QJsonArray at = req.value(QStringLiteral("at")).toArray();
        if (at.isEmpty() && !hasCentre) return no(QStringLiteral("sculpt op=probe what=curvature: give at=[[x, y, z], ...] (places) or centre=[x, y, z] radius= (a region)."));
        if (at.size() > 64) return no(QStringLiteral("sculpt op=probe what=curvature: at most 64 places a call (%1 given); a region (centre= radius=) reads many at once.").arg(at.size()));
        const dn::CurvatureProbe probe(mesh);
        QJsonArray places;
        for (const QJsonValue& v : at) {
            ON_3dPoint p;
            if (!point3(v, p)) return no(QStringLiteral("sculpt op=probe: each place of at= is [x, y, z]."));
            const dn::ProbeCurvature c = probe.at(p);
            QJsonObject o = curvatureJson(c);
            o["asked"] = xyz(ON_3dVector(p));
            if (c.distance > 2 * probe.edgeLength()) o["off_the_surface_by"] = rounded(c.distance);
            places.append(o);
        }
        if (!at.isEmpty()) out["places"] = places;
        if (hasCentre) {
            const dn::ProbeRegion r = probe.region(centre, radius);
            if (!r.ok) out["region"] = QJsonObject{{"measured", false}, {"why", QString::fromStdString(r.why)}};
            else {
                auto share = [](double v) { return QString::number(v, 'f', 2).toDouble(); };
                auto k = [](double v) { return QString::number(v, 'g', 4).toDouble(); };
                out["region"] = QJsonObject{{"centre", xyz(ON_3dVector(centre))}, {"radius", rounded(radius)}, {"points_fitted", r.points},
                                            {"mean_curvature", QJsonObject{{"min", k(r.meanMin)}, {"median", k(r.meanMedian)}, {"max", k(r.meanMax)}}},
                                            {"parts", QJsonObject{{"convex", share(r.convex)}, {"concave", share(r.concave)}, {"saddle", share(r.saddle)}, {"flat", share(r.flat)}}},
                                            {"sharpest", curvatureJson(r.sharpest)}, {"flattest", curvatureJson(r.flattest)}};
            }
        }
        out["units"] = QStringLiteral("k1 >= k2, in 1 / model unit; positive bulges out, negative is hollow. Fitted over about %1 round each place (2 to 3 faces): "
                                      "smaller features than that are not seen.").arg(rounded(2.6 * probe.edgeLength()));
        return out;
    }
    if (what == u"section") {
        std::vector<std::pair<QString, ON_Plane>> planes;
        const char* axes[3] = {"x", "y", "z"};
        for (int a = 0; a < 3; ++a)
            for (const QJsonValue& v : req.value(QLatin1String(axes[a])).toArray()) {
                if (!v.isDouble()) return no(QStringLiteral("sculpt op=probe what=section: %1 is a list of numbers.").arg(QLatin1String(axes[a])));
                ON_3dPoint o(0, 0, 0);
                ON_3dVector n(0, 0, 0);
                o[a] = v.toDouble(), n[a] = 1;
                planes.push_back({QStringLiteral("%1=%2").arg(QLatin1String(axes[a])).arg(v.toDouble()), ON_Plane(o, n)});
            }
        if (req.contains(QStringLiteral("plane"))) {
            const QJsonArray p = req.value(QStringLiteral("plane")).toArray();
            ON_3dVector n(p.size() == 6 ? p[3].toDouble() : 0, p.size() == 6 ? p[4].toDouble() : 0, p.size() == 6 ? p[5].toDouble() : 0);
            if (p.size() != 6 || !n.Unitize()) return no(QStringLiteral("sculpt op=probe what=section: plane is [ox, oy, oz, nx, ny, nz], its normal not zero."));
            planes.push_back({QStringLiteral("plane"), ON_Plane(ON_3dPoint(p[0].toDouble(), p[1].toDouble(), p[2].toDouble()), n)});
        }
        if (planes.empty()) return no(QStringLiteral("sculpt op=probe what=section: say where to cut: z=[30, 60] (or x=, y=, plane=[ox, oy, oz, nx, ny, nz])."));
        if (planes.size() > 32) return no(QStringLiteral("sculpt op=probe what=section: at most 32 cuts a call (%1 given).").arg(planes.size()));
        const int outline = std::clamp(req.value(QStringLiteral("outline")).toInt(0), 0, 200);
        QJsonArray cuts;
        for (const auto& [label, plane] : planes) {
            const std::vector<dn::SectionLoop> loops = dn::meshSectionsAt(mesh, plane);
            QJsonArray list;
            for (const dn::SectionLoop& l : loops) {
                QJsonObject o{{"centre", xyz(ON_3dVector(l.centre))}, {"width", rounded(l.width)}, {"thickness", rounded(l.thickness)}, {"area", rounded(l.area)},
                              {"perimeter", rounded(l.perimeter)}, {"closed", l.closed},
                              {"box", QJsonObject{{"min", xyz(ON_3dVector(l.box.m_min))}, {"max", xyz(ON_3dVector(l.box.m_max))}}}};
                if (outline > 0 && l.points.size() > 1) {
                    QJsonArray pts;
                    const size_t n = l.points.size() - (l.closed ? 1 : 0), take = std::min<size_t>(size_t(outline), n);
                    for (size_t k = 0; k < take; ++k) pts.append(xyz(ON_3dVector(l.points[k * n / take])));
                    o["outline"] = pts;
                }
                list.append(o);
            }
            cuts.append(QJsonObject{{"at", label}, {"loops", list}});
        }
        out["cuts"] = cuts;
        return out;
    }
    if (what == u"depth" || what == u"normals") {
        ON_3dVector look(0, 1, 0);
        QString side = QStringLiteral("Front");
        const QJsonValue from = req.value(QStringLiteral("from"));
        if (from.isString()) {
            const QString f = from.toString().toLower();
            look = f == u"top" ? ON_3dVector(0, 0, -1) : f == u"bottom" ? ON_3dVector(0, 0, 1) : f == u"front" ? ON_3dVector(0, 1, 0) : f == u"back" ? ON_3dVector(0, -1, 0)
                   : f == u"right" ? ON_3dVector(-1, 0, 0) : f == u"left" ? ON_3dVector(1, 0, 0) : ON_3dVector(0, 0, 0);
            if (look.IsZero()) return no(QStringLiteral("sculpt op=probe: from is Top, Bottom, Front, Back, Right, Left, or the way of looking [dx, dy, dz]."));
            side = from.toString();
        } else if (from.isArray()) {
            ON_3dPoint d;
            if (!point3(from, d) || !ON_3dVector(d).Length()) return no(QStringLiteral("sculpt op=probe: from as a direction is [dx, dy, dz], not zero."));
            look = ON_3dVector(d), side = QStringLiteral("direction");
        } else if (!from.isUndefined() && !from.isNull()) return no(QStringLiteral("sculpt op=probe: from is a side's name or [dx, dy, dz]."));
        const int resolution = std::clamp(req.value(QStringLiteral("resolution")).toInt(24), 4, 96);
        const dn::ProbeView v = dn::probeView(mesh, look, resolution, hasCentre ? &centre : nullptr, radius);
        if (!v.ok) return no(QStringLiteral("sculpt op=probe: %1.").arg(QString::fromStdString(v.why)));
        auto unit = [](const ON_3dVector& a) { return QJsonArray{QString::number(a.x, 'f', 3).toDouble(), QString::number(a.y, 'f', 3).toDouble(), QString::number(a.z, 'f', 3).toDouble()}; };
        out["from"] = side;
        out["columns"] = v.columns, out["rows"] = v.rows, out["cell"] = rounded(v.cell), out["filled_cells"] = v.filled;
        out["corner"] = xyz(ON_3dVector(v.corner));
        out["right"] = unit(v.right), out["down"] = unit(-v.up), out["away"] = unit(-v.toViewer);
        out["how_to_read"] = QStringLiteral("grid[row][column], row 0 the top; the model point of a cell = corner + (column + 0.5) x cell x right + (row + 0.5) x cell x down + "
                                            "depth x away. null: nothing there.");
        // Depths to a hundredth of a cell (never coarser than what rounded() keeps).
        const double step = std::pow(10.0, std::floor(std::log10(std::max(v.cell, 1e-12))) - 2);
        QJsonArray grid;
        for (int r = 0; r < v.rows; ++r) {
            QJsonArray row;
            for (int c = 0; c < v.columns; ++c) {
                const size_t k = size_t(r) * v.columns + c;
                if (v.depth[k] < 0) row.append(QJsonValue());
                else if (what == u"depth") row.append(QString::number(std::round(v.depth[k] / step) * step, 'g', 6).toDouble());
                else row.append(QJsonArray{QString::number(v.normal[k].x, 'f', 2).toDouble(), QString::number(v.normal[k].y, 'f', 2).toDouble(), QString::number(v.normal[k].z, 'f', 2).toDouble()});
            }
            grid.append(row);
        }
        if (req.value(QStringLiteral("picture")).toBool(true)) {
            // The same grid as a picture, each cell a square: depth light where near and dark where far, normals in the
            // usual colours (x to red, y to green, z to blue); white where nothing is.
            const int px = std::max(2, 384 / std::max(v.columns, v.rows));
            QImage img(v.columns * px, v.rows * px, QImage::Format_RGB32);
            img.fill(qRgb(255, 255, 255));
            for (int r = 0; r < v.rows; ++r)
                for (int c = 0; c < v.columns; ++c) {
                    const size_t k = size_t(r) * v.columns + c;
                    if (v.depth[k] < 0) continue;
                    QRgb colour;
                    if (what == u"depth") {
                        const int g = int(235 - 200 * (v.depthMax > 0 ? v.depth[k] / v.depthMax : 0));
                        colour = qRgb(g, g, g);
                    } else colour = qRgb(int(127.5 + 127.5 * v.normal[k].x), int(127.5 + 127.5 * v.normal[k].y), int(127.5 + 127.5 * v.normal[k].z));
                    for (int y = 0; y < px; ++y)
                        for (int x = 0; x < px; ++x) img.setPixel(c * px + x, r * px + y, colour);
                }
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            if (img.save(&buffer, "PNG")) out["png"] = QString::fromLatin1(png.toBase64());
        }
        if (what == u"depth") out["depth_max"] = rounded(v.depthMax);
        else out["normal_axes"] = QStringLiteral("[right, up, to the viewer]: [0, 0, 1] faces the viewer, [1, 0, 0] turns to the right.");
        out["grid"] = grid;
        return out;
    }
    return no(QStringLiteral("sculpt op=probe: what is curvature, section, depth or normals."));
}

QJsonObject maskAnswer(const dn::Document& doc, const QJsonObject& req)
{
    auto no = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };
    std::vector<dn::ObjectId> ids;
    const QJsonValue v = req.value(QStringLiteral("id"));
    if (v.isDouble()) ids.push_back(dn::ObjectId(v.toDouble()));
    else if (v.isArray()) {
        for (const auto& x : v.toArray())
            if (x.isDouble()) ids.push_back(dn::ObjectId(x.toDouble()));
    } else {
        for (dn::ObjectId id : doc.selected())
            if (const dn::Object* o = doc.find(id); o && o->geometry && dn::sculptNetOf(*o->geometry)) ids.push_back(id);
    }
    if (ids.empty()) return no(QStringLiteral("sculpt op=mask: id is the object to read, or a list of them (or have meshes, SubDs or surfaces selected)."));
    QJsonArray objects;
    for (dn::ObjectId id : ids) {
        const dn::Object* object = doc.find(id);
        if (!object || !object->geometry) return no(QStringLiteral("sculpt op=mask: no object with id %1.").arg(qint64(id)));
        const auto s = dn::maskSurfaceOf(*object->geometry);
        if (!s) return no(QStringLiteral("sculpt op=mask: object %1 is not a mesh, SubD, surface or polysurface.").arg(qint64(id)));
        const dn::MaskReport r = dn::maskReport(*s, s->net.mask);
        QJsonObject o{{"id", qint64(id)},
                      {"points", r.points},
                      {"masked_points", r.masked},
                      {"partly_masked_points", r.partly},
                      {"area", rounded(r.area)},
                      {"masked_area", rounded(r.maskedArea)},
                      {"masked_percent", r.area > 0 ? rounded(100.0 * r.maskedArea / r.area) : 0.0}};
        if (r.box.IsValid())
            o["masked_box"] = QJsonObject{{"min", xyz(ON_3dVector(r.box.m_min))}, {"max", xyz(ON_3dVector(r.box.m_max))}, {"size", xyz(r.box.Diagonal())}};
        objects.append(o);
    }
    QJsonObject out = objects.size() == 1 ? objects.at(0).toObject() : QJsonObject{{"objects", objects}};
    out["ok"] = true;
    return out;
}

QJsonObject levelsAnswer(const dn::Document& doc, const QJsonObject& req)
{
    auto no = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };
    dn::ObjectId id = 0;
    if (req.value(QStringLiteral("id")).isDouble()) id = dn::ObjectId(req.value(QStringLiteral("id")).toDouble());
    else {
        const auto sel = doc.selected();
        if (sel.size() != 1) return no(QStringLiteral("sculpt op=levels: id is the object to read (or have exactly one selected)."));
        id = sel.front();
    }
    const dn::Object* object = doc.find(id);
    if (!object || !object->geometry) return no(QStringLiteral("sculpt op=levels: no object with id %1.").arg(qint64(id)));
    if (!ON_Mesh::Cast(object->geometry.get()))
        return no(QStringLiteral("sculpt op=levels: object %1 is not a mesh. Levels and layers are kept on meshes (Sculpt's Remesh makes a mesh of a SubD or a surface).").arg(qint64(id)));
    const dn::SculptLevelsState s = dn::sculptLevelsState(*object->geometry);
    QJsonObject out{{"ok", true}, {"id", qint64(id)}, {"has", s.has}};
    if (!s.has) {
        out["note"] = QStringLiteral("No levels or layers yet. run_command \"SculptLevels Add\" makes the mesh level 0 and subdivides it once; "
                                     "\"SculptLayer New Name=...\" makes a layer on the mesh as it is.");
        return out;
    }
    out["scheme"] = QString::fromStdString(s.scheme);
    out["current_level"] = s.current;
    QJsonArray levels;
    for (size_t k = 0; k < s.levels.size(); ++k) {
        QJsonObject l{{"level", int(k)}, {"points", s.levels[k].points}, {"faces", s.levels[k].faces}};
        if (int(k) == s.current) l["shown"] = true;
        levels.append(l);
    }
    out["levels"] = levels;
    QJsonArray layers;
    for (const dn::SculptLayerInfo& l : s.layers) {
        QJsonObject o{{"name", QString::fromStdString(l.name)}, {"level", l.level}, {"strength", rounded(l.strength)}, {"on", l.on},
                      {"points_moved", l.moved}, {"largest_move", rounded(l.maxMove)}};
        if (l.current) o["current"] = true;
        layers.append(o);
    }
    out["layers"] = layers;
    if (!s.why.empty()) out["problem"] = QString::fromStdString(s.why) + QLatin1Char('.');
    else if (s.pending)
        out["sculpted_since"] = QJsonObject{{"points", s.pending}, {"largest_move", rounded(s.pendingMax)}, {"will_be_kept_in", QString::fromStdString(s.pendingTo)}};
    return out;
}

std::optional<QJsonObject> call(const CallTool& callTool, const Ask& ask, const QString& name, const QJsonObject& args)
{
    if (name != u"sculpt") return std::nullopt;
    if (const QString op = args.value(QStringLiteral("op")).toString().toLower(); op == u"levels" || op == u"layers") {  // card SCULPT-AI-F: a read
        QJsonObject req{{"cmd", QStringLiteral("sculpt_levels")}};
        if (args.contains(QStringLiteral("id"))) req["id"] = args.value(QStringLiteral("id"));
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return textResult(r.value(QStringLiteral("error")).toString(QStringLiteral("sculpt op=levels: no answer from Sophicfire.")), true);
        QJsonObject shown = r;
        shown.remove(QStringLiteral("ok"));
        return textResult(QString::fromUtf8(QJsonDocument(shown).toJson(QJsonDocument::Compact)), false);
    }
    if (args.value(QStringLiteral("op")).toString().toLower() == u"mask") {  // card SCULPT-AI-G
        auto read = [&](const QJsonValue& id) {
            QJsonObject req{{"cmd", QStringLiteral("sculpt_mask")}};
            if (!id.isUndefined()) req["id"] = id;
            return ask(req);
        };
        auto shown = [](QJsonObject r) {
            r.remove(QStringLiteral("ok"));
            return QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact));
        };
        const QJsonValue id = args.contains(QStringLiteral("id")) ? args.value(QStringLiteral("id")) : QJsonValue(QJsonValue::Undefined);
        if (args.value(QStringLiteral("read")).toBool() || !args.contains(QStringLiteral("rule"))) {
            const QJsonObject r = read(id);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(r.value(QStringLiteral("error")).toString(QStringLiteral("sculpt op=mask: no answer from Sophicfire.")), true);
            return textResult(shown(r), false);
        }
        QString why;
        const QString line = maskLine(args, why);
        if (line.isEmpty()) return textResult(why, true);
        QJsonObject r = callTool(QStringLiteral("run_command"), {{"command", line}});
        QJsonArray content = r.value(QStringLiteral("content")).toArray();
        content.prepend(QJsonObject{{"type", "text"}, {"text", QStringLiteral("ran: %1").arg(line)}});
        // What is masked now, as JSON (after a refusal too: the mask is as it was).
        if (const QJsonObject now = read(id); now.value(QStringLiteral("ok")).toBool())
            content.append(QJsonObject{{"type", "text"}, {"text", QStringLiteral("report: ") + shown(now)}});
        r["content"] = content;
        return r;
    }
    if (args.value(QStringLiteral("op")).toString().toLower() == u"probe") {  // card SCULPT-AI-C: a read, no command
        QJsonObject req = args;
        req.remove(QStringLiteral("op"));
        req["cmd"] = QStringLiteral("sculpt_probe");
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return textResult(r.value(QStringLiteral("error")).toString(QStringLiteral("sculpt op=probe: no answer from Sophicfire.")), true);
        QJsonObject shown = r;
        shown.remove(QStringLiteral("ok"));
        const QString png = shown.take(QStringLiteral("png")).toString();
        const bool depthPicture = shown.value(QStringLiteral("what")).toString() == u"depth";
        // The grid one row a line, so it reads as the picture it is.
        QString text;
        if (shown.contains(QStringLiteral("grid"))) {
            const QJsonArray grid = shown.take(QStringLiteral("grid")).toArray();
            text = QString::fromUtf8(QJsonDocument(shown).toJson(QJsonDocument::Compact)) + QStringLiteral("\ngrid:\n");
            for (const QJsonValue& row : grid) text += QString::fromUtf8(QJsonDocument(row.toArray()).toJson(QJsonDocument::Compact)) + QLatin1Char('\n');
        } else text = QString::fromUtf8(QJsonDocument(shown).toJson(QJsonDocument::Compact));
        QJsonObject result = textResult(text.trimmed(), false);
        if (!png.isEmpty()) {
            QJsonArray content = result.value(QStringLiteral("content")).toArray();
            content.append(QJsonObject{{"type", "text"},
                                       {"text", depthPicture ? QStringLiteral("picture: the same grid, light where near, dark where far, white where nothing is.")
                                                             : QStringLiteral("picture: the same grid, the normal's right / up / to-the-viewer parts as red / green / blue.")}});
            content.append(QJsonObject{{"type", "image"}, {"data", png}, {"mimeType", "image/png"}});
            result["content"] = content;
        }
        return result;
    }
    QString why;
    const QString line = commandLine(args, why);
    if (line.isEmpty()) return textResult(why, true);
    const QString op = args.value(QStringLiteral("op")).toString(QStringLiteral("stroke")).toLower();
    if (op != u"stroke") {  // card SCULPT-AI-B
        const bool picture = args.value(QStringLiteral("picture")).toBool(true);
        const qint64 before = op == u"evaluate" ? ask({{"cmd", "sculpt_evaluation"}, {"picture", false}}).value(QStringLiteral("serial")).toInteger(-1) : -1;
        QJsonObject r = callTool(QStringLiteral("run_command"), {{"command", line}});
        QJsonArray content = r.value(QStringLiteral("content")).toArray();
        content.prepend(QJsonObject{{"type", "text"}, {"text", QStringLiteral("ran: %1").arg(line)}});
        if (op == u"evaluate") {
            const QJsonObject last = ask({{"cmd", "sculpt_evaluation"}, {"picture", picture}});
            if (last.value(QStringLiteral("ok")).toBool() && last.value(QStringLiteral("serial")).toInteger(-1) != before && last.contains(QStringLiteral("report"))) {
                content.append(QJsonObject{{"type", "text"},
                                           {"text", QStringLiteral("report: ") + QString::fromUtf8(QJsonDocument(last.value(QStringLiteral("report")).toObject()).toJson(QJsonDocument::Compact))}});
                if (last.contains(QStringLiteral("png"))) {
                    content.append(QJsonObject{{"type", "text"}, {"text", QStringLiteral("picture: Top, Front, Right (left to right); red went out, blue went in, grey did not move.")}});
                    content.append(QJsonObject{{"type", "image"}, {"data", last.value(QStringLiteral("png")).toString()}, {"mimeType", "image/png"}});
                }
            }
        }
        r["content"] = content;
        return r;
    }
    const qint64 before = ask({{"cmd", "sculpt_report"}}).value(QStringLiteral("serial")).toInteger(-1);
    QJsonObject r = callTool(QStringLiteral("run_command"), {{"command", line}});
    QJsonArray content = r.value(QStringLiteral("content")).toArray();
    // Say which command it ran, so the same can be typed or put in a plan.
    content.prepend(QJsonObject{{"type", "text"}, {"text", QStringLiteral("ran: %1").arg(line)}});
    // This run's report as JSON (none when the command was refused: its words say why).
    const QJsonObject last = ask({{"cmd", "sculpt_report"}});
    if (last.value(QStringLiteral("ok")).toBool() && last.value(QStringLiteral("serial")).toInteger(-1) != before) {
        const QJsonArray reports = last.value(QStringLiteral("reports")).toArray();
        QJsonObject report = reports.size() == 1 ? reports.at(0).toObject() : QJsonObject{{"objects", reports}};
        report["dry"] = last.value(QStringLiteral("dry")).toBool();
        content.append(QJsonObject{{"type", "text"}, {"text", QStringLiteral("report: ") + QString::fromUtf8(QJsonDocument(report).toJson(QJsonDocument::Compact))}});
    }
    r["content"] = content;
    return r;
}

}  // namespace dnmcp::sculpt
