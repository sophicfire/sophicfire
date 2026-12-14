// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63A: MCP's cloth (McpCloth.h); card 63B: op=sim and op=status; card 63C: op=bake, stretch, patterns_out.
#include "McpCloth.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

namespace dnmcp::cloth {

const char* const kInstructions =
    "\n\nCloth patterns (card 63A): a pattern piece is a closed planar curve on the 版片 layer, named (前片, 顶环); its edge "
    "splits into segments at its corners, addressed by name: \"前片.seg1\" or a name of their own (\"前片.领口\"). Each piece "
    "is also placed in 3D (a copy on 版片摆放, moved with the gumball or cloth op=arrange). cloth op=add_panel rect=[w,h] "
    "name=前片 (or id= an existing curve) makes one; op=seam a=\"前片.seg2\" b=\"后片.seg4\" sews two segments, aligned by arc "
    "length (b=[...] sews one to several; reversed=true flips it); a seam whose lengths differ more than 5% is said and shown "
    "yellow. op=set piece= kind=cloth|rigid shrink=0.6..1.4 force= color= thickness= grain=; op=arrange around=<object id> "
    "places pieces front, back, left and right of it. op=list reads everything. PatternView shows the pattern beside the 3D "
    "view; screenshot to look. Card 63B: op=sim drapes the cloth (the pieces sewn, their forces, pins, the floor and the "
    "model's solids) to rest, or steps=N, and keeps the meshes on the 布料 layer (one undo step); the answer gives energy, max "
    "stretch and the seams still open (where). op=status says what a running ClothSim shows and each piece's result. "
    "Card 63C: op=bake sets the shape as one SubD with the seams creased (output=nurbs, thickness=true), linked to its pieces "
    "(bake again after changing a piece: it drapes again from the last cloth); op=stretch on=true colours the cloth by stretch; "
    "op=patterns_out flattens each piece with seam allowance, notches, names and seam numbers (from=[surface ids] cuts a "
    "polysurface along its edges; path=<file.dxf> writes DXF). Card 63D: op=place piece= at=[x,y,z] normal= up= puts a "
    "piece where the cloth starts; get_guide topic=cloth gives the method (pieces, seams and parameters by name; sim, then "
    "screenshot; never edit the cloth mesh).";

const char* const kExampleArguments = "{\"op\": \"seam\", \"a\": \"前片.seg2\", \"b\": \"后片.seg4\"}";
const char* const kExampleNote =
    "Sews segment seg2 of piece 前片 to seg4 of 后片, aligned by arc length; the answer gives both lengths and says when they "
    "differ more than 5%. op=list names every piece, segment and seam.";

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString n6(double v) { return QString::number(v, 'g', 6); }

QString pieceText(const QJsonObject& p)
{
    QStringList segs;
    for (const auto& sv : p.value(QStringLiteral("segments")).toArray()) {
        const QJsonObject s = sv.toObject();
        segs << QStringLiteral("%1 (%2)").arg(s.value(QStringLiteral("name")).toString(), n6(s.value(QStringLiteral("length")).toDouble()));
    }
    QString line = QStringLiteral("piece %1 (object %2%3): %4, shrink %5, force %6, color %7, thickness %8, grain %9°%10")
                       .arg(p.value(QStringLiteral("name")).toString())
                       .arg(qint64(p.value(QStringLiteral("id")).toDouble()))
                       .arg(p.contains(QStringLiteral("placement_id")) ? QStringLiteral(", 3D placement object %1").arg(qint64(p.value(QStringLiteral("placement_id")).toDouble())) : QString())
                       .arg(p.value(QStringLiteral("kind")).toString(), n6(p.value(QStringLiteral("shrink")).toDouble()), n6(p.value(QStringLiteral("force")).toDouble()),
                            p.value(QStringLiteral("color")).toString(), n6(p.value(QStringLiteral("thickness")).toDouble()), n6(p.value(QStringLiteral("grain")).toDouble()))
                       .arg(p.value(QStringLiteral("grain_auto")).toBool() ? QStringLiteral(" (long side)") : QString());
    if (p.contains(QStringLiteral("fabric"))) line += QStringLiteral(", fabric ") + p.value(QStringLiteral("fabric")).toString();  // card 68A
    line += QStringLiteral("\n    segments: ") + segs.join(QStringLiteral(", "));
    const QJsonObject pl = p.value(QStringLiteral("placement")).toObject();
    if (!pl.isEmpty()) {
        const QJsonArray c = pl.value(QStringLiteral("center")).toArray(), n = pl.value(QStringLiteral("normal")).toArray();
        line += QStringLiteral("\n    placed in 3D at [%1, %2, %3], facing [%4, %5, %6]")
                    .arg(n6(c.at(0).toDouble()), n6(c.at(1).toDouble()), n6(c.at(2).toDouble()), n6(n.at(0).toDouble()), n6(n.at(1).toDouble()), n6(n.at(2).toDouble()));
    }
    const QJsonArray pins = p.value(QStringLiteral("pins")).toArray();
    if (!pins.isEmpty()) {
        QStringList pl;  // card 63D: each pin by name and where it holds
        for (const auto& v : pins) {
            const QJsonObject x = v.toObject();
            const QJsonArray t = x.value(QStringLiteral("target")).toArray();
            pl << QStringLiteral("%1 [%2, %3, %4]").arg(x.value(QStringLiteral("name")).toString(), n6(t.at(0).toDouble()), n6(t.at(1).toDouble()), n6(t.at(2).toDouble()));
        }
        line += QStringLiteral("\n    pins: %1 (%2)").arg(pins.size()).arg(pl.join(QStringLiteral(", ")));
    }
    if (p.contains(QStringLiteral("problem"))) line += QStringLiteral("\n    problem: ") + p.value(QStringLiteral("problem")).toString();
    if (p.contains(QStringLiteral("lost_segments"))) {
        QStringList l;
        for (const auto& v : p.value(QStringLiteral("lost_segments")).toArray()) l << v.toString();
        line += QStringLiteral("\n    lost to edits: ") + l.join(QStringLiteral(", "));
    }
    return line;
}

QString seamText(const QJsonObject& s)
{
    QStringList b;
    for (const auto& v : s.value(QStringLiteral("b")).toArray()) b << v.toString();
    QString line = QStringLiteral("seam %1: %2 to %3%4, strength %5, kind %6; %7")
                       .arg(s.value(QStringLiteral("name")).toString(), s.value(QStringLiteral("a")).toString(), b.join(QStringLiteral(" + ")),
                            s.value(QStringLiteral("reversed")).toBool() ? QStringLiteral(" (reversed)") : QString(), n6(s.value(QStringLiteral("strength")).toDouble()),
                            s.value(QStringLiteral("kind")).toString(), s.value(QStringLiteral("words")).toString());
    if (s.value(QStringLiteral("mismatch")).toBool()) line += QStringLiteral(" [MISMATCH: shown yellow]");
    if (s.value(QStringLiteral("broken")).toBool()) line += QStringLiteral(" [BROKEN]");
    // Card 63D: the ends as the pieces are placed.
    if (s.value(QStringLiteral("placed_ends")).toString() == u"cross")
        line += QStringLiteral(" [ENDS CROSS where the pieces are placed: it will twist; reversed=%1 likely fits]")
                    .arg(s.value(QStringLiteral("reversed")).toBool() ? QStringLiteral("false") : QStringLiteral("true"));
    return line;
}

QString stateText(const QJsonObject& st)
{
    QStringList out;
    const QJsonArray pieces = st.value(QStringLiteral("pieces")).toArray();
    const QJsonArray seams = st.value(QStringLiteral("seams")).toArray();
    out << QStringLiteral("%1 pattern pieces, %2 seams").arg(pieces.size()).arg(seams.size());
    for (const auto& p : pieces) out << pieceText(p.toObject());
    for (const auto& s : seams) out << seamText(s.toObject());
    const QJsonObject params = st.value(QStringLiteral("params")).toObject();
    out << QStringLiteral("parameters: meshDensity %1, seamStrength %2, stiffness %3, damping %4")
               .arg(n6(params.value(QStringLiteral("meshDensity")).toDouble()), n6(params.value(QStringLiteral("seamStrength")).toDouble()),
                    n6(params.value(QStringLiteral("stiffness")).toDouble()), n6(params.value(QStringLiteral("damping")).toDouble()));
    const QJsonArray sup = st.value(QStringLiteral("supports")).toArray();
    if (!sup.isEmpty()) out << QStringLiteral("supports: %1 (kept for ClothSim, card 63B)").arg(sup.size());
    return out.join(QLatin1Char('\n'));
}

QString simText(const QJsonObject& r)
{
    QStringList out;
    out << QStringLiteral("cloth sim: stopped by %1 after %2 iterations (%3 s)")
               .arg(r.value(QStringLiteral("stopped_by")).toString())
               .arg(qint64(r.value(QStringLiteral("iterations")).toDouble()))
               .arg(n6(r.value(QStringLiteral("seconds")).toDouble()));
    const QString state = r.value(QStringLiteral("diverged")).toBool() ? QStringLiteral("FLOWN APART (lower a force or the pressure)")
                          : r.value(QStringLiteral("at_rest")).toBool() ? QStringLiteral("at rest")
                                                                        : QStringLiteral("still moving (sim again with from_last=true to go on from where it is)");
    out << QStringLiteral("%1 particles, %2 triangles in %3 pieces; energy %4; max stretch %5%, mean %6% over the edges (op=stretch averages each "
                          "triangle's most stretched edge: a higher number); %7")
               .arg(qint64(r.value(QStringLiteral("particles")).toDouble()))
               .arg(qint64(r.value(QStringLiteral("triangles")).toDouble()))
               .arg(qint64(r.value(QStringLiteral("pieces")).toDouble()))
               .arg(n6(r.value(QStringLiteral("energy")).toDouble()), n6(100 * r.value(QStringLiteral("max_stretch")).toDouble()),
                    n6(100 * r.value(QStringLiteral("mean_stretch")).toDouble()), state);
    QStringList open;
    for (const auto& v : r.value(QStringLiteral("seams")).toArray()) {
        const QJsonObject sm = v.toObject();
        if (!sm.value(QStringLiteral("open")).toBool()) continue;
        const QJsonArray w = sm.value(QStringLiteral("where")).toArray();
        open << QStringLiteral("%1 (gap %2 at [%3, %4, %5])")
                    .arg(sm.value(QStringLiteral("name")).toString(), n6(sm.value(QStringLiteral("gap")).toDouble()), n6(w.at(0).toDouble()),
                         n6(w.at(1).toDouble()), n6(w.at(2).toDouble()));
    }
    const int seams = int(r.value(QStringLiteral("seams")).toArray().size());
    out << (seams == 0           ? QStringLiteral("seams: none")
            : open.isEmpty() ? QStringLiteral("seams: all %1 closed").arg(seams)
                             : QStringLiteral("seams not closed: ") + open.join(QStringLiteral(", ")));
    // Card 63D: several pieces and no seam is nearly always a forgotten (or failed) op=seam.
    if (seams == 0 && r.value(QStringLiteral("pieces")).toDouble() > 1)
        out << QStringLiteral("NO SEAMS: the %1 pieces were draped as separate sheets (op=seam sews them; op=list shows the seams)")
                   .arg(qint64(r.value(QStringLiteral("pieces")).toDouble()));
    out << (r.value(QStringLiteral("from_last")).toBool() ? QStringLiteral("went on from the kept cloth (from_last)") : QStringLiteral("started from the placements"));
    QStringList bodies;
    for (const auto& v : r.value(QStringLiteral("bodies")).toArray()) bodies << v.toString();
    if (!bodies.isEmpty()) out << QStringLiteral("collided with: ") + bodies.join(QStringLiteral(", "));
    QStringList made;
    for (const auto& v : r.value(QStringLiteral("result_objects")).toArray()) made << QString::number(qint64(v.toDouble()));
    out << (made.isEmpty() ? QStringLiteral("not kept (keep=false)")
                           : QStringLiteral("kept as meshes on the 布料 layer: objects %1 (a piece's earlier result is made again in place; one undo step; screenshot to look)").arg(made.join(QStringLiteral(", "))));
    QStringList res;
    for (const auto& v : r.value(QStringLiteral("residuals")).toArray()) {
        const QJsonObject x = v.toObject();
        res << QStringLiteral("%1 %2 (max %3)")
                   .arg(x.value(QStringLiteral("kind")).toString())
                   .arg(qint64(x.value(QStringLiteral("goals")).toDouble()))
                   .arg(n6(x.value(QStringLiteral("max")).toDouble()));
    }
    if (!res.isEmpty()) out << QStringLiteral("residuals: ") + res.join(QStringLiteral("; "));
    if (r.contains(QStringLiteral("problems"))) out << QStringLiteral("problems: ") + r.value(QStringLiteral("problems")).toString();
    return out.join(QLatin1Char('\n'));
}

QString statusText(const QJsonObject& s)
{
    QStringList out;
    out << (s.value(QStringLiteral("running")).toBool()
                ? QStringLiteral("ClothSim is running: ") + s.value(QStringLiteral("readout")).toString()
                : QStringLiteral("ClothSim is not running (op=sim solves headless; run_command ClothSim plays it in the viewport)."));
    for (const auto& v : s.value(QStringLiteral("pieces")).toArray()) {
        const QJsonObject p = v.toObject();
        if (p.contains(QStringLiteral("result_object")))
            out << QStringLiteral("piece %1: cloth result object %2 (%3 vertices)")
                       .arg(p.value(QStringLiteral("piece")).toString())
                       .arg(qint64(p.value(QStringLiteral("result_object")).toDouble()))
                       .arg(p.value(QStringLiteral("vertices")).toInt());
        else
            out << QStringLiteral("piece %1: no cloth result yet").arg(p.value(QStringLiteral("piece")).toString());
    }
    const QJsonObject params = s.value(QStringLiteral("params")).toObject();
    out << QStringLiteral("parameters: meshDensity %1, seamStrength %2, stiffness %3, damping %4")
               .arg(n6(params.value(QStringLiteral("meshDensity")).toDouble()), n6(params.value(QStringLiteral("seamStrength")).toDouble()),
                    n6(params.value(QStringLiteral("stiffness")).toDouble()), n6(params.value(QStringLiteral("damping")).toDouble()));
    return out.join(QLatin1Char('\n'));
}

// Card 63C.
QString bakeText(const QJsonObject& b)
{
    QStringList out;
    out << b.value(QStringLiteral("words")).toString();
    out << QStringLiteral("object %1 (%2 control points, %3 faces: %4 four-sided, %5 three-sided; %6 creases, %7 of %8 seam edges creased)")
               .arg(qint64(b.value(QStringLiteral("object")).toDouble()))
               .arg(b.value(QStringLiteral("control_points")).toInt())
               .arg(b.value(QStringLiteral("faces")).toInt())
               .arg(b.value(QStringLiteral("quads")).toInt())
               .arg(b.value(QStringLiteral("triangles")).toInt())
               .arg(b.value(QStringLiteral("creases")).toInt())
               .arg(b.value(QStringLiteral("seam_edges_creased")).toInt())
               .arg(b.value(QStringLiteral("seam_edges")).toInt());
    QStringList pieces, seams;
    for (const auto& v : b.value(QStringLiteral("pieces")).toArray()) pieces << v.toString();
    for (const auto& v : b.value(QStringLiteral("seams")).toArray()) seams << v.toString();
    out << QStringLiteral("linked to pieces %1 and seams %2: change a piece and bake again (it drapes again from the last cloth and is made again in place)")
               .arg(pieces.join(QStringLiteral(", ")), seams.isEmpty() ? QStringLiteral("(none)") : seams.join(QStringLiteral(", ")));
    if (b.value(QStringLiteral("draped")).toBool())
        out << QStringLiteral("draped first: max stretch %1%, mean %2%")
                   .arg(n6(100 * b.value(QStringLiteral("max_stretch")).toDouble()), n6(100 * b.value(QStringLiteral("mean_stretch")).toDouble()));
    out << QStringLiteral("(one undo step; screenshot to look; op=stretch colours the cloth by stretch; op=patterns_out cuts the patterns)");
    return out.join(QLatin1Char('\n'));
}

QString patternsText(const QJsonObject& r)
{
    const QJsonObject p = r.value(QStringLiteral("patterns")).toObject();
    QStringList out;
    out << p.value(QStringLiteral("words")).toString();
    for (const auto& v : p.value(QStringLiteral("pieces")).toArray()) {
        const QJsonObject x = v.toObject();
        QStringList seams;
        for (const auto& sv : x.value(QStringLiteral("seams")).toArray()) seams << QString::number(sv.toInt());
        out << QStringLiteral("piece %1: flat area %2 (on the surface %3), seams %4, %5 notches; Squish longer %6%, shorter %7%")
                   .arg(x.value(QStringLiteral("name")).toString(), n6(x.value(QStringLiteral("area_flat")).toDouble()),
                        n6(x.value(QStringLiteral("area_surface")).toDouble()), seams.isEmpty() ? QStringLiteral("none") : seams.join(QStringLiteral(", ")))
                   .arg(x.value(QStringLiteral("notches")).toInt())
                   .arg(n6(100 * x.value(QStringLiteral("squish_longer")).toDouble()), n6(100 * x.value(QStringLiteral("squish_shorter")).toDouble()));
    }
    const QJsonArray objs = p.value(QStringLiteral("objects")).toArray();
    out << (objs.isEmpty() ? QStringLiteral("not kept (keep=false)")
                           : QStringLiteral("laid out on the 裁片 layer: %1 objects, one group a piece (one undo step)").arg(objs.size()));
    if (r.contains(QStringLiteral("dxf"))) {
        const QJsonObject d = r.value(QStringLiteral("dxf")).toObject();
        out << QStringLiteral("DXF written to %1 and read back: %2 polylines (cut and stitch lines), %3 lines (notches), %4 texts%5")
                   .arg(d.value(QStringLiteral("path")).toString())
                   .arg(d.value(QStringLiteral("polylines")).toInt())
                   .arg(d.value(QStringLiteral("lines")).toInt())
                   .arg(d.value(QStringLiteral("texts")).toInt())
                   .arg(d.value(QStringLiteral("complete")).toBool() ? QString() : QStringLiteral(" (INCOMPLETE)"));
    }
    return out.join(QLatin1Char('\n'));
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "cloth"},
            {"description",
             QStringLiteral("Cloth patterns (card 63A): pattern pieces (closed planar curves on the 版片 layer), their segments and the seams "
                            "between them, all by name. op=list (default) everything: pieces with their segments and lengths, seams with both "
                            "lengths, parameters. op=add_panel name= and one of: id= (an existing closed planar curve), rect=[w,h], "
                            "ellipse=[rx,ry], points=[[x,y],...]; at=[x,y] its middle on the 版片 layer (default: right of the others). "
                            "op=segment piece= split=[x,y,z] (a split point where the curve passes nearest) or segment=\"seg2\" name=\"领口\" "
                            "(renamed). op=seam a=\"前片.seg1\" b=\"后片.seg3\" (or b=[\"后片.seg3\",\"侧片.seg1\"]: one-to-many) reversed= strength= "
                            "kind= (plain, overlock, french ...: only recorded); or seam=\"seam2\" with reversed= / strength= / kind= / "
                            "remove=true. op=pin piece= at=[x,y,z] holds the piece there (remove=\"pin1\" takes one off). op=arrange around=<object "
                            "id> pieces=[names] (default all) gap= places them front, back, left and right of its box, standing, facing out. "
                            "op=place piece= at=[x,y,z] normal=[x,y,z] up=[x,y,z] puts one piece's middle at a point in 3D, its front "
                            "facing normal (default [0,0,1]: lying flat) and its 2D +y along up (default [0,1,0]; [0,0,1] when it stands): "
                            "where the cloth starts from. "
                            "op=set piece= kind=cloth|rigid shrink=0.6..1.4 force=-800..800 (up +) color=\"#rrggbb\" thickness= grain=degrees|\"auto\" "
                            "name= (new name) corners=degrees fabric= (card 68A: a preset, cotton_poplin, denim, knit, silk, chiffon, wool_coating, "
                            "leather, canvas, tulle, or none: warp/weft/bias stretch along the grain line, bending, weight, thickness, friction; "
                            "Fabric List says them); or params={meshDensity 10-42, seamStrength 0.2-1, stiffness 0.2-1, damping 0.9-0.999}. "
                            "A body to drape on: run_command Mannequin (Body=Woman|Man|Child System=GB|EU|US Size= Pose=Stand|Walk|Sit|ArmsUp, "
                            "or the measures in cm), its measuring lines named mannequin.bust, .waist, .hip, .shoulder_left ... "
                            "op=sim (card 63B) drapes the cloth: the pieces sewn, each piece's force and pins, the floor (floor=false, "
                            "floor_height=), the model's solids (or obstacles=[ids]), pressure=0..10 (inflation); to rest, or steps=N, within "
                            "seconds= (default 60); cloth keeps off itself and other cloth (self_collide=false turns it off); keep=false only reports; from_last=true goes on from the kept cloth (after \"still moving\"). The answer: how it stopped, particles, energy, max stretch, the "
                            "seams not closed and where, the result meshes (布料 layer). op=status: a running ClothSim's line and each piece's "
                            "result. op=bake (card 63C) sets the shape: the pieces welded at their seams into one SubD, seams creased "
                            "(output=nurbs: a polysurface; thickness=true: thickened by each piece's thickness), linked to its pieces and made "
                            "again in place by the next bake; pieces changed since their cloth was kept are draped again first, from the last "
                            "cloth (redrape=true always). op=stretch on=true|false colours the cloth results by stretch (white about right, red "
                            "stretched). op=patterns_out [from=[ids]: a surface or polysurface cut along its edges between faces; default the "
                            "cloth] allowance= (seam allowance, default 10) notches= path=<file.dxf>: each piece flattened (Squish), cut line, "
                            "stitch line, notches, names and seam numbers, laid out on the 裁片 layer; with path the DXF is written and read "
                            "back. list and status are Read Only; the others need Modeling, each one undo step.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"},
                                                         {"enum", QJsonArray{"list", "add_panel", "segment", "seam", "pin", "arrange", "place", "set", "sim", "status", "bake", "stretch", "patterns_out"}},
                                                         {"description", "What to do (default list)."}}},
                                      {"name", prop("string", QStringLiteral("add_panel: the piece's name; segment: the segment's new name; set: the piece's new name."))},
                                      {"id", prop("integer", QStringLiteral("add_panel: an existing closed planar curve to mark as a piece."))},
                                      {"rect", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", "add_panel: a rectangle [width, height]."}}},
                                      {"ellipse", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", "add_panel: an ellipse [rx, ry]."}}},
                                      {"points", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "array"}}}, {"description", "add_panel: a polygon's corners [[x,y], ...] around its middle."}}},
                                      {"at", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", "add_panel: its middle [x,y]; pin: where it holds [x,y,z]; place: the piece's middle in 3D [x,y,z]."}}},
                                      {"normal", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", "place: the way the piece's front faces (default [0,0,1])."}}},
                                      {"up", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", "place: where the piece's 2D +y goes (default [0,1,0]; [0,0,1] when standing)."}}},
                                      {"piece", prop("string", QStringLiteral("segment, pin, place, set: the piece's name."))},
                                      {"pieces", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}, {"description", "arrange: the pieces (default all)."}}},
                                      {"split", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", "segment: a point [x,y,z] on the piece (2D or its 3D placement) to split at."}}},
                                      {"segment", prop("string", QStringLiteral("segment: the segment to rename (\"seg2\" or \"前片.seg2\")."))},
                                      {"a", prop("string", QStringLiteral("seam: the first segment, \"piece.segment\"."))},
                                      {"b", QJsonObject{{"anyOf", QJsonArray{QJsonObject{{"type", "string"}}, QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}}}},
                                             {"description", "seam: the segment it is sewn to, or a list of them (one-to-many, chained in order)."}}},
                                      {"seam", prop("string", QStringLiteral("seam: an existing seam's name, to change or remove it."))},
                                      {"reversed", prop("boolean", QStringLiteral("seam: A's start meets B's end."))},
                                      {"strength", prop("number", QStringLiteral("seam: 0..1 (default 1)."))},
                                      {"kind", prop("string", QStringLiteral("seam: plain, overlock, french, flat_felled, topstitch ... (only recorded); set: cloth or rigid."))},
                                      {"remove", QJsonObject{{"anyOf", QJsonArray{QJsonObject{{"type", "boolean"}}, QJsonObject{{"type", "string"}}}},
                                                  {"description", "seam: true to remove the seam; pin: the pin's name to remove."}}},
                                      {"around", prop("integer", QStringLiteral("arrange: the object to arrange round (default: the origin)."))},
                                      {"gap", prop("number", QStringLiteral("arrange: the distance from its box (default 50)."))},
                                      {"shrink", prop("number", QStringLiteral("set: 0.6 (shrinks) .. 1.4 (grows)."))},
                                      {"force", prop("number", QStringLiteral("set: up (+) or down (-), -800..800."))},
                                      {"color", prop("string", QStringLiteral("set: \"#rrggbb\"."))},
                                      {"thickness", QJsonObject{{"anyOf", QJsonArray{QJsonObject{{"type", "number"}}, QJsonObject{{"type", "boolean"}}}},
                                                     {"description", "set: the piece's thickness (model units); bake: true thickens the shape by each piece's."}}},
                                      {"grain", QJsonObject{{"anyOf", QJsonArray{QJsonObject{{"type", "number"}}, QJsonObject{{"type", "string"}}}},
                                                 {"description", "set: the grain line's angle in degrees, or \"auto\" (the long side)."}}},
                                      {"corners", prop("number", QStringLiteral("set: a turn sharper than this many degrees splits the segments."))},
                                      {"fabric", prop("string", QStringLiteral("set: a fabric preset (denim, silk, knit ...; none clears it)."))},
                                      {"self_collide", prop("boolean", QStringLiteral("sim: cloth keeps off itself and other cloth (default true)."))},
                                      {"params", prop("object", QStringLiteral("set: the solver's parameters {meshDensity, seamStrength, stiffness, damping}."))},
                                      {"steps", prop("integer", QStringLiteral("sim: iterations to run (default: until at rest, at most 200000)."))},
                                      {"seconds", prop("number", QStringLiteral("sim: the most time to take (default 60, at most 120)."))},
                                      {"keep", prop("boolean", QStringLiteral("sim: keep the draped meshes in the model; patterns_out: lay the patterns out in the model (default true)."))},
                                      {"floor", prop("boolean", QStringLiteral("sim: a floor the cloth lies on (default true)."))},
                                      {"floor_height", prop("number", QStringLiteral("sim: the floor's height (default 0)."))},
                                      {"pressure", prop("number", QStringLiteral("sim: inflation 0..10 (two pieces sewn round become a cushion)."))},
                                      {"from_last", prop("boolean", QStringLiteral("sim: start from the kept cloth results instead of the placements (go on after \"still moving\")."))},
                                      {"obstacles", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}},
                                                                {"description", "sim: the objects to collide with (default: every shown solid)."}}},
                                      {"output", prop("string", QStringLiteral("bake: subd (default) or nurbs."))},
                                      {"redrape", prop("boolean", QStringLiteral("bake: drape again from the last cloth first (it does when a piece changed)."))},
                                      {"on", prop("boolean", QStringLiteral("stretch: true shows the stretch map, false takes it off (default: switches)."))},
                                      {"objects", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", "stretch: the cloth results (default all)."}}},
                                      {"from", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}},
                                                           {"description", "patterns_out: surfaces, polysurfaces or meshes to cut (default: the cloth's results)."}}},
                                      {"allowance", prop("number", QStringLiteral("patterns_out: the seam allowance (default 10)."))},
                                      {"notches", prop("boolean", QStringLiteral("patterns_out: notches at the seams' middles (default true)."))},
                                      {"path", prop("string", QStringLiteral("patterns_out: a .dxf file to write the patterns to."))}}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"cloth") return std::nullopt;
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("cloth");
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("cloth: ") + r.value(QStringLiteral("error")).toString(), true);
    QStringList out;
    if (op == u"sim") return textResult(simText(r.value(QStringLiteral("sim")).toObject()));
    if (op == u"status") return textResult(statusText(r.value(QStringLiteral("status")).toObject()));
    if (op == u"bake") return textResult(bakeText(r.value(QStringLiteral("bake")).toObject()));
    if (op == u"patterns_out") return textResult(patternsText(r));
    if (op == u"stretch") return textResult(r.value(QStringLiteral("said")).toString() + QStringLiteral(" (one undo step; screenshot to look)"));
    if (r.contains(QStringLiteral("said"))) out << r.value(QStringLiteral("said")).toString();
    out << stateText(r.value(QStringLiteral("state")).toObject());
    if (op != u"list") out << QStringLiteral("(one undo step; screenshot to look, PatternView for the pattern beside the 3D view)");
    return textResult(out.join(QLatin1Char('\n')));
}

}  // namespace dnmcp::cloth
