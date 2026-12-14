// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41C: MCP's diagram tool (McpDiagram.h).
#include "McpDiagram.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

namespace dnmcp::diagram {

namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}
QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }
QString errorOf(const QJsonObject& r) { return r.value(QStringLiteral("error")).toString(QStringLiteral("refused")); }

QString rolesText(const QJsonObject& roles)
{
    QStringList parts;
    for (auto it = roles.begin(); it != roles.end(); ++it) parts << QStringLiteral("%1 %2").arg(it.value().toInt()).arg(it.key());
    return parts.join(QStringLiteral(", "));
}

QString checksText(const QJsonObject& c)
{
    QStringList out;
    if (c.value(QStringLiteral("ok")).toBool())
        out << QStringLiteral("checks: all good (red only on this step's objects; people and trees on the ground or a floor; the text band clear; the "
                              "step before and hidden edges shown; every object with a role seen on the picture).");
    else {
        out << QStringLiteral("checks: %1 problem(s) — fix them and draw again:").arg(c.value(QStringLiteral("problems")).toArray().size());
        for (const auto& p : c.value(QStringLiteral("problems")).toArray()) out << QStringLiteral("  - ") + p.toString();
    }
    for (const auto& n : c.value(QStringLiteral("notes")).toArray()) out << QStringLiteral("  (") + n.toString() + QStringLiteral(")");  // card 44G
    return out.join(QLatin1Char('\n'));
}

// Card 51D: op=view's answer: the views and sheets, what was drawn (numbers, checks, notes), the files, the picture.
QJsonObject viewResult(const QJsonObject& a, const QJsonObject& r)
{
    QStringList out;
    const QString action = a.value(QStringLiteral("action")).toString(QStringLiteral("list"));
    if (r.contains(QStringLiteral("views"))) {
        const QJsonArray vs = r.value(QStringLiteral("views")).toArray(), ss = r.value(QStringLiteral("sheets")).toArray();
        out << QStringLiteral("%1 view(s), %2 sheet(s) in the document (kept in the 3dm; open ones redraw a second after the model stops changing):").arg(vs.size()).arg(ss.size());
        for (const auto& v : vs) out << QStringLiteral("  view ") + v.toObject().value(QStringLiteral("about")).toString();
        for (const auto& v : ss) {
            QStringList names;
            for (const auto& n : v.toObject().value(QStringLiteral("views")).toArray()) names << n.toString();
            out << QStringLiteral("  sheet %1: %2").arg(v.toObject().value(QStringLiteral("name")).toString(), names.join(QStringLiteral(", ")));
        }
        QStringList floors;
        for (const auto& f : r.value(QStringLiteral("floors")).toArray()) floors << f.toObject().value(QStringLiteral("label")).toString();
        if (!floors.isEmpty()) out << QStringLiteral("floors a plan can cut (level=): %1").arg(floors.join(QStringLiteral(", ")));
    }
    if (r.contains(QStringLiteral("name"))) out << QStringLiteral("%1: %2").arg(action, r.value(QStringLiteral("name")).toString());
    QJsonArray images;
    auto drawnText = [&](const QString& name, const QJsonObject& d) {
        out << QStringLiteral("%1drawn: %2 x %3, %4 tile(s)").arg(name.isEmpty() ? QString() : name + QStringLiteral(" "))
                   .arg(d.value(QStringLiteral("width")).toDouble(), 0, 'f', 0)
                   .arg(d.value(QStringLiteral("height")).toDouble(), 0, 'f', 0)
                   .arg(d.value(QStringLiteral("tiles")).toInt());
        for (const auto& n : d.value(QStringLiteral("numbers")).toArray()) out << QStringLiteral("  numbers: ") + n.toString();
        const QJsonArray problems = d.value(QStringLiteral("problems")).toArray();
        if (problems.isEmpty()) out << QStringLiteral("  checks: all good");
        for (const auto& p : problems) out << QStringLiteral("  check: ") + p.toString();
        for (const auto& n : d.value(QStringLiteral("notes")).toArray()) out << QStringLiteral("  note: ") + n.toString();
        if (d.contains(QStringLiteral("png"))) images.append(QJsonObject{{"type", "image"}, {"data", d.value(QStringLiteral("png")).toString()}, {"mimeType", "image/png"}});
    };
    const QJsonValue drawn = r.value(QStringLiteral("drawn"));
    if (r.contains(QStringLiteral("exported"))) {
        QStringList files;
        for (const auto& f : r.value(QStringLiteral("exported")).toArray()) files << f.toString();
        out << QStringLiteral("written: %1").arg(files.join(QStringLiteral(", ")));
        const QJsonObject each = drawn.toObject();
        for (auto it = each.begin(); it != each.end(); ++it) drawnText(it.key(), it.value().toObject());
    } else if (drawn.isObject()) {
        drawnText(QString(), drawn.toObject());
    }
    QJsonArray content{QJsonObject{{"type", "text"}, {"text", out.join(QLatin1Char('\n'))}}};
    for (const auto& i : images) content.append(i);
    return QJsonObject{{"content", content}};
}

}  // namespace

QJsonObject tool()
{
    return {
        {"name", "diagram"},
        {"description",
         QStringLiteral(
             "Card 41C: architectural step diagrams drawn from the real model in the user's diagram grammar (white masses, black outlines; red = what "
             "this step does; red dashes = what it removes; black dashes = the step before; yellow = sun; yellow-green = landscape; programme "
             "colours), any form (boxes, curved roofs, SubD), occlusion computed. op=draw (default; Read Only unless export=) draws one tile or a "
             "set and answers the picture (PNG) and the grammar's checks: red only on this step's objects, people and trees on the ground or a "
             "floor, the text band clear, the step before (ghost) and hidden edges shown, and every object with a role seen on the picture (not "
             "drawing nothing, not covered, not red on red: each such problem names the object and the fix); fix what fails and draw again. source=storyboard: one tile "
             "per built storyboard frame, each compared with the frame before (added or changed = this step's, red; gone = removed, red dashes; a "
             "replaced mass: the old one black dashed, what it lost red dashed, what it gained red); titles and captions are the frames' title and "
             "sentence (the user edits them in the storyboard window; titles= / captions= override here). source=model (everything shown, one tile), "
             "selection, groups=[{ids, title, caption, roles: {\"id\": role}, changed: true when this tile changes the masses of the one before}] (one tile each; roles here only for this drawing), layers (the "
             "Diagram layer's sublayers), example. view=axon (default) | plan | section | viewport. export=/path/diagram.svg|.pdf|.png writes the "
             "file (Modeling). op=roles ids=[...] role=... (Modeling): kept in the objects (Diagram.Role), one undo step: operated, removed, previous, "
             "sun, landscape, water, program:res|off|pub|com|edu|trn|her, context (surrounding blocks), hidden, and diagram objects: arrow / "
             "arrow_red (a line: fat black main force / red distributed), drop, guide, lot (lines), sun_icon (a point), sun_light (a closed curve), "
             "person, tree (points: feet where they stand), north, label (a point, text=), contour / contour_major (a terrain's contour lines: thin / heavier, broken under masses; card 45D). outline=none|dashed|solid. One sentence to a set "
             "(\"六步：场地 / 挤出 / 挖庭院 / 压低南翼争取日照 / 切开入口 / 程序上色\"): op=sequence steps=[{title: \"EXTRUDE  挤出\" (upper-case "
             "English, two spaces, the Chinese), caption: one sentence}] (Modeling) writes a storyboard frame per step, ready to build; then for "
             "each step: model it (run_command, run_code ...; set roles for context, arrows, people, programme colours; one mass with several "
             "programmes by height: op=roles ids=[id] bands=[{to: z, role}, {role}] cuts it and colours the pieces), then op=step_done frame=i "
             "(frames counted from 0 in every answer; the model as it is now is that step; the answer says what was added, changed and removed "
             "against the step before, and warns of a solid left overlapping another, e.g. a cutter whose Boolean failed); to change an earlier "
             "step: op=edit_step frame=i (the model goes back to it as built), change it, op=step_done frame=i (the later steps are played again "
             "on top where they can be; the answer names any to build again); only an earlier step's roles or marks' roles: op=roles frame=i ids=[...] "
             "role=... does all three in one call; finally op=draw source=storyboard. Change one thing per step; marks (arrows, labels, sun) "
             "and this-step roles show only in the step they were set in. Card 41F, op=analysis (one step, Read Only unless export=): ids=[the "
             "buildings] (default the selection), analyses=[sun, hours, radiation, wind, sight] (hours and radiation together: two sheets), view=axon "
             "(default) | plan, optional latitude, longitude, time_zone, month, day, "
             "hour, wind_direction, wind_speed, quality, eyes, targets, context_ids or context_layer (default every other mass shown is the "
             "surroundings): the Environment pack's nodes computed apart from the user's node editor (wind takes 5-30 s), drawn as analysis sheets "
             "in the grammar (sun: pale shadows, yellow light and sun path; hours / radiation: one yellow ramp in 5 bands; wind: blue-grey "
             "streamlines, red arrows where windy, comfort bands; sight: thin lines, blocked part red dashes); answers the picture and checks; "
             "export= writes it; open_nodes=true also puts the graph in the node editor. Card 42A adds to analyses: sunlight_code (residential "
             "sunlight to the Chinese code: hours of sun at each floor's window sill on 大寒 8-16 or 冬至 9-15 true solar time, white dots pass, red "
             "fail, a plan of each building's worst floor; the answer's sunlight.rows is the table), facade_radiation (a year's radiation on roofs "
             "and facades, one ramp), annual_wind (8 or 16 directions weighted by how often each blows: EPW, wind_frequencies or even; Lawson "
             "comfort from the speed exceeded 5% of the time; wind_speed is then the mean at 10 m); titles_by_kind / captions_by_kind change a "
             "sheet's words. Card 46B: terrain=auto (default: the largest terrain or open mesh under the buildings) | none | an id: sun hours, "
             "radiation and wind stand on that ground (its contours drawn, the wind's slice 1.5 m above it); canopies and roofs on posts let the "
             "wind through below them; sunlight_code leaves out facades against another building and blank walls (sunlight.skipped). "
             "Card 51D, op=view: saved, live diagram views (kept in the 3dm; the user's Diagram Views window redraws open ones a second after the model stops changing): "
             "action=create view={name: \"三层平面功能\", kind: plan, level: \"3F\"} (also section with line=, axon with from=, elevation with facing=, steps, analysis, "
             "schedule card, structure card, options comparison; layers=, group= option= draw a design option as if primary; hidden edges none by default, as black "
             "dashes mean the step before), action=create sheet={name, views: [...], title} (a grid under a title band), list, change, delete, draw name= (the picture, "
             "its numbers and checks), export names=[...] folder= suffix=\"_before\" (then change the model and export again with \"_after\": the same set before and after).")},
        {"inputSchema",
         QJsonObject{
             {"type", "object"},
             {"properties",
              QJsonObject{
                  {"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"draw", "roles", "sequence", "step_done", "edit_step", "analysis", "view"}}, {"description", QStringLiteral("draw (default), roles, sequence, step_done, edit_step, analysis or view (card 51D: saved, live diagram views and sheets).")}}},
                  {"action", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"list", "create", "change", "delete", "draw", "export", "show"}},
                                         {"description", QStringLiteral("op=view (card 51D): list (default; Read Only), create, change (name= or the view's own name; only the fields given change), delete (undoable), draw (the picture, Read Only), export (Modeling), show (opens the user's Diagram Views window on it).")}}},
                  {"view", QJsonObject{{"type", "object"},
                                       {"description", QStringLiteral("op=view create/change: {name, kind: plan|section|axon|elevation|steps|analysis|schedule|structure|options, style, title, caption, "
                                                                      "layers: [full layer names], group, option (a design option drawn as if primary), level (plan: \"3F\", a level's name or a number from 1 at the bottom), "
                                                                      "z (plan: a height in model units), cut (plan: metres above the floor, default 1.2), line: [[x,y],[x,y]] (section: looks to the left of the first to the second), "
                                                                      "from: [x,y,z] (axon, steps, options: towards the eye), facing: south|north|east|west|degrees (elevation), hidden: none (default)|light|style, "
                                                                      "look: axon|plan (steps, options, analysis), frames: [storyboard frames from 0] (steps), system (structure), all, zh (cards), columns}.")}}},
                  {"sheet", QJsonObject{{"type", "object"}, {"description", QStringLiteral("op=view create/change: {name, views: [view names in order], title, caption, columns (a row is this many style tiles, default 3)}.")}}},
                  {"name", prop("string", QStringLiteral("op=view: the view or sheet (change, delete, draw, export, show). source=music (draw, sequence): the kept score."))},
                  {"names", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}, {"description", QStringLiteral("op=view export: several views or sheets, each written to folder/<name><suffix>.<format>.")}}},
                  {"path", prop("string", QStringLiteral("op=view export: one view's whole file path (.png, .svg or .pdf)."))},
                  {"folder", prop("string", QStringLiteral("op=view export: the folder (a whole path) for names=."))},
                  {"suffix", prop("string", QStringLiteral("op=view export: added to each file name (\"_before\", \"_after\": the same set before and after a change)."))},
                  {"format", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"png", "svg", "pdf"}}, {"description", QStringLiteral("op=view export with folder=: png (default, 2x), svg or pdf.")}}},
                  {"analyses", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"sun", "hours", "radiation", "wind", "sight", "sunlight_code", "facade_radiation", "annual_wind"}}}},
                                           {"description", QStringLiteral("analysis: which sheets (default the user's last choice, first time sun, hours, wind, sight).")}}},
                  {"context_ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("analysis: the surroundings (default every other mass shown).")}}},
                  {"sunlight_day", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"dahan", "dongzhi", "custom"}}, {"description", QStringLiteral("analysis sunlight_code: dahan 大寒日 (8-16 true solar time, default), dongzhi 冬至日 (9-15), custom (month, day, sunlight_start, sunlight_end).")}}},
                  {"sunlight_hours", prop("number", QStringLiteral("analysis sunlight_code: hours a floor needs (default 2; the code asks 1, 2 or 3 by climate zone and city size)."))},
                  {"sunlight_start", prop("number", QStringLiteral("analysis sunlight_code, custom day: the period's start, true solar hours."))},
                  {"sunlight_end", prop("number", QStringLiteral("analysis sunlight_code, custom day: the period's end."))},
                  {"sill", prop("number", QStringLiteral("analysis sunlight_code: window sill above each floor, m (default 0.9)."))},
                  {"floor_height", prop("number", QStringLiteral("analysis sunlight_code: floor to floor, m (default 3)."))},
                  {"spacing", prop("number", QStringLiteral("analysis sunlight_code: points along a facade every this many m (default 3)."))},
                  {"patch_size", prop("number", QStringLiteral("analysis facade_radiation: patch size, m (0: from quality, 2 m normal)."))},
                  {"wind_directions", prop("integer", QStringLiteral("analysis annual_wind: 8 (default) or 16."))},
                  {"wind_frequencies", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("analysis annual_wind: how often each direction blows, one a direction from north clockwise (any scale); default the EPW file's, else even.")}}},
                  {"wind_seed", prop("integer", QStringLiteral("analysis wind, annual_wind: the gusts' random seed (default 12345): the same seed, the same field."))},
                  {"titles_by_kind", QJsonObject{{"type", "object"}, {"description", QStringLiteral("analysis: a sheet's title by its kind (sun, hours, radiation, wind, sight, sunlight_code, sunlight_plan, facade_radiation, annual_wind).")}}},
                  {"captions_by_kind", QJsonObject{{"type", "object"}, {"description", QStringLiteral("analysis: a sheet's caption by its kind.")}}},
                  {"context_layer", prop("string", QStringLiteral("analysis: the surroundings are the masses on this layer (a name or Parent::Child)."))},
                  {"terrain", QJsonObject{{"description", QStringLiteral("analysis: the ground: \"auto\" (default, the largest terrain or open mesh under the buildings), \"none\" (flat at their foot) or an object id.")}}},
                  {"latitude", prop("number", QStringLiteral("analysis: degrees north (default the document's location, else the last used)."))},
                  {"longitude", prop("number", QStringLiteral("analysis: degrees east."))},
                  {"time_zone", prop("number", QStringLiteral("analysis: hours from UTC."))},
                  {"month", prop("integer", QStringLiteral("analysis: the day of the sun and sun hours (default 3/21)."))},
                  {"day", prop("integer", QStringLiteral("analysis: day of the month."))},
                  {"hour", prop("number", QStringLiteral("analysis: local time of the sun sheet, 0-24 (default 15)."))},
                  {"wind_direction", prop("number", QStringLiteral("analysis: where the wind comes from, degrees clockwise from north (default 225)."))},
                  {"wind_speed", prop("number", QStringLiteral("analysis: m/s at 10 m (default 6)."))},
                  {"quality", prop("integer", QStringLiteral("analysis: 1 fast, 2 normal (default), 3 fine."))},
                  {"eyes", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "array"}}}, {"description", QStringLiteral("analysis: sight viewpoints [[x,y,z]] in model units (default two on the site's south edge).")}}},
                  {"targets", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "array"}}}, {"description", QStringLiteral("analysis: sight targets [[x,y,z]] (default a row along the north edge).")}}},
                  {"epw", prop("string", QStringLiteral("analysis: radiation from this EPW weather file (default a simple clear sky)."))},
                  {"open_nodes", prop("boolean", QStringLiteral("analysis: also put the graph in the node editor (Pick from Model nodes) for the user to tune."))},
                  {"time_limit", prop("number", QStringLiteral("analysis: seconds before it stops (default 180)."))},
                  {"source", QJsonObject{{"type", "string"},
                                         {"enum", QJsonArray{"storyboard", "model", "selection", "groups", "layers", "analysis", "example", "curved_example", "music"}},
                                         {"description", QStringLiteral("draw: what is drawn (default: the storyboard when it has built frames, else the selection, else the model). "
                                                                        "analysis: the node graph's Sun / Field / Wind / Sight Diagram nodes (Environment), a sheet each, "
                                                                        "over the model (view axon or plan; left out: each kind's own). music (card 64D): a score kept in the model (name=, or the only one) "
                                                                        "as four tiles, score -> rhythm -> grid -> mass, in one row (view axon or plan); with op=sequence the same four become the storyboard's frames.")}}},
                  {"heat_map", QJsonObject{{"type", "boolean"}, {"description", QStringLiteral("draw source=analysis, and analysis: the plain heat maps (rainbow cells, black streamlines) instead of the diagram grammar.")}}},
                  {"view", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"axon", "plan", "section", "viewport"}}, {"description", QStringLiteral("draw: the view (default axon).")}}},
                  {"frames", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("draw source=storyboard: only these frames (indices from 0).")}}},
                  {"groups", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}},
                                         {"description", QStringLiteral("draw source=groups: [{ids: [...], title, caption, roles: {\"id\": role}}], one tile each.")}}},
                  {"titles", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}, {"description", QStringLiteral("draw: the tiles' titles (override; empty keeps one).")}}},
                  {"captions", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}, {"description", QStringLiteral("draw: the tiles' captions (override).")}}},
                  {"title", prop("string", QStringLiteral("draw: a single tile's title (\"MASS  体量\")."))},
                  {"caption", prop("string", QStringLiteral("draw: a single tile's caption."))},
                  {"style", prop("string", QStringLiteral("draw: a style's id or name (default lineage); the user's own styles too (files in the settings folder's "
                                                          "diagram_styles, made with the Diagram window's Duplicate style); an unknown name is refused with the list."))},
                  {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"steps", "exploded", "program_stack", "section_perspective"}},
                                       {"description", QStringLiteral("draw (card 42B): steps (default: a tile per step); exploded (an exploded axonometric: the "
                                                                      "building pulled apart up z by explode_by, thin alignment dashes, the parts' names on the left); "
                                                                      "program_stack (the floors a little apart, each block in its programme's colour from its role "
                                                                      "program:* or its layer's name, a table beside it: programme, floor area m2, floors; answers "
                                                                      "program_areas); section_perspective (a perspective line drawing behind a cut: view=section "
                                                                      "uses the model's clipping plane, else through the middle looking north; the cut dark, what is "
                                                                      "further back fades; people and trees in place).")}}},
                  {"explode_by", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"floor", "layer", "part"}}, {"description", QStringLiteral("kind=exploded: floor (default: what starts at one height), layer, or part (each object).")}}},
                  {"detail", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"simple", "full"}}, {"description", QStringLiteral("kind=exploded by floor (card 42D): simple (default: each floor's slab, outer walls and large parts such as a core; mullions, stairs, columns and small pieces left out) or full (every part).")}}},
                  {"gap", prop("number", QStringLiteral("kind=exploded / program_stack: the gap between parts, times a typical part's height (default the style's: 1 and 0.3)."))},
                  {"floor_height", prop("number", QStringLiteral("kind=program_stack: metres a floor (a block several floors tall counts once per floor; default 3.6)."))},
                  {"labels", prop("boolean", QStringLiteral("kind=exploded / program_stack: the parts' names on the left (default true)."))},
                  {"hidden", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"none", "light", "style"}}, {"description", QStringLiteral("draw: the masses' hidden edges: none (default; black dashes are the step before), light (very light grey; the default for storyboard steps) or style (as the style draws them).")}}},
                  {"columns", prop("integer", QStringLiteral("draw: tiles in a row (default the style's, 3)."))},
                  {"export", prop("string", QStringLiteral("draw: write the sheet to this whole path, .svg (editable), .pdf or .png (2x)."))},
                  {"image", prop("boolean", QStringLiteral("draw: answer the picture (default true)."))},
                  {"image_scale", prop("number", QStringLiteral("draw: the picture's scale (default 1 for a sheet 900 wide or more, else up to 2 so a single tile comes back about 900 px wide; at most 3)."))},
                  {"svg", prop("boolean", QStringLiteral("draw: answer the SVG text too."))},
                  {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("roles: the objects. analysis: the buildings. draw: only these objects, one tile (whatever is selected).")}}},
                  {"role", prop("string", QStringLiteral("roles: the role, or none."))},
                  {"roles", QJsonObject{{"type", "object"}, {"description", QStringLiteral("roles (card 46C): several in one call, one undo step: {\"12\": \"context\", \"13\": \"lot\", \"14\": \"person\", \"15\": {\"role\": \"label\", \"text\": \"28 m\"}} (id: role or none, or {role, outline, text}); with frame= too.")}}},
                  {"bands", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}},
                                        {"description", QStringLiteral("roles (card 42D): one mass, several programmes by height: [{to: 4500, role: \"program:com\"}, {role: \"program:res\"}], "
                                                                       "bottom first, to = the band's top z in model units (the last band runs to the top). Each solid in ids "
                                                                       "is cut across at those heights (the model changes, one undo step) and each piece gets its band's role; "
                                                                       "the answer lists the new ids.")}}},
                  {"outline", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"none", "dashed", "solid"}}, {"description", QStringLiteral("roles: a flat tint's outline.")}}},
                  {"text", prop("string", QStringLiteral("roles: a label's text (\"28 m\"), a sun's letter."))},
                  {"steps", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}},
                                        {"description", QStringLiteral("sequence: [{title, caption}] in order.")}}},
                  {"sentence", prop("string", QStringLiteral("sequence: the user's sentence (kept; its parts are the titles when steps= is not given)."))},
                  {"replace", prop("boolean", QStringLiteral("sequence: put the steps in place of the storyboard the model has."))},
                  {"show", prop("boolean", QStringLiteral("sequence: open the storyboard window for the user (default true)."))},
                  {"frame", prop("integer", QStringLiteral("step_done / edit_step: the step's frame index, from 0 (the storyboard window's cards show index + 1). "
                                                           "roles (card 44G): set the roles in that earlier frame in one call (it goes back to the frame, sets them, "
                                                           "keeps it again and plays the later frames again on top)."))},
                  {"force", prop("boolean", QStringLiteral("step_done: keep the model as it is now as an earlier frame although later frames are built (normally refused: use edit_step)."))}}}}},
    };
}

const std::vector<Example>& examples()
{
    static const std::vector<Example> e{
        {"diagram",
         "{\"op\": \"sequence\", \"sentence\": \"六步：场地 / 挤出 / 挖庭院 / 压低南翼 / 切开入口 / 程序上色\", \"steps\": [{\"title\": \"SITE  场地\", "
         "\"caption\": \"周边为既有街区；地块朝南临街\"}, {\"title\": \"EXTRUDE  挤出\", \"caption\": \"按容积率上限挤满地块\"}]}",
         "A storyboard frame per step; build each on the model, diagram op=step_done frame=i after it, then diagram source=storyboard."},
    };
    return e;
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"diagram") return std::nullopt;
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("draw"));
    if (op != u"draw" && op != u"roles" && op != u"sequence" && op != u"step_done" && op != u"edit_step" && op != u"analysis" && op != u"view")
        return textResult(QStringLiteral("diagram: op is draw, roles, sequence, step_done, edit_step, analysis or view."), true);
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("diagram");
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
    if (op == u"view") return viewResult(a, r);  // card 51D
    if (op == u"roles" && r.contains(QStringLiteral("bands"))) {
        // Card 42D: a mass cut into programme bands.
        QStringList t;
        for (const auto& v : r.value(QStringLiteral("bands")).toArray()) {
            const QJsonObject m = v.toObject();
            QStringList ps;
            for (const auto& p : m.value(QStringLiteral("pieces")).toArray()) {
                const QJsonObject o = p.toObject();
                ps << QStringLiteral("%1 %2").arg(qint64(o.value(QStringLiteral("id")).toDouble())).arg(o.value(QStringLiteral("role")).toString().isEmpty() ? QStringLiteral("plain") : o.value(QStringLiteral("role")).toString());
            }
            t << QStringLiteral("object %1 cut into %2 pieces (bottom first): %3.").arg(qint64(m.value(QStringLiteral("from")).toDouble())).arg(ps.size()).arg(ps.join(QStringLiteral(", ")));
        }
        t << QStringLiteral("The model changed (one undo step): the pieces replace the mass; its outline stays, so the step draws only the colours.");
        if (r.contains(QStringLiteral("note"))) t << QStringLiteral("note: ") + r.value(QStringLiteral("note")).toString();
        return textResult(t.join(QLatin1Char('\n')));
    }
    if (op == u"roles") {
        QString t = QStringLiteral("%1 object(s) now %2.").arg(r.value(QStringLiteral("changed")).toInt())
                        .arg(r.value(QStringLiteral("role")).toString().isEmpty() ? QStringLiteral("plain masses") : r.value(QStringLiteral("role")).toString());
        if (r.contains(QStringLiteral("set"))) {  // card 46C: several roles in one call
            QStringList each;
            const QJsonObject set = r.value(QStringLiteral("set")).toObject();
            for (auto it = set.begin(); it != set.end(); ++it) each << it.key() + QLatin1Char(' ') + it.value().toString();
            t = QStringLiteral("%1 object(s) set (one undo step): %2.").arg(r.value(QStringLiteral("changed")).toInt()).arg(each.join(QStringLiteral(", ")));
        }
        if (!r.value(QStringLiteral("missing")).toArray().isEmpty())
            t += QStringLiteral(" No such objects%1: %2.")
                     .arg(r.contains(QStringLiteral("frame")) ? QStringLiteral(" in that frame's model") : QString())
                     .arg(QString::fromUtf8(QJsonDocument(r.value(QStringLiteral("missing")).toArray()).toJson(QJsonDocument::Compact)));
        if (r.contains(QStringLiteral("frame"))) {
            // Card 44G: set on an earlier frame in one call (edit_step, roles, step_done).
            const QJsonObject d = r.value(QStringLiteral("step_done")).toObject();
            t += QStringLiteral(" Set in frame index %1 (the model went back to it and it was kept again); it is drawn as: %2.")
                     .arg(r.value(QStringLiteral("frame")).toInt())
                     .arg(rolesText(d.value(QStringLiteral("roles")).toObject()));
            QStringList played, again;
            for (const auto& v : d.value(QStringLiteral("replayed")).toArray()) played << v.toString();
            for (const auto& v : d.value(QStringLiteral("rebuild")).toArray()) again << v.toString();
            if (!played.isEmpty()) t += QStringLiteral(" Later frames played again on top: %1.").arg(played.join(QStringLiteral(", ")));
            if (!again.isEmpty()) t += QStringLiteral(" To build again by hand: %1.").arg(again.join(QStringLiteral("; ")));
            t += QStringLiteral(" Draw again: diagram source=storyboard.");
        }
        return textResult(t);
    }
    if (op == u"sequence") {
        QStringList titles;
        for (const auto& t : r.value(QStringLiteral("frames")).toArray()) titles << t.toString();
        return textResult(QStringLiteral("%1 steps written to the storyboard (shown to the user): %2.\nnext: for each step in order, change the model for it "
                                         "(one thing a step; set roles with diagram op=roles: context for surrounding blocks, arrow / arrow_red lines, person / "
                                         "tree points, program:* colours, label points; one mass with several programmes: op=roles ids=[id] bands=[{to: z, role}, {role}] cuts it "
                                         "by height and colours each piece), then diagram op=step_done frame=<index> (from 0); its answer says what changed "
                                         "against the step before. To change an earlier step later: op=edit_step frame=<index>, change it, step_done it again "
                                         "(the later steps are played again on top). When all are done: diagram source=storyboard, and fix what the checks list.")
                              .arg(titles.size())
                              .arg(titles.join(QStringLiteral(" / "))));
    }
    if (op == u"step_done") {
        // Card 42D: what changed against the frame before, warnings, and the later frames played again after an edit.
        QStringList t{QStringLiteral("frame index %1 kept (the model as it is now; its shot is in the storyboard).").arg(r.value(QStringLiteral("frame")).toInt())};
        t << QStringLiteral("changed against the frame before: %1.").arg(r.value(QStringLiteral("changed")).toString());
        t << QStringLiteral("drawn as: %1.").arg(rolesText(r.value(QStringLiteral("roles")).toObject()));
        for (const auto& w : r.value(QStringLiteral("warnings")).toArray()) t << QStringLiteral("warning: ") + w.toString();
        QStringList played;
        for (const auto& v : r.value(QStringLiteral("replayed")).toArray()) played << v.toString();
        if (!played.isEmpty()) t << QStringLiteral("later frames played again on top: %1.").arg(played.join(QStringLiteral(", ")));
        QStringList again;
        for (const auto& v : r.value(QStringLiteral("rebuild")).toArray()) again << v.toString();
        if (!again.isEmpty())
            t << QStringLiteral("to build again by hand (the model is now as after the last frame above; each then step_done): %1.").arg(again.join(QStringLiteral("; ")));
        return textResult(t.join(QLatin1Char('\n')));
    }
    if (op == u"edit_step") {
        QStringList later;
        for (const auto& v : r.value(QStringLiteral("later")).toArray()) later << QString::number(v.toInt());
        QString t = QStringLiteral("the model is back to frame index %1 as it was built (%2 objects taken out or put back). Change it, then diagram op=step_done frame=%1.")
                        .arg(r.value(QStringLiteral("frame")).toInt())
                        .arg(r.value(QStringLiteral("objects_changed")).toInt());
        if (!later.isEmpty())
            t += QStringLiteral(" Frames index %1 were built on it and are marked to build again: step_done plays each again on top (what it added, "
                                "changed, removed) when your change left what it touches as it was, and says which to build again by hand.")
                     .arg(later.join(QStringLiteral(", ")));
        return textResult(t);
    }
    // draw
    QStringList out;
    const QJsonArray tiles = r.value(QStringLiteral("tiles")).toArray();
    if (r.contains(QStringLiteral("kind")) && r.value(QStringLiteral("kind")).toString() != u"steps")
        out << QStringLiteral("kind %1").arg(r.value(QStringLiteral("kind")).toString());
    if (r.contains(QStringLiteral("parts"))) {
        QStringList parts;
        for (const auto& p : r.value(QStringLiteral("parts")).toArray()) parts << p.toString();
        out << QStringLiteral("parts (bottom first): %1").arg(parts.join(QStringLiteral(", ")));
    }
    if (r.contains(QStringLiteral("program_areas"))) {
        QStringList rows;
        for (const auto& v : r.value(QStringLiteral("program_areas")).toArray()) {
            const QJsonObject a = v.toObject();
            rows << QStringLiteral("%1 %2 m2 on %3 floor(s)").arg(a.value(QStringLiteral("label")).toString()).arg(a.value(QStringLiteral("area_m2")).toDouble(), 0, 'f', 0).arg(a.value(QStringLiteral("floors")).toInt());
        }
        out << QStringLiteral("programme areas: %1").arg(rows.join(QStringLiteral("; ")));
    }
    out << QStringLiteral("%1 tile(s), %2 x %3, style %4%5")
               .arg(tiles.size())
               .arg(r.value(QStringLiteral("width")).toDouble())
               .arg(r.value(QStringLiteral("height")).toDouble())
               .arg(r.value(QStringLiteral("style")).toString(),
                    r.contains(QStringLiteral("exported")) ? QStringLiteral(", written to ") + r.value(QStringLiteral("exported")).toString() : QString());
    for (const auto& tv : tiles) {
        const QJsonObject t = tv.toObject();
        QString line = QStringLiteral("%1 %2 — %3 [%4]").arg(t.value(QStringLiteral("number")).toString(), t.value(QStringLiteral("title")).toString(),
                                                            t.value(QStringLiteral("caption")).toString(), rolesText(t.value(QStringLiteral("roles")).toObject()));
        out << line;
    }
    if (op == u"analysis") {
        out << QStringLiteral("computed in %1 s").arg(r.value(QStringLiteral("seconds")).toDouble(), 0, 'f', 1);
        const QJsonObject c = r.value(QStringLiteral("checks")).toObject();
        if (c.value(QStringLiteral("skipped")).toBool()) out << QStringLiteral("checks: not run (heat maps are not drawn in the diagram grammar).");  // card 42D
        else if (c.value(QStringLiteral("ok")).toBool()) out << QStringLiteral("checks: all good (the text band clear; red only on windy arrows, blocked sight and floors short of sun).");
        else
            for (const auto& p : c.value(QStringLiteral("problems")).toArray()) out << QStringLiteral("  - ") + p.toString();
        // Card 42A: the sunlight table, a line a floor (building, floor, the worst point's hours, points short, pass).
        if (r.contains(QStringLiteral("sunlight"))) {
            const QJsonObject sl = r.value(QStringLiteral("sunlight")).toObject();
            out << QStringLiteral("sunlight to the code (%1): %2 floors fail; building floor min_hours short/points pass")
                       .arg(sl.value(QStringLiteral("standard")).toString())
                       .arg(sl.value(QStringLiteral("floors_failing")).toInt());
            for (const auto& rv : sl.value(QStringLiteral("rows")).toArray()) {
                const QJsonObject row = rv.toObject();
                out << QStringLiteral("  %1 %2F %3 h %4/%5 %6")
                           .arg(row.value(QStringLiteral("building")).toString())
                           .arg(row.value(QStringLiteral("floor")).toInt())
                           .arg(row.value(QStringLiteral("min_hours")).toDouble(), 0, 'f', 2)
                           .arg(row.value(QStringLiteral("failing_points")).toInt())
                           .arg(row.value(QStringLiteral("points")).toInt())
                           .arg(row.value(QStringLiteral("pass")).toBool() ? QStringLiteral("pass") : QStringLiteral("FAIL"));
            }
            // Card 46B: the facades left without window points.
            const QJsonObject sk = sl.value(QStringLiteral("skipped")).toObject();
            if (sk.value(QStringLiteral("party_walls")).toInt() || sk.value(QStringLiteral("blank_walls")).toInt() || sk.value(QStringLiteral("points_touching")).toInt())
                out << QStringLiteral("skipped (no window points): %1 facades against another building (party walls), %2 blank walls, %3 more points touching a neighbour")
                           .arg(sk.value(QStringLiteral("party_walls")).toInt())
                           .arg(sk.value(QStringLiteral("blank_walls")).toInt())
                           .arg(sk.value(QStringLiteral("points_touching")).toInt());
        }
        if (r.contains(QStringLiteral("wind_climate"))) out << QStringLiteral("year's wind: direction frequencies from %1").arg(r.value(QStringLiteral("wind_climate")).toString());
    } else {
        out << checksText(r.value(QStringLiteral("checks")).toObject());
    }
    for (const auto& n : r.value(QStringLiteral("notes")).toArray()) out << QStringLiteral("note: ") + n.toString();
    QJsonArray content{QJsonObject{{"type", "text"}, {"text", out.join(QLatin1Char('\n'))}}};
    if (r.contains(QStringLiteral("svg"))) content.append(QJsonObject{{"type", "text"}, {"text", r.value(QStringLiteral("svg")).toString()}});
    if (r.contains(QStringLiteral("png"))) content.append(QJsonObject{{"type", "image"}, {"data", r.value(QStringLiteral("png")).toString()}, {"mimeType", "image/png"}});
    return QJsonObject{{"content", content}};
}

}  // namespace dnmcp::diagram
