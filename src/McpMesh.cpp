// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39N: the MCP tool reference_mesh (see McpMesh.h).
#include "McpMesh.h"

#include <QStringList>

namespace dnmcp::mesh {

namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}

QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

QJsonObject numbers(const QString& description, int n = 3)
{
    return {{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", n}, {"maxItems", n}, {"description", description}};
}

QString g(double v) { return QString::number(v, 'g', 10); }

// [x, y, z] -> "x,y,z"; empty when not a list of `n` numbers.
QString pointText(const QJsonValue& v, int n = 3)
{
    const QJsonArray a = v.toArray();
    if (a.size() != n) return {};
    QStringList parts;
    for (const auto& x : a) {
        if (!x.isDouble()) return {};
        parts << g(x.toDouble());
    }
    return parts.join(QLatin1Char(','));
}

QString idsText(const QJsonObject& a)
{
    QStringList ids;
    if (a.value(QStringLiteral("id")).isDouble()) ids << QString::number(qint64(a.value(QStringLiteral("id")).toDouble()));
    for (const auto& v : a.value(QStringLiteral("ids")).toArray())
        if (v.isDouble()) ids << QString::number(qint64(v.toDouble()));
    return ids.join(QLatin1Char(','));
}

}  // namespace

QJsonObject tool()
{
    QJsonObject props{
        {"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"import", "reference", "align", "fit", "regions"}},
                           {"description", QStringLiteral("import, reference, align, fit or regions.")}}},
        {"path", prop("string", QStringLiteral("import: the mesh file, an absolute path (.glb / .gltf / .obj / .stl)."))},
        {"as_reference", prop("boolean", QStringLiteral("import: mark what comes in as a reference (default true)."))},
        {"orient", prop("boolean", QStringLiteral("import (card 39Y): put a generated mesh right as it comes in: up +z (glTF's +Y already; .obj taken as +y unless up=), its mirror plane found and turned onto x = 0, on the ground, centred; the answer says the plane and how well it mirrors. With a size (level=, height= ...) it is scaled too."))},
        {"level", prop("number", QStringLiteral("import with orient, align (card 39Y): scale so the biggest upward-facing area (a seat, a table top, a shelf) is this high above the bottom: a chair's seat height 450."))},
        {"mirror", prop("string", QStringLiteral("align (card 39Y): \"find\" says where the vertical mirror plane is; \"align\" also turns and moves it onto x = 0 (import with orient does that)."))},
        {"id", prop("integer", QStringLiteral("The mesh (fit, regions) or object (reference, align): its id from get_scene. Left out: the selected one, else the only (reference) mesh."))},
        {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("reference, align: several objects.")}}},
        {"on", prop("boolean", QStringLiteral("reference: true marks them as a reference (default), false turns it off (with no ids: every reference)."))},
        {"visible", prop("boolean", QStringLiteral("reference: false hides the references (ids, or with no ids every reference), true shows them again; they stay references (card 39Z: a reference is locked, so select and Hide do not reach it)."))},
        {"up", prop("string", QStringLiteral("align, import with orient: which of the mesh's directions points up now: +x, -x, +y, -y, +z (default: no turn), -z. Turned so it points +z."))},
        {"base", prop("boolean", QStringLiteral("align: its bottom on the construction plane (default true)."))},
        {"centre", QJsonObject{{"type", QJsonArray{"string", "array"}},
                               {"description", QStringLiteral("align: \"origin\" (default: its box centre over 0,0), \"keep\", or a point [x, y] / [x, y, z].")}}},
        {"height", prop("number", QStringLiteral("align: scale it (the same in all directions) to this height (z)."))},
        {"length", prop("number", QStringLiteral("align: ... to this length along x."))},
        {"width", prop("number", QStringLiteral("align: ... to this width along y."))},
        {"longest", prop("number", QStringLiteral("align: ... so its longest side is this."))},
        {"shape", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "plane", "cylinder", "sphere", "cone"}},
                              {"description", QStringLiteral("fit: the shape (default auto: the best, a simpler one when nearly as good).")}}},
        {"faces", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("fit: the region as face indices (list_faces).")}}},
        {"grow", numbers(QStringLiteral("fit: the region grown from the face nearest this point while the surface turns less than angle across each edge (the usual way)."))},
        {"near", numbers(QStringLiteral("fit: the faces within radius of this point."))},
        {"radius", prop("number", QStringLiteral("fit with near: how far (default 5% of the mesh's size)."))},
        {"box", numbers(QStringLiteral("fit: the faces whose middles are in this box, [x0, y0, z0, x1, y1, z1]."), 6)},
        {"where", prop("string", QStringLiteral("fit: the faces facing top, bottom, front, back, left or right (within angle, default 30)."))},
        {"angle", prop("number", QStringLiteral("fit with grow, regions: degrees the surface may turn across an edge inside one region (default 20); fit with where: the faces' spread."))},
        {"create", prop("boolean", QStringLiteral("fit: make the fitted shape (a trimmed plane, a closed cylinder or cone, a sphere) when the fit is good or rough."))},
        {"count", prop("integer", QStringLiteral("regions: how many to list at most (default 10)."))}};
    return {{"name", "reference_mesh"},
            {"description",
             QStringLiteral(
                 "A mesh as a reference mass (image-to-3D results, scans, others' meshes) for rebuilding it cleanly in NURBS. "
                 "Sophicfire makes no meshes from images and connects to no generating service: you or the user bring the file. "
                 "op=import path= reads .glb / .gltf (meshes and their nodes' transforms; glTF's metres to the model's units, +Y up "
                 "turned +Z up; no materials) or .obj / .stl, as a reference by default. op=reference marks objects (ids) as a "
                 "reference, or on=false turns it off: drawn see-through and locked (snaps and measures still reach it), left out "
                 "of check, relations, ExportAll and scoring; get_scene marks it \"reference\": true. op=reference visible=false hides "
                 "references (select and Hide cannot pick a locked reference), visible=true shows them again. op=align turns (up=), puts it "
                 "on the construction plane, centres it (centre=) and scales it to a known size (height= / length= / width= / "
                 "longest=) in one undo step; the answer says the scale and the turn. op=fit fits a plane, cylinder, sphere or "
                 "cone (shape=auto picks) to a region (grow= a point, near= + radius=, box=, where=, faces=; none: the whole "
                 "mesh): position, axis, radius / size, mean and max error, the face count; it says when the region is not like "
                 "the shape and gives the next best; create=true makes it. op=regions lists the mesh's big smooth regions by "
                 "area, each with its best fit and a MeshFit line that picks it again, or says the mesh does not split cleanly. "
                 "Hard-surface objects: import -> align -> regions -> fit (create) -> model the rest with commands -> check. "
                 "A GENERATED MESH (image-to-3D) IS THE FAST PATH, minutes not tens of minutes (card 39Y): 1. import with orient=true "
                 "and the one size you know (level=450 for a seat height, or height=) - it comes in upright, mirrored about x = 0, on the "
                 "ground, at size; 2. a draft: either QuadRemesh Symmetry=X (an organic one-piece form: an editable SubD in one command; "
                 "a light draft at about 2000; when its answer says much of it is thinner than the quads, check the draft's size: "
                 "bars too thin for the quads tear and it comes out small - then ask for more quads (a chair of bars: about 6000) "
                 "or ThinParts=Yes (quads round the thin bars, count up to 4x): you choose) or mesh_skeleton (bars, legs, "
                 "frames: centre lines and section sizes, a seat or panel reported as a plate; create=true makes the curves for "
                 "MultiPipe / Sweep) plus mesh_skeleton op=sections for profiles; 3. check deviation against the mesh; 4. the photo last, only to judge what the generator got wrong. With a "
                 "mesh in hand do not solve the camera from the photo first, and do not write mesh parsers in run_code. "
                 "Runs the commands Import, SetReference, AlignReference, "
                 "MeshFit and MeshRegions (as run_command: Modeling permission; import needs Full like Import).")},
            {"inputSchema", QJsonObject{{"type", "object"}, {"properties", props}, {"required", QJsonArray{"op"}}}}};
}

// Card 39Y: a mesh's centre lines and sections, so the AI does not parse meshes itself.
QJsonObject skeletonTool()
{
    QJsonObject props{
        {"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"skeleton", "sections"}},
                           {"description", QStringLiteral("skeleton (default): centre lines and section sizes; sections: closed loops where planes cut the mesh.")}}},
        {"id", prop("integer", QStringLiteral("The mesh (get_scene). Left out: the selected mesh, else the only (reference) mesh."))},
        {"cells", prop("integer", QStringLiteral("skeleton: voxels along the longest side (default 160; the thinnest bar wants 3 or more across: 760 mm with 25 mm bars is fine at 160)."))},
        {"sections_per_branch", prop("integer", QStringLiteral("skeleton: sections measured along each branch (default 3, at 20%, 50%, 80% of it)."))},
        {"points", QJsonObject{{"type", QJsonArray{"boolean", "integer"}},
                               {"description", QStringLiteral("skeleton: true lists each branch's centre-line points; sections: a number lists that many points of each loop.")}}},
        {"create", prop("boolean", QStringLiteral("skeleton: make the centre lines curves (named \"skeleton b<n>\", for MultiPipe, Sweep1, Pipe); sections: make the loops closed polylines. One undo step."))},
        {"x", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("sections: cut at these x.")}}},
        {"y", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("sections: cut at these y.")}}},
        {"z", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("sections: cut at these heights.")}}},
        {"plane", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", 6}, {"maxItems", 6},
                              {"description", QStringLiteral("sections: a plane [ox, oy, oz, nx, ny, nz] (a point and its normal), e.g. across a branch.")}}}};
    return {{"name", "mesh_skeleton"},
            {"description",
             QStringLiteral(
                 "Reads a mesh (a generated image-to-3D result, a scan) for modelling it again, so you do not write parsers. "
                 "op=skeleton: its centre lines - branches between ends and junctions (nodes with positions), each with its length, "
                 "ends, radius range, and at points along it the section across it: width x thickness and which way the width runs "
                 "(a flat bar or blade shows width >> thickness). Bumps' twigs are dropped. A plate-like part (a seat, a panel) has no "
                 "centre lines: it is reported as a plate (centre, normal, thickness, outline size, area, box) and the bars meeting it "
                 "end \"on a plate\". points=true lists the centre-line points, "
                 "create=true makes them curves (MultiPipe on them, with the radii at the nodes, is a SubD frame in one command). "
                 "op=sections z=[30, 200, 450]: the closed loops where those planes cut it, each with centre, width x thickness, area "
                 "and box (count the legs at a height, read a profile); points=12 lists points of each loop; create=true makes them "
                 "polylines (Loft, Sweep). Good for frames, legs, bars, branches; a compact lump has no centre lines (use "
                 "reference_mesh op=fit). Runs MeshSkeleton / MeshSections (as run_command).")},
            {"inputSchema", QJsonObject{{"type", "object"}, {"properties", props}}}};
}

std::vector<QJsonObject> tools() { return {tool(), skeletonTool()}; }

const std::vector<Example>& examples()
{
    static const std::vector<Example> e = {
        {"reference_mesh", "{\"op\": \"fit\", \"id\": 5, \"grow\": [60, 40, 70]}",
         "Fits the best basic shape to the region of mesh 5 around that point; create=true makes it."},
        {"reference_mesh", "{\"op\": \"import\", \"path\": \"/Users/me/chair.glb\", \"orient\": true, \"level\": 450}",
         "A generated chair upright, mirrored about x = 0, on the ground, its seat at 450."},
        {"mesh_skeleton", "{\"id\": 1, \"create\": true}", "The mesh's centre lines with section sizes, made curves."},
        {"mesh_skeleton", "{\"op\": \"sections\", \"id\": 1, \"z\": [30, 200, 450]}", "The loops at three heights (legs counted, sizes read)."},
    };
    return e;
}

QString skeletonLine(const QJsonObject& a, QString& why)
{
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("skeleton"));
    QStringList parts{op == u"sections" ? QStringLiteral("MeshSections") : QStringLiteral("MeshSkeleton")};
    if (op != u"sections" && op != u"skeleton") return why = QStringLiteral("mesh_skeleton: op is skeleton or sections. Nothing was done."), QString();
    if (a.value(QStringLiteral("id")).isDouble()) parts << QStringLiteral("Id=") + QString::number(qint64(a.value(QStringLiteral("id")).toDouble()));
    const QJsonValue pts = a.value(QStringLiteral("points"));
    if (op == u"skeleton") {
        if (a.value(QStringLiteral("cells")).isDouble()) parts << QStringLiteral("Cells=") + QString::number(a.value(QStringLiteral("cells")).toInt());
        if (a.value(QStringLiteral("sections_per_branch")).isDouble())
            parts << QStringLiteral("Sections=") + QString::number(a.value(QStringLiteral("sections_per_branch")).toInt());
        if (pts.toBool() || (pts.isDouble() && pts.toDouble() > 0)) parts << QStringLiteral("Points=Yes");
    } else {
        int planes = 0;
        for (const char* k : {"x", "y", "z"}) {
            QStringList v;
            const QJsonValue val = a.value(QLatin1String(k));
            if (val.isDouble()) v << g(val.toDouble());
            for (const auto& x : val.toArray())
                if (x.isDouble()) v << g(x.toDouble());
            if (v.isEmpty()) continue;
            planes += int(v.size());
            parts << QString::fromLatin1(k).toUpper() + QStringLiteral("=") + v.join(QLatin1Char(','));
        }
        if (a.contains(QStringLiteral("plane"))) {
            const QString p = pointText(a.value(QStringLiteral("plane")), 6);
            if (p.isEmpty()) return why = QStringLiteral("plane is [ox, oy, oz, nx, ny, nz]. Nothing was done."), QString();
            parts << QStringLiteral("Plane=") + p;
            ++planes;
        }
        if (!planes) return why = QStringLiteral("op=sections needs where to cut: z=[30, 200, 450] (or x=, y=, plane=). Nothing was done."), QString();
        if (pts.isDouble() && pts.toDouble() > 0) parts << QStringLiteral("Points=") + QString::number(pts.toInt());
        else if (pts.toBool()) parts << QStringLiteral("Points=12");
    }
    if (a.value(QStringLiteral("create")).toBool()) parts << QStringLiteral("Create=Yes");
    return parts.join(QLatin1Char(' '));
}

QString commandLine(const QJsonObject& a, QString& why)
{
    const QString op = a.value(QStringLiteral("op")).toString();
    const QString ids = idsText(a);
    if (op == u"import") {
        const QString path = a.value(QStringLiteral("path")).toString().trimmed();
        if (path.isEmpty()) return why = QStringLiteral("op=import needs path (the .glb / .gltf / .obj / .stl file). Nothing was done."), QString();
        const bool ref = a.value(QStringLiteral("as_reference")).toBool(true);
        // Card 39Y: put right as it comes in.
        QStringList extra;
        if (a.value(QStringLiteral("orient")).toBool()) extra << QStringLiteral("Orient=Yes");
        int sizes = 0;
        for (const char* k : {"level", "height", "length", "width", "longest"})
            if (a.value(QLatin1String(k)).isDouble()) {
                ++sizes;
                QString n = QString::fromLatin1(k);
                n[0] = n[0].toUpper();
                extra << n + QStringLiteral("=") + g(a.value(QLatin1String(k)).toDouble());
            }
        if (sizes > 1) return why = QStringLiteral("import: give one of level, height, length, width or longest. Nothing was done."), QString();
        if (a.contains(QStringLiteral("up"))) extra << QStringLiteral("Up=") + a.value(QStringLiteral("up")).toString().trimmed();
        if (a.contains(QStringLiteral("mirror"))) extra << QStringLiteral("Mirror=") + a.value(QStringLiteral("mirror")).toString().trimmed();
        return QStringLiteral("Import AsReference=%2%3 \"%1\"")
            .arg(path, ref ? QStringLiteral("Yes") : QStringLiteral("No"), extra.isEmpty() ? QString() : QStringLiteral(" ") + extra.join(QLatin1Char(' ')));
    }
    if (op == u"reference") {
        if (a.value(QStringLiteral("visible")).isBool() && !a.contains(QStringLiteral("on")))  // card 39Z
            return QStringLiteral("SetReference Visible=%1").arg(a.value(QStringLiteral("visible")).toBool() ? QStringLiteral("Yes") : QStringLiteral("No")) +
                   (ids.isEmpty() ? QString() : QStringLiteral(" Id=") + ids);
        const bool on = a.value(QStringLiteral("on")).toBool(true);
        if (on && ids.isEmpty()) return why = QStringLiteral("op=reference needs ids (or id). Nothing was done."), QString();
        return QStringLiteral("SetReference Reference=%1").arg(on ? QStringLiteral("Yes") : QStringLiteral("No")) + (ids.isEmpty() ? QString() : QStringLiteral(" Id=") + ids);
    }
    if (op == u"align") {
        QStringList parts{QStringLiteral("AlignReference")};
        if (!ids.isEmpty()) parts << QStringLiteral("Id=") + ids;
        if (a.contains(QStringLiteral("up"))) parts << QStringLiteral("Up=") + a.value(QStringLiteral("up")).toString().trimmed();
        if (a.contains(QStringLiteral("base"))) parts << QStringLiteral("Base=") + (a.value(QStringLiteral("base")).toBool(true) ? QStringLiteral("Yes") : QStringLiteral("No"));
        if (const QJsonValue c = a.value(QStringLiteral("centre")).isUndefined() ? a.value(QStringLiteral("center")) : a.value(QStringLiteral("centre")); !c.isUndefined()) {
            if (c.isString()) parts << QStringLiteral("Centre=") + c.toString().trimmed();
            else {
                const QString p = c.toArray().size() == 2 ? pointText(c, 2) : pointText(c, 3);
                if (p.isEmpty()) return why = QStringLiteral("centre is \"origin\", \"keep\" or [x, y] / [x, y, z]. Nothing was done."), QString();
                parts << QStringLiteral("Centre=") + p;
            }
        }
        int sizes = 0;
        for (const char* k : {"height", "length", "width", "longest", "level"})
            if (a.value(QLatin1String(k)).isDouble()) {
                ++sizes;
                QString name = QString::fromLatin1(k);
                name[0] = name[0].toUpper();
                parts << name + QStringLiteral("=") + g(a.value(QLatin1String(k)).toDouble());
            }
        if (sizes > 1) return why = QStringLiteral("align: give one of height, length, width, longest or level. Nothing was done."), QString();
        if (a.contains(QStringLiteral("mirror"))) parts << QStringLiteral("Mirror=") + a.value(QStringLiteral("mirror")).toString().trimmed();
        return parts.join(QLatin1Char(' '));
    }
    if (op == u"fit" || op == u"regions") {
        QStringList parts{op == u"fit" ? QStringLiteral("MeshFit") : QStringLiteral("MeshRegions")};
        if (a.value(QStringLiteral("id")).isDouble()) parts << QStringLiteral("Id=") + QString::number(qint64(a.value(QStringLiteral("id")).toDouble()));
        if (a.value(QStringLiteral("angle")).isDouble()) parts << QStringLiteral("Angle=") + g(a.value(QStringLiteral("angle")).toDouble());
        if (op == u"regions") {
            if (a.value(QStringLiteral("count")).isDouble()) parts << QStringLiteral("Count=") + QString::number(a.value(QStringLiteral("count")).toInt());
            return parts.join(QLatin1Char(' '));
        }
        if (a.contains(QStringLiteral("shape"))) parts << QStringLiteral("Shape=") + a.value(QStringLiteral("shape")).toString();
        int regions = 0;
        if (a.contains(QStringLiteral("faces"))) {
            QStringList f;
            for (const auto& v : a.value(QStringLiteral("faces")).toArray()) f << QString::number(v.toInt());
            if (f.isEmpty()) return why = QStringLiteral("faces is a list of face indices. Nothing was done."), QString();
            parts << QStringLiteral("Faces=") + f.join(QLatin1Char(','));
            ++regions;
        }
        for (const char* k : {"grow", "near"})
            if (a.contains(QLatin1String(k))) {
                const QString p = pointText(a.value(QLatin1String(k)));
                if (p.isEmpty()) return why = QStringLiteral("%1 is a point [x, y, z]. Nothing was done.").arg(QLatin1String(k)), QString();
                QString name = QString::fromLatin1(k);
                name[0] = name[0].toUpper();
                parts << name + QStringLiteral("=") + p;
                ++regions;
            }
        if (a.value(QStringLiteral("radius")).isDouble()) parts << QStringLiteral("Radius=") + g(a.value(QStringLiteral("radius")).toDouble());
        if (a.contains(QStringLiteral("box"))) {
            QString p = pointText(a.value(QStringLiteral("box")), 6);
            if (p.isEmpty() && a.value(QStringLiteral("box")).toArray().size() == 2)  // [[x0, y0, z0], [x1, y1, z1]]
                p = pointText(a.value(QStringLiteral("box")).toArray().at(0)) + QStringLiteral(",") + pointText(a.value(QStringLiteral("box")).toArray().at(1));
            if (p.isEmpty() || p.count(QLatin1Char(',')) != 5) return why = QStringLiteral("box is [x0, y0, z0, x1, y1, z1]. Nothing was done."), QString();
            parts << QStringLiteral("Box=") + p;
            ++regions;
        }
        if (a.contains(QStringLiteral("where"))) parts << QStringLiteral("Where=") + a.value(QStringLiteral("where")).toString(), ++regions;
        if (regions > 1) return why = QStringLiteral("fit: give one of grow, near, box, where or faces. Nothing was done."), QString();
        if (a.value(QStringLiteral("create")).toBool()) parts << QStringLiteral("Create=Yes");
        return parts.join(QLatin1Char(' '));
    }
    why = QStringLiteral("reference_mesh: op is import, reference, align, fit or regions. Nothing was done.");
    return {};
}

std::optional<QJsonObject> call(const CallTool& callTool, const QString& name, const QJsonObject& args)
{
    if (name != u"reference_mesh" && name != u"mesh_skeleton") return std::nullopt;
    QString why;
    const QString line = name == u"mesh_skeleton" ? skeletonLine(args, why) : commandLine(args, why);
    if (line.isEmpty()) return textResult(why, true);
    QJsonObject r = callTool(QStringLiteral("run_command"), {{"command", line}});
    // Say which command it ran, so the same can be typed or put in a plan.
    QJsonArray content = r.value(QStringLiteral("content")).toArray();
    content.prepend(QJsonObject{{"type", "text"}, {"text", QStringLiteral("ran: %1").arg(line)}});
    r["content"] = content;
    return r;
}

}  // namespace dnmcp::mesh
