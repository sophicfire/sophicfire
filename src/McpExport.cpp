// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71A: MCP's export tool (McpExport.h).
#include "McpExport.h"

#include <QJsonArray>
#include <QStringList>

namespace dnmcp::exporting {

const char* const kInstructions =
    "\n\nExport (card 71A): to render or show the model elsewhere (Blender, Unreal), export op=gltf|usd path=/whole/path.glb "
    "(.glb or .gltf; .usda or .usdz) selection=[ids] or \"selected\" or \"all\" writes it in metres (glTF Y up, USD Z up), layers "
    "as the hierarchy, blocks and cloners as instances, colours as PBR, and reads it back to compare; the answer gives the "
    "objects, triangles, file size and any difference. It needs the Full permission (the user is asked once). Live (card 71B): "
    "export op=live path=/whole/folder format=usd|gltf selection=\"all\" (or ids, \"selected\", or layer=\"name\") keeps the folder in "
    "step: each change rewritten within a second, only the objects that changed (USD: sophicfire.usda referencing objects/*.usda, "
    "for Unreal's USD Stage and Blender's USD import; glTF: one .glb per object); op=live_status reports it with the read-back "
    "check, op=live_off stops it. get_guide topic=render_elsewhere gives the way to render in Blender or look in Unreal. A USD "
    "file comes back in with run_command \"Import /whole/path/scene.usdz\" (.usd, .usda, .usdc, .usdz; card USD-IN): meshes, "
    "subdivision cages as SubD, instances as blocks, names, layers and colours, the unit converted. For other "
    "CAD programs and manufacturing (card STEP-IGES): export op=step|iges path=/whole/path/part.step writes exact surfaces in the "
    "model's unit and reads the file back (the answer ends in 'it matches' or says what differs); run_command \"Import "
    "/whole/path/part.step\" reads STEP and IGES (units converted, names, colours, layers). get_guide topic=cad_files. For BIM "
    "programs (card IFC): export op=ifc path=/whole/path/house.ifc (schema=IFC4, the default, or IFC2X3) writes the building's "
    "elements with their classes, storeys and properties and reads the file back ('it matches'); run_command \"Import "
    "/whole/path/house.ifc\" reads one: a layer for each storey with a sublayer for each class, the class, storey, type, material "
    "and properties as user text. get_guide topic=ifc_files.";

const char* const kExampleArguments = "{\"op\": \"gltf\", \"path\": \"/Users/me/renders/tower.glb\", \"selection\": \"all\"}";
const char* const kExampleNote =
    "Every shown object written as one glTF binary in metres, Y up, for Blender or Unreal; the answer says how many objects, "
    "triangles and bytes, and whether reading it back matched.";

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "export"},
            {"description",
             QStringLiteral("Writes objects to a file. For CAD and manufacturing, exact surfaces: op=step (.step / .stp; schema=AP214, the default, AP242 "
                            "or AP203) or op=iges (.igs / .iges, trimmed surfaces): closed and open polysurfaces, surfaces, curves and points "
                            "in the model's unit, with names, colours and layers (IGES: plain ASCII names, numbered levels); a SubD as NURBS "
                            "patches, a block instance as its objects in place, meshes left out and said; the file is read back at once and "
                            "compared (how many closed, the volume, the box, the names). STEP and IGES come in with run_command \"Import "
                            "<path>\". For BIM programs (Revit, ArchiCAD, a viewer): op=ifc (.ifc; schema=IFC4, the default, or IFC2X3): each "
                            "object an element in a storey (project, site, building, storeys), its class from the building object it is (wall, "
                            "door, window, slab, room ...), from its user text ifc_class, else IfcBuildingElementProxy; storeys from the model's "
                            "levels; flat-faced bodies as their own faces exactly, curved ones as triangles (quality=); names, colours, "
                            "materials (user text ifc_material) and properties (user text \"Pset_WallCommon.FireRating\") written; curves and "
                            "points left out and said; read back at once and compared (elements, classes, closed volume, box). IFC comes in with "
                            "run_command \"Import <path>\". For Blender, Unreal or another renderer, meshes: op=gltf (.glb binary, or .gltf with a .bin) or "
                            "op=usd (.usda text, or a .usdz package). Metres; glTF turned to Y up, USD says upAxis Z and metersPerUnit 1. "
                            "Surfaces and polysurfaces meshed at quality=coarse|medium|fine (default medium), meshes as they are, SubD as "
                            "its control cage marked catmullClark (USD, subd=cage, the default) or subdivided (subd=mesh, and always in "
                            "glTF), curves as BasisCurves with curves=true (USD). Layers become the hierarchy, names, user text and "
                            "attributes go to extras / userProperties, blocks and cloners become instances (one shared mesh in glTF, "
                            "instanceable prims in USD), colours become basic PBR materials. Texture coordinates and the materials' images go "
                            "along (textures=true, the default): every mesh gets coordinates (its own when it came in with them, else made "
                            "in metres as the Render Window lays them: plan for floors and roofs, unrolled along walls), placed by the "
                            "material's tile size, rotation and offset; the images (.png, .jpg) are written into the .glb / .usdz, or into "
                            "a folder beside a .usda; a ready material without an image of the user's (render_window op=material material=red brick) "
                            "carries the pattern the Render Window draws for it, as images at its real size; "
                            "the answer says how many (uv_meshes, images) and which were left out and why (notes). "
                            "The file is read back at once and compared (objects, boxes, triangles, names, coordinates, images). Answers the objects, triangles and file size. Writes a file: needs Full "
                            "permission, and Sophicfire asks the user once. Live sync (card 71B): op=live path=<folder> keeps that folder in step "
                            "while it is on: each change to the followed objects (selection=, or layer=) rewritten within a second, only the "
                            "objects that changed, every file through a temporary file and a rename (format=usd: sophicfire.usda referencing "
                            "objects/obj_<id>.usda, for Unreal's USD Stage and Blender; format=gltf: one .glb per object; sophicfire_live.json "
                            "lists them with a sequence number); op=live_status reports it and reads the folder back (any permission); "
                            "op=live_off stops it.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"step", "iges", "ifc", "gltf", "usd", "live", "live_status", "live_off"}},
                                                      {"description", "The format; live, live_status, live_off: the live sync folder (card 71B)."}}},
                                      {"path", prop("string", QStringLiteral("The file's whole path (.step or .stp; .igs or .iges; .ifc; .glb or .gltf; .usda or .usdz; the first of them added when it has no ending)."))},
                                      {"schema", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"AP214", "AP242", "AP203", "IFC4", "IFC2X3"}}, {"description", "op=step: the STEP schema (default AP214, read by nearly everything). op=ifc: IFC4 (the default) or IFC2X3 (for older programs)."}}},
                                      {"selection", QJsonObject{{"description", QStringLiteral("Object ids (a list), \"selected\" (the default) or \"all\" (every shown object).")},
                                                                {"anyOf", QJsonArray{QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}},
                                                                                     QJsonObject{{"type", "string"}, {"enum", QJsonArray{"selected", "all"}}}}}}},
                                      {"quality", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"coarse", "medium", "fine"}}, {"description", "How finely surfaces are meshed (default medium)."}}},
                                      {"subd", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"cage", "mesh"}}, {"description", "USD: SubD as the control cage (default) or subdivided."}}},
                                      {"curves", prop("boolean", QStringLiteral("USD: write curves as BasisCurves (default false)."))},
                                      {"textures", prop("boolean", QStringLiteral("gltf, usd: write texture coordinates and the materials' images (default true)."))},
                                      {"format", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"usd", "gltf"}}, {"description", "op=live: usd (default) or gltf."}}},
                                      {"layer", prop("string", QStringLiteral("op=live: follow this layer (name or full path) and its sublayers, new objects too, instead of selection."))}}},
                         {"required", QJsonArray{"op"}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"export") return std::nullopt;
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("export");
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("export: ") + r.value(QStringLiteral("error")).toString(), true);
    QStringList out;
    if (a.value(QStringLiteral("op")).toString().toLower().startsWith(QStringLiteral("live"))) {  // card 71B
        out << r.value(QStringLiteral("status")).toString();
        if (r.contains(QStringLiteral("report"))) out << r.value(QStringLiteral("report")).toString();
        if (r.value(QStringLiteral("on")).toBool()) {
            out << QStringLiteral("root: %1").arg(r.value(QStringLiteral("root")).toString());
            out << QStringLiteral("manifest: %1").arg(r.value(QStringLiteral("manifest")).toString());
            const QJsonObject last = r.value(QStringLiteral("last_round")).toObject();
            out << QStringLiteral("last round: %1 object files written, %2 removed%3, %4 ms")
                       .arg(last.value(QStringLiteral("written")).toInt())
                       .arg(last.value(QStringLiteral("removed")).toInt())
                       .arg(last.value(QStringLiteral("root_written")).toBool() ? QStringLiteral(", the root") : QString())
                       .arg(last.value(QStringLiteral("ms")).toDouble(), 0, 'f', 1);
        }
        if (r.contains(QStringLiteral("differences"))) {
            const QJsonArray d = r.value(QStringLiteral("differences")).toArray();
            out << (d.isEmpty() ? QStringLiteral("read back: matches") : QStringLiteral("read back: %1 difference(s)").arg(d.size()));
            for (const auto& x : d) out << QStringLiteral("  ") + x.toString();
        }
        return textResult(out.join(QLatin1Char('\n')));
    }
    if (r.value(QStringLiteral("cad")).toBool()) {  // card STEP-IGES: the report says it all, the differences once more as a list
        out << r.value(QStringLiteral("report")).toString();
        out << QStringLiteral("file: %1 (%2 bytes)").arg(r.value(QStringLiteral("path")).toString()).arg(qint64(r.value(QStringLiteral("bytes")).toDouble()));
        const QJsonArray d = r.value(QStringLiteral("differences")).toArray();
        if (!r.value(QStringLiteral("checked")).toBool()) out << QStringLiteral("read back: not checked");
        else out << (d.isEmpty() ? QStringLiteral("read back: matches") : QStringLiteral("read back: %1 difference(s)").arg(d.size()));
        for (const auto& x : d) out << QStringLiteral("  ") + x.toString();
        return textResult(out.join(QLatin1Char('\n')));
    }
    out << QStringLiteral("objects: %1, triangles: %2, file size: %3 bytes (%4)")
               .arg(r.value(QStringLiteral("objects")).toInt())
               .arg(qint64(r.value(QStringLiteral("triangles")).toDouble()))
               .arg(qint64(r.value(QStringLiteral("bytes")).toDouble()))
               .arg(r.value(QStringLiteral("path")).toString());
    // Card UVMAT: how many meshes carry texture coordinates, how many images went along, which did not and why.
    out << QStringLiteral("texture coordinates: %1 meshes, images written: %2")
               .arg(r.value(QStringLiteral("uv_meshes")).toInt())
               .arg(r.value(QStringLiteral("images")).toInt());
    for (const auto& x : r.value(QStringLiteral("notes")).toArray()) out << QStringLiteral("  left out: ") + x.toString();
    out << r.value(QStringLiteral("report")).toString();
    const QJsonArray d = r.value(QStringLiteral("differences")).toArray();
    out << (d.isEmpty() ? QStringLiteral("read back: matches") : QStringLiteral("read back: %1 difference(s)").arg(d.size()));
    for (const auto& x : d) out << QStringLiteral("  ") + x.toString();
    return textResult(out.join(QLatin1Char('\n')));
}

}  // namespace dnmcp::exporting
