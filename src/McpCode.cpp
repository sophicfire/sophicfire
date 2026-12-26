// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37F (docs/commands/batch37_plan.md): run_code and describe_script_api for MCP clients.
#include "McpCode.h"

#include <QJsonDocument>

#include "code/CodeApi.h"
#include "code/CodeCreative.h"  // card 39E
#include "code/CodeThree.h"     // card THREE-JS

namespace dnmcp::code {

namespace {
QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }
QJsonObject text(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}
}  // namespace

const char* const kInstructions =
    "\n\nCode: run_code runs a JavaScript script inside Sophicfire against the model, as ONE undo step (a script that throws is "
    "taken back whole; dry_run=true runs it and takes it back). Use it when a model needs loops, maths or many similar "
    "parts (arrays, towers, grids, layouts, repeated holes): one call instead of dozens. The script works through the "
    "global dn (dn.box, dn.cylinder, dn.loft, dn.difference, dn.fillet, dn.move, dn.array, dn.get, dn.faces, dn.command "
    "for any command line, dn.intent, dn.nodes, dn.check ...); points are [x, y, z]; each call returns {id, ids, made} for "
    "later calls; return a value or print() to see it. The answer lists every object made, changed or removed with its "
    "size and whether it is closed, or the error with its line. describe_script_api lists the functions (name=box: one "
    "with an example; query=words: a search). save_as=NAME keeps it as a parametric script: run_code script=NAME "
    "params={...} runs it again with new values, replacing what its last run made. No files, network or programs: it "
    "works at the Modeling permission without asking. generator=NAME (card CODEGEN, Full permission) keeps it in the model as a "
    "code generator with typed parameters (\"// @param length number 4500 min=3000 max=6000\" lines, or params) and runs it "
    "once as RunGenerator: what it makes carries made_by.generator, set_history_value on it re-runs it in place (ids and the "
    "steps done after kept), and the RunGenerator line replays from the 3dm. Compute with code, land with commands: end the "
    "script in a command line (SectionCage Table=...). get_guide topic=code. For generative art or when the user says p5 style, flow field, "
    "circle packing, noise (card 39E): write the sketch as for p5 (noise, random, createVector, circle, beginShape / "
    "vertex / endShape, push / translate / rotate / pop, stroke, fill, then extrude / pipe / lift / heightField); it "
    "makes real curves, surfaces and solids. describe_script_api name=creative, get_guide topic=creative. three.js (card "
    "THREE-JS): every script has the global THREE (three.js r187's geometry, maths, curves and shapes: TorusKnotGeometry, "
    "LatheGeometry, ExtrudeGeometry with holes and bevels, TubeGeometry along a CatmullRomCurve3, Mesh / Group transforms; "
    "no renderer, textures or DOM: those are the render window's, asked from the script with dn.render.open / .scene / .material "
    "/ .environment / .camera / .play, done after the script, their answers in this one's); dn.addThree(meshOrGroupOrGeometry, {yUp, scale, name, layer, color}) lands it in the "
    "model, three.js's Y-up turned to Z-up by default, one three.js unit one model unit: by default (as: 'auto', card "
    "THREE-JS2) Box, RoundedBox, Sphere, Cylinder, Cone, Torus, Lathe, Extrude / Text (holes, bevels), Shape, Tube become "
    "exact NURBS solids and surfaces, TorusKnot and ParametricGeometry rebuilt the way they are generated (a circle swept along the knot, a surface through the function's points) with the deviation measured, polyhedra as flat-faced solids, hand-edited geometry meshes (as: 'rebuild' remakes those from their triangles); as: 'mesh' makes "
    "every Mesh a mesh, and dn.addThree(curve) makes curves (CatmullRomCurve3, Bezier, Path, Shape, "
    "NURBSCurve) exactly. Add-ons: dn.three.addon('loaders/SVGLoader'), TextGeometry with dn.three.font('Helvetica'), "
    "NURBSSurface, OBJ / STL / PLY loaders; dn.readText(path) only at Full permission. The engine takes "
    "Newer syntax (class fields, object spread, ?., ?\?=, async) is rewritten to ES2016 before it runs; errors keep the script's own lines. describe_script_api name=three, get_guide topic=threejs.";

QJsonArray tools()
{
    QJsonObject params = prop("object", QStringLiteral("Values the script reads as params.NAME. With save_as, each may be {\"value\", \"min\", \"max\", \"step\"} "
                                                       "(a slider); with script, new values for the saved script's parameters."));
    QJsonObject run{
        {"name", "run_code"},
        {"description",
         QStringLiteral(
             "Runs JavaScript in Sophicfire on the model as ONE undo step, through the global dn (describe_script_api lists it): "
             "points are [x, y, z]; dn.box(min, max), dn.cylinder(base, r, h), dn.loft(curves), dn.difference(from, cutters), "
             "dn.fillet(solid, edges, r), dn.move / rotate / array, dn.delete(ids), dn.get(id), dn.faces(id, {where}), dn.command(line, "
             "...inputs) any command, dn.intent({...}), dn.nodes({...}), dn.check({...}). Each returns {id, ids, made, changed, "
             "removed}. p5-style sketches work too (noise, random, circle, beginShape ... extrude, pipe: describe_script_api name=creative). "
             "three.js geometry too: THREE.TorusKnotGeometry, LatheGeometry, ExtrudeGeometry, TubeGeometry ..., then dn.addThree(mesh) "
             "makes exact NURBS where the geometry has an exact form, rebuilds a torus knot or a ParametricGeometry the way it is generated (parts[i].deviation says how near), meshes elsewhere ({as: 'mesh'} for meshes, {as: 'rebuild'} to remake a mesh from its triangles) (Y-up turned to Z-up; add-ons with dn.three.addon; describe_script_api name=three). "
             "The answer lists the objects made, changed and removed (kind, size, closed), what the script returned "
             "and printed, or the error with its line (then everything is taken back). Sandboxed (no network or programs; files "
             "only read, with dn.readText / readBytes at Full permission), a time limit (seconds, default 30, at most 120). Modeling permission, no confirmation (generator=NAME keeps it as a re-runnable code generator: Full). Example: "
             "{\"code\": \"for (let i = 0; i < 5; i++) dn.box([i*30, 0, 0], [i*30+20, 20, 10 + i*5]);\"}")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"code", prop("string", QStringLiteral("The script (JavaScript; a function body: return gives the answer's value)."))},
                                  {"params", params},
                                  {"dry_run", prop("boolean", QStringLiteral("Run it, report what it would make, take it all back."))},
                                  {"seconds", prop("number", QStringLiteral("Time limit (default 30, at most 120)."))},
                                  {"max_objects", prop("integer", QStringLiteral("Objects the script may make (default 5000, at most 50000)."))},
                                  {"save_as", prop("string", QStringLiteral("Keep it as a parametric script by this name (in the model): its objects are tagged code:NAME."))},
                                  {"script", prop("string", QStringLiteral("Run a saved script again (with params: new values); what its last run made is replaced."))},
                                  {"list", prop("boolean", QStringLiteral("List the saved scripts and code generators with their parameters."))},
                                  // Card CODEGEN: code generators kept in the model.
                                  {"generator", prop("string", QStringLiteral("Keep code as a code generator by this name (Full permission) and run it once; "
                                                                              "without code: show that generator (its parameters, runs and script)."))},
                                  {"about", prop("string", QStringLiteral("With generator: what it makes, in a few words."))},
                                  {"values", prop("object", QStringLiteral("With generator: the first run's values {name: value} (the defaults otherwise)."))},
                                  {"run", prop("boolean", QStringLiteral("With generator: run it once after saving (default true)."))}}}}}};
    QJsonObject describe{
        {"name", "describe_script_api"},
        {"description",
         QStringLiteral("run_code's library dn: name=box gives that function with an example that runs; query=words finds functions "
                        "('round edges', 'array', 'subd'); with neither, every function by group; name=creative the p5-style "
                        "drawing library (noise, circle, beginShape, extrude ...); name=three three.js in scripts (THREE, dn.addThree, "
                        "as NURBS, the add-ons, fonts, files, the syntax the engine takes, examples). Read Only.")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties", QJsonObject{{"name", prop("string", QStringLiteral("A function's name: box, dn.loft, arch ..."))},
                                                {"query", prop("string", QStringLiteral("Words to search for."))}}}}}};
    return {run, describe};
}

std::optional<QJsonObject> call(const QString& name, const QJsonObject& a, const std::function<QJsonObject(const QJsonObject&)>& ask)
{
    if (name == u"describe_script_api") {
        // Card 39E: the p5-style creative library, by its name or by words about it.
        const QString n = a.value(QStringLiteral("name")).toString().trimmed().toLower(), q = a.value(QStringLiteral("query")).toString().toLower();
        static const QStringList words = {QStringLiteral("p5"), QStringLiteral("creative"), QStringLiteral("generative"), QStringLiteral("sketch"),
                                          QStringLiteral("noise"), QStringLiteral("flow field"), QStringLiteral("processing")};
        bool creative = n == u"creative" || n == u"p5";
        for (const QString& w : words) creative = creative || (n.isEmpty() && q.contains(w));
        if (creative) return text(dn::code::creativeReference());
        // Card THREE-JS: three.js in scripts, by its name or by words about it.
        if (n == u"three" || n == u"threejs" || n == u"three.js" || (n.isEmpty() && (q.contains(QStringLiteral("three.js")) || q.contains(QStringLiteral("threejs")) || q.contains(QStringLiteral("three js")))))
            return text(dn::code::threeReference());
        return text(dn::code::describeScriptApi(a.value(QStringLiteral("name")).toString(), a.value(QStringLiteral("query")).toString()));
    }
    if (name != u"run_code") return std::nullopt;
    const bool list = a.value(QStringLiteral("list")).toBool();
    if (!list && a.value(QStringLiteral("code")).toString().trimmed().isEmpty() && a.value(QStringLiteral("script")).toString().trimmed().isEmpty() &&
        a.value(QStringLiteral("generator")).toString().trimmed().isEmpty())
        return text(QStringLiteral("error: run_code needs code (a JavaScript script), or script=NAME to run a saved one, or list=true. "
                                   "describe_script_api lists what a script can call."),
                    true);
    QJsonObject req{{"cmd", "code"}, {"action", list ? "list" : "run"}};
    for (const char* k : {"code", "params", "dry_run", "seconds", "max_objects", "save_as", "script", "generator", "about", "values", "run"})
        if (a.contains(QLatin1String(k))) req[QLatin1String(k)] = a.value(QLatin1String(k));
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool() && !r.contains(QStringLiteral("text")))
        return text(QStringLiteral("error: ") + r.value(QStringLiteral("error")).toString(QStringLiteral("refused")), true);
    return text(r.value(QStringLiteral("text")).toString(), r.value(QStringLiteral("failed")).toBool());
}

}  // namespace dnmcp::code
